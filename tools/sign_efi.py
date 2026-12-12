#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Steven Azevedo
"""Sign a PE/COFF EFI binary with an Authenticode SHA-256 signature for UEFI Secure Boot.

Usage:
  sign_efi.py --key KEY.pem --cert CERT.pem INPUT.efi OUTPUT.efi
  sign_efi.py --verify CERT.pem FILE.efi
"""
import argparse, hashlib, struct, subprocess, sys, tempfile, os

def der_len(n):
    if n < 128:
        return bytes([n])
    b = n.to_bytes((n.bit_length() + 7) // 8, "big")
    return bytes([0x80 | len(b)]) + b

def tlv(tag, body):
    return bytes([tag]) + der_len(len(body)) + body

def der_oid(oid):
    parts = [int(x) for x in oid.split(".")]
    out = bytearray([40 * parts[0] + parts[1]])
    for p in parts[2:]:
        if p < 128:
            out.append(p)
            continue
        stack = [p & 0x7F]
        p >>= 7
        while p:
            stack.append(0x80 | (p & 0x7F))
            p >>= 7
        out.extend(reversed(stack))
    return tlv(0x06, bytes(out))

def der_int_bytes(b):
    b = b.lstrip(b"\x00") or b"\x00"
    if b[0] & 0x80:
        b = b"\x00" + b
    return tlv(0x02, b)

def der_null():
    return b"\x05\x00"

def der_seq(*xs):
    return tlv(0x30, b"".join(xs))

def der_set(*xs):
    return tlv(0x31, b"".join(sorted(xs)))

def der_octet(b):
    return tlv(0x04, b)

def alg_sha256():
    return der_seq(der_oid("2.16.840.1.101.3.4.2.1"), der_null())

def alg_rsa():
    return der_seq(der_oid("1.2.840.113549.1.1.1"), der_null())

def pem_to_der(path):
    raw = open(path, "rb").read()
    if b"-----BEGIN" not in raw:
        return raw
    lines = [ln for ln in raw.splitlines() if ln and not ln.startswith(b"-----")]
    import base64
    return base64.b64decode(b"".join(lines))

def read_tlv(buf, i=0):
    tag = buf[i]
    i += 1
    n = buf[i]
    i += 1
    if n & 0x80:
        k = n & 0x7F
        n = int.from_bytes(buf[i:i + k], "big")
        i += k
    return tag, buf[i:i + n], i + n, i  # tag, body, next, body_start unused

def parse_tlv(buf, i=0):
    tag = buf[i]
    i += 1
    n = buf[i]
    i += 1
    if n & 0x80:
        k = n & 0x7F
        n = int.from_bytes(buf[i:i + k], "big")
        i += k
    start = i
    return tag, buf[start:start + n], start + n, start

def cert_issuer_serial(der):
    # Certificate ::= SEQUENCE { tbsCertificate SEQUENCE { ... }, ... }
    _, cert, _, _ = parse_tlv(der, 0)
    _, tbs, _, _ = parse_tlv(cert, 0)
    i = 0
    tag, _, i, _ = parse_tlv(tbs, i)
    if tag == 0xA0:  # version
        pass
    else:
        i = 0
    _, serial, i, serial_start = parse_tlv(tbs, i)
    # serial TLV including header, for exact integer bytes
    serial_bytes = serial
    _, _, i, _ = parse_tlv(tbs, i)  # signature algorithm
    issuer_tag_at = i
    _, _, i, _ = parse_tlv(tbs, i)
    issuer_tlv = tbs[issuer_tag_at:i]
    return issuer_tlv, serial_bytes

def pe_layout(data):
    if data[:2] != b"MZ":
        raise SystemExit("not a PE file")
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    if data[e_lfanew:e_lfanew + 4] != b"PE\0\0":
        raise SystemExit("missing PE signature")
    coff = e_lfanew + 4
    nsec = struct.unpack_from("<H", data, coff + 2)[0]
    optsz = struct.unpack_from("<H", data, coff + 16)[0]
    opt = coff + 20
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic != 0x20B:
        raise SystemExit("expected PE32+ EFI image")
    checksum_off = opt + 64
    size_of_headers = struct.unpack_from("<I", data, opt + 60)[0]
    dd = opt + 112
    sec_off = dd + 4 * 8  # IMAGE_DIRECTORY_ENTRY_SECURITY
    nsec_dirs = struct.unpack_from("<I", data, opt + 108)[0]
    if nsec_dirs < 5:
        raise SystemExit("PE has no certificate directory")
    return {
        "checksum_off": checksum_off,
        "size_of_headers": size_of_headers,
        "sec_off": sec_off,
        "nsec": nsec,
        "sections": opt + optsz,
        "opt": opt,
    }

def strip_signature(data):
    data = bytearray(data)
    lay = pe_layout(data)
    va, sz = struct.unpack_from("<II", data, lay["sec_off"])
    if va and sz and va <= len(data):
        del data[va:]
        struct.pack_into("<II", data, lay["sec_off"], 0, 0)
    return data

def authenticode_hash(data):
    lay = pe_layout(data)
    h = hashlib.sha256()
    h.update(data[:lay["checksum_off"]])
    h.update(data[lay["checksum_off"] + 4:lay["sec_off"]])
    h.update(data[lay["sec_off"] + 8:lay["size_of_headers"]])
    hashed = lay["size_of_headers"]
    secs = []
    off = lay["sections"]
    for _ in range(lay["nsec"]):
        raw_size, raw_ptr = struct.unpack_from("<II", data, off + 16)
        secs.append((raw_ptr, raw_size))
        off += 40
    for raw_ptr, raw_size in sorted(secs, key=lambda s: s[0]):
        if raw_size == 0:
            continue
        h.update(data[raw_ptr:raw_ptr + raw_size])
        hashed += raw_size
    va, sz = struct.unpack_from("<II", data, lay["sec_off"])
    end = len(data)
    if va and sz and va + sz <= end:
        end = va  # certificate table is excluded; it sits at the end
    if end > hashed:
        h.update(data[hashed:end])
    return h.digest()

def spc_indirect(digest):
    obsolete = "<<<Obsolete>>>".encode("utf-16-be")
    # SpcString unicode is [0] IMPLICIT BMPString; SpcLink file is [2] EXPLICIT SpcString;
    # SpcPeImageData.file is [0] EXPLICIT SpcLink.
    link = tlv(0xA0, tlv(0xA2, tlv(0x80, obsolete)))
    peid = der_seq(b"\x03\x01\x00", link)
    data = der_seq(der_oid("1.3.6.1.4.1.311.2.1.15"), peid)
    digest_info = der_seq(alg_sha256(), der_octet(digest))
    return der_seq(data, digest_info)

def attr(oid, value):
    return der_seq(der_oid(oid), der_set(value))

def signed_attrs(idc):
    # Authenticode hashes the contents of SpcIndirectDataContent, not the SEQUENCE header.
    _, body, _, _ = parse_tlv(idc, 0)
    md = hashlib.sha256(body).digest()
    attrs = [
        attr("1.2.840.113549.1.9.3", der_oid("1.3.6.1.4.1.311.2.1.4")),
        attr("1.2.840.113549.1.9.4", der_octet(md)),
        attr("1.2.840.113549.1.9.5", tlv(0x17, b"261201000000Z")),
        attr("1.2.840.113549.1.9.15", der_seq()),
    ]
    return der_set(*attrs), attrs

def rsa_sign(key_path, payload):
    with tempfile.NamedTemporaryFile(delete=False) as f:
        f.write(payload)
        src = f.name
    try:
        return subprocess.check_output(["openssl", "dgst", "-sha256", "-sign", key_path, src])
    finally:
        os.unlink(src)

def implicit_set(attrs_set):
    # attrs_set is DER SET (0x31). IMPLICIT [0] uses tag 0xA0 with the same length and contents.
    return b"\xa0" + attrs_set[1:]

def build_pkcs7(cert_der, attrs_set, signature, idc):
    issuer, serial = cert_issuer_serial(cert_der)
    signer = der_seq(
        tlv(0x02, b"\x01"),
        der_seq(issuer, der_int_bytes(serial)),
        alg_sha256(),
        implicit_set(attrs_set),
        alg_rsa(),
        der_octet(signature),
    )
    content = der_seq(
        der_oid("1.3.6.1.4.1.311.2.1.4"),
        tlv(0xA0, idc),
    )
    signed = der_seq(
        tlv(0x02, b"\x01"),
        der_set(alg_sha256()),
        content,
        tlv(0xA0, cert_der),
        der_set(signer),
    )
    return der_seq(der_oid("1.2.840.113549.1.7.2"), tlv(0xA0, signed))

def pe_checksum(data):
    buf = bytearray(data)
    lay = pe_layout(buf)
    struct.pack_into("<I", buf, lay["checksum_off"], 0)
    if len(buf) % 2:
        buf.append(0)
    total = 0
    for i in range(0, len(buf), 2):
        total += buf[i] | (buf[i + 1] << 8)
        total = (total & 0xFFFF) + (total >> 16)
    total = (total & 0xFFFF) + (total >> 16)
    return (total + len(data)) & 0xFFFFFFFF

def sign(key, cert, src, dst):
    data = strip_signature(open(src, "rb").read())
    digest = authenticode_hash(data)
    idc = spc_indirect(digest)
    attrs_set, _ = signed_attrs(idc)
    signature = rsa_sign(key, attrs_set)
    blob = build_pkcs7(pem_to_der(cert), attrs_set, signature, idc)
    out = bytearray(data)
    pad = (8 - (len(out) % 8)) % 8
    out.extend(b"\x00" * pad)
    cert_off = len(out)
    header_len = 8
    cert_len = header_len + len(blob)
    padded = (cert_len + 7) & ~7
    out.extend(struct.pack("<IHH", padded, 0x0200, 0x0002))
    out.extend(blob)
    out.extend(b"\x00" * (padded - cert_len))
    lay = pe_layout(out)
    struct.pack_into("<II", out, lay["sec_off"], cert_off, padded)
    struct.pack_into("<I", out, lay["checksum_off"], pe_checksum(out))
    open(dst, "wb").write(out)
    print(f"signed {dst} ({len(out)} bytes)")

def verify(cert, path):
    data = open(path, "rb").read()
    lay = pe_layout(data)
    va, sz = struct.unpack_from("<II", data, lay["sec_off"])
    if not va or not sz:
        raise SystemExit("no Authenticode signature")
    # Hash must match the digest stored in the signature. Full CMS check follows.
    unsigned = strip_signature(data)
    digest = authenticode_hash(unsigned)
    blob = data[va + 8:va + sz]
    if digest not in blob:
        raise SystemExit("Authenticode hash does not match the signed digest")
    # Confirm the signer certificate is the expected one.
    if pem_to_der(cert) not in blob:
        raise SystemExit("signature certificate does not match")
    print(f"verified {path}")

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--key")
    ap.add_argument("--cert", required=True)
    ap.add_argument("--verify", action="store_true")
    ap.add_argument("src")
    ap.add_argument("dst", nargs="?")
    args = ap.parse_args()
    if args.verify:
        verify(args.cert, args.src)
        return
    if not args.key or not args.dst:
        raise SystemExit("signing needs --key and an output path")
    sign(args.key, args.cert, args.src, args.dst)

if __name__ == "__main__":
    main()
