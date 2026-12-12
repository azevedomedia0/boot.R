/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 Steven Azevedo */
#include "bm.h"

Settings cfg;
Entry ents[MAXE];
INTN nents;

static EFI_GUID BMG = {0x7d0b1c2e, 0x3a4f, 0x4b6e, {0x9a, 0x11, 0x5e, 0x2c, 0x70, 0xb1, 0x3d, 0x42}};
static EFI_GUID FSG = SIMPLE_FILE_SYSTEM_PROTOCOL;
static EFI_GUID LIG = LOADED_IMAGE_PROTOCOL;
static EFI_GUID GVG = EFI_GLOBAL_VARIABLE;
#define MAGIC 0x424D4E31

static INTN slen(const char *s) { INTN n = 0; while (s[n]) n++; return n; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static void scpy(char *d, const char *s, INTN n) { INTN i = 0; for (; s[i] && i < n - 1; i++) d[i] = s[i]; d[i] = 0; }
static int has(const char *h, const char *n) {
  INTN hl = slen(h), nl = slen(n), i, j;
  for (i = 0; i + nl <= hl; i++) { for (j = 0; j < nl && h[i + j] == n[j]; j++) ; if (j == nl) return 1; }
  return 0;
}
static void narrow(const CHAR16 *w, char *o, INTN n, int lower) {
  INTN i = 0;
  for (; w[i] && i < n - 1; i++) {
    CHAR16 c = w[i]; char a = (c >= 32 && c < 127) ? (char)c : '_';
    if (lower && a >= 'A' && a <= 'Z') a += 32;
    o[i] = a;
  }
  o[i] = 0;
}

void settings_load(void) {
  Settings t; UINTN sz = sizeof(t);
  EFI_STATUS s;
  ZeroMem(&t, sizeof(t));
  s = uefi_call_wrapper(RT->GetVariable, 5, L"BootMenuSettings", &BMG, NULL, &sz, &t);
  /* Settings saved before themes existed are one field shorter; they load as the Classic theme. */
  if (!EFI_ERROR(s) && (sz == sizeof(t) || sz == sizeof(t) - sizeof(t.theme)) && t.magic == MAGIC) {
    if (t.theme >= NTHEMES) t.theme = 0;
    cfg = t; return;
  }
  ZeroMem(&cfg, sizeof(cfg));
  cfg.magic = MAGIC;
}

void settings_save(void) {
  uefi_call_wrapper(RT->SetVariable, 5, L"BootMenuSettings", &BMG,
                    EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                    sizeof(cfg), &cfg);
}

static void add_entry(const char *key, const char *label, INTN icon, INTN kind, EFI_HANDLE dev, const CHAR16 *path,
                      const CHAR16 *opts) {
  INTN i;
  if (nents >= MAXE) return;
  for (i = 0; i < nents; i++) if (seq(ents[i].key, key)) return;
  scpy(ents[nents].key, key, 24);
  scpy(ents[nents].label, label, 32);
  ents[nents].icon = icon; ents[nents].kind = kind; ents[nents].dev = dev;
  if (path) StrCpy(ents[nents].path, (CHAR16 *)path); else ents[nents].path[0] = 0;
  if (opts) StrCpy(ents[nents].opts, (CHAR16 *)opts); else ents[nents].opts[0] = 0;
  nents++;
}

static int exists(EFI_FILE_HANDLE root, CHAR16 *path) {
  EFI_FILE_HANDLE f;
  if (EFI_ERROR(uefi_call_wrapper(root->Open, 5, root, &f, path, EFI_FILE_MODE_READ, (UINT64)0))) return 0;
  uefi_call_wrapper(f->Close, 1, f);
  return 1;
}

int is_slot_b_name(const char *s) {
  INTN len = slen(s);
  if (has(s, "slotb") || has(s, "slot-b") || has(s, "slot_b") || has(s, "slot b")) return 1;
  if (has(s, "slot2") || has(s, "slot-2") || has(s, "slot_2") || has(s, "slot 2")) return 1;
  if (has(s, "Slot B") || has(s, "Slot 2") || has(s, "SlotB") || has(s, "Slot2")) return 1;
  if (has(s, "fallback") || has(s, "rollback") || has(s, "backup")) return 1;
  if (len >= 2) {
    char p = s[len - 2], c = s[len - 1];
    if ((p == '-' || p == '_' || p == ' ') && (c == 'b' || c == 'B' || c == '2')) return 1;
  }
  return 0;
}

static void make_slot_label(char *out, const char *base, INTN out_sz) {
  INTN i = 0, j = 0;
  while (base[i] && j < out_sz - 11) out[j++] = base[i++];
  const char *suffix = " (Slot B)";
  i = 0;
  while (suffix[i] && j < out_sz - 1) out[j++] = suffix[i++];
  out[j] = 0;
}

static const struct { const char *n, *label; INTN icon; } dtab[] = {
  {"kubuntu","Kubuntu",16},{"xubuntu","Xubuntu",17},{"lubuntu","Lubuntu",18},{"ubuntu-mate","Ubuntu MATE",19},
  {"ubuntumate","Ubuntu MATE",19},{"budgie","Ubuntu Budgie",20},{"ubuntu-studio","Ubuntu Studio",21},
  {"ubuntustudio","Ubuntu Studio",21},{"cinnamon","Ubuntu Cinnamon",22},{"edubuntu","Edubuntu",23},
  {"ubuntu","Ubuntu",0},{"microsoft","Windows",1},{"debian","Debian",2},{"mint","Linux Mint",6},
  {"fedora","Fedora",5},{"arch","Arch Linux",7},{"manjaro","Manjaro",8},{"opensuse","openSUSE",9},
  {"suse","openSUSE",9},{"zorin","Zorin OS",10},{"deepin","Deepin",11},{"elementary","elementary OS",12},
  {"endeavour","EndeavourOS",13},{"raspberry","Raspberry Pi OS",14},{"rpi","Raspberry Pi OS",14},
  {"neon","KDE neon",15},{"apple","macOS",4},{"macos","macOS",4},{"opencore","macOS",4},
  {"mx-linux","MX Linux",24},{"mxlinux","MX Linux",24},{"vanilla","Vanilla OS",25},{"nixos","NixOS",26},{"mx","MX Linux",24},
  {"freebsd","FreeBSD",27},{"redhat","Red Hat",28},{"rhel","Red Hat",28},
  {"garuda","Garuda Linux",29},{"bazzite","Bazzite",30},{"steamos","SteamOS",-1},
  {"silverblue","Silverblue",5},{"kinoite","Kinoite",5},
  {"android","Android x86",31},{"solus","Solus",32},
  {"cachy","CachyOS",33},{"rocky","Rocky Linux",34},{"gentoo","Gentoo",35},{"void","Void Linux",36},{"kali","Kali Linux",37},
  {"parrot","ParrotOS",38},{"alpine","Alpine Linux",39},{"slackware","Slackware",40}
};
static const CHAR16 *cands[] = { L"shimx64.efi", L"grubx64.efi", L"Boot\\bootmgfw.efi", L"systemd-bootx64.efi",
                                 L"bootx64.efi", L"refind_x64.efi", L"OpenCore.efi", L"loader.efi", L"elilo.efi",
                                 L"limine_x64.efi", L"gummibootx64.efi", L"syslinux.efi" };
#define NCANDS ((INTN)(sizeof(cands) / sizeof(cands[0])))
static const char *skip_efi[] = { "mmx64.efi", "fbx64.efi", "fwupx64.efi", "fwupia32.efi", "fallback.efi" };

static void classify(const char *low, const char *raw, char *key, const char **label, INTN *icon) {
  INTN q;
  int is_slot = is_slot_b_name(low);
  *label = raw; *icon = -1;
  scpy(key, low, 24);
  if (low[0] == 'p' && low[1] == 'o' && low[2] == 'p') { *label = "Pop!_OS"; *icon = 3; scpy(key, "pop", 24); }
  else if (seq(low, "oc")) { *label = "macOS"; *icon = 4; scpy(key, "macos", 24); }
  else {
    for (q = 0; q < (INTN)(sizeof(dtab) / sizeof(dtab[0])); q++) {
      if (has(low, dtab[q].n)) {
        *label = dtab[q].label;
        *icon = dtab[q].icon;
        if (!is_slot) scpy(key, dtab[q].n, 24);
        else {
          static char slot_lbl[MAXE][32];
          static INTN s_idx = 0;
          char *sl = slot_lbl[s_idx % MAXE];
          s_idx++;
          make_slot_label(sl, dtab[q].label, 32);
          *label = sl;
        }
        break;
      }
    }
  }
}

/* A bare EFI-stub kernel has no boot loader to hand it a command line, so without one it starts with no
 * root= and no initramfs and panics. systemd-boot style entries (\loader\entries\*.conf, which kernelstub
 * writes) carry that information, so look up the entry that points at this kernel and turn its
 * initrd/options lines into the load options the stub reads. Returns 0 when no entry matches. */
static INTN read_text(EFI_FILE_HANDLE root, const CHAR16 *path, char *buf, UINTN max) {
  EFI_FILE_HANDLE f; UINTN sz = max - 1;
  if (EFI_ERROR(uefi_call_wrapper(root->Open, 5, root, &f, path, EFI_FILE_MODE_READ, (UINT64)0))) return -1;
  if (EFI_ERROR(uefi_call_wrapper(f->Read, 3, f, &sz, buf))) sz = 0;
  uefi_call_wrapper(f->Close, 1, f);
  buf[sz] = 0;
  return (INTN)sz;
}

static void sapp(char *d, INTN max, const char *s, int bs) {
  INTN n = slen(d);
  for (; *s && n < max - 1; s++) d[n++] = (bs && *s == '/') ? '\\' : *s;
  d[n] = 0;
}

static int conf_opts(char *txt, const char *want, char *out, INTN omax) {
  char ini[200], opt[300]; int match = 0; char *p = txt;
  ini[0] = opt[0] = 0;
  while (*p) {
    char *k, *v, *e; char kw[12]; INTN n = 0;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    k = p;
    while (*p && *p != '\n') p++;
    e = p; if (*p) p++;
    while (e > k && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) e--;
    *e = 0;
    while (k[n] && k[n] != ' ' && k[n] != '\t' && n < 11) { kw[n] = k[n]; n++; }
    kw[n] = 0;
    v = k + n; while (*v == ' ' || *v == '\t') v++;
    if (seq(kw, "linux")) {
      char low[160]; INTN i = 0;
      for (; v[i] && i < 159; i++) { char c = v[i]; low[i] = (c == '\\') ? '/' : (c >= 'A' && c <= 'Z') ? c + 32 : c; }
      low[i] = 0;
      /* Exact path, not a substring: /vmlinuz-linux must not pick up the entry for /vmlinuz-linux-lts. */
      if (seq(low, want)) match = 1;
    } else if (seq(kw, "initrd")) {
      if (ini[0]) sapp(ini, 200, " ", 0);
      sapp(ini, 200, "initrd=", 0); sapp(ini, 200, v, 1);
    } else if (seq(kw, "options")) {
      if (opt[0]) sapp(opt, 300, " ", 0);
      sapp(opt, 300, v, 0);
    }
  }
  if (!match || !opt[0]) return 0;
  out[0] = 0;
  if (ini[0] && !has(opt, "initrd=")) { sapp(out, omax, ini, 0); sapp(out, omax, " ", 0); }
  sapp(out, omax, opt, 0);
  return 1;
}

static int stub_opts(EFI_FILE_HANDLE root, const CHAR16 *kpath, CHAR16 *out) {
  EFI_FILE_HANDLE dir; UINT64 buf[64]; char want[160], txt[2048], o[OPTS_MAX]; int ok = 0; INTN i;
  narrow(kpath, want, 160, 1);
  for (i = 0; want[i]; i++) if (want[i] == '\\') want[i] = '/';
  if (EFI_ERROR(uefi_call_wrapper(root->Open, 5, root, &dir, L"\\loader\\entries", EFI_FILE_MODE_READ, (UINT64)0))) return 0;
  while (!ok) {
    UINTN sz = sizeof(buf); EFI_FILE_INFO *fi = (EFI_FILE_INFO *)buf; char low[40]; CHAR16 cp[160];
    if (EFI_ERROR(uefi_call_wrapper(dir->Read, 3, dir, &sz, buf)) || sz == 0) break;
    if ((fi->Attribute & EFI_FILE_DIRECTORY) || StrLen(fi->FileName) > 100) continue;
    narrow(fi->FileName, low, 40, 1);
    if (!has(low, ".conf")) continue;
    StrCpy(cp, L"\\loader\\entries\\"); StrCat(cp, fi->FileName);
    if (read_text(root, cp, txt, sizeof(txt)) <= 0) continue;
    if (conf_opts(txt, want, o, OPTS_MAX)) {
      for (i = 0; o[i]; i++) out[i] = (CHAR16)(UINT8)o[i];
      out[i] = 0; ok = 1;
    }
  }
  uefi_call_wrapper(dir->Close, 1, dir);
  return ok;
}

/* Arch's own way to boot a bare kernel is a firmware entry made with `efibootmgr --unicode`: the entry's path
 * is the kernel on the ESP and its optional data is the command line (root=..., initrd=...). Find the entry for
 * this kernel and hand back that command line. Returns 0 when no firmware entry names the kernel. */
static int fw_opts(const CHAR16 *kpath, CHAR16 *out) {
  UINT64 raw[256]; UINT8 *buf = (UINT8 *)raw; char want[160]; INTN n, i;
  narrow(kpath, want, 160, 1);
  for (n = 0; n < 0x100; n++) {
    CHAR16 name[9]; UINTN sz = sizeof(raw); UINT8 *p, *end, *fp, *fe, *opt; UINT16 fl; static const char hx[] = "0123456789ABCDEF";
    name[0] = 'B'; name[1] = 'o'; name[2] = 'o'; name[3] = 't';
    name[4] = hx[(n >> 12) & 15]; name[5] = hx[(n >> 8) & 15]; name[6] = hx[(n >> 4) & 15]; name[7] = hx[n & 15]; name[8] = 0;
    if (EFI_ERROR(uefi_call_wrapper(RT->GetVariable, 5, name, &GVG, NULL, &sz, buf)) || sz < 8) continue;
    end = buf + sz; fl = (UINT16)(buf[4] | (buf[5] << 8));
    p = buf + 6;                                   /* skip attributes and path length, then the description */
    while (p + 1 < end && (p[0] | p[1])) p += 2;
    fp = p + 2; fe = fp + fl;
    if (fp > end || fe > end) continue;
    opt = fe;
    for (p = fp; p + 4 <= fe; ) {                  /* walk the device path for a file-path node naming the kernel */
      UINT16 len = (UINT16)(p[2] | (p[3] << 8));
      if (len < 4 || p + len > fe) break;
      if (p[0] == 0x7f) break;
      if (p[0] == 4 && p[1] == 4) {
        char got[160]; INTN j = 0;
        for (; 4 + 2 * j + 1 < len && j < 159; j++) {
          char c = (char)p[4 + 2 * j];
          if (c >= 'A' && c <= 'Z') c += 32;
          if (!c) break;
          got[j] = c;
        }
        got[j] = 0;
        if (seq(got, want) && end - opt >= 2) {
          INTN len2 = end - opt;
          if (opt[1] != 0) {                       /* plain ASCII was stored instead of UCS-2: widen it */
            for (i = 0; i < len2 && i < OPTS_MAX - 1 && opt[i]; i++) out[i] = opt[i];
          } else {
            for (i = 0; 2 * i + 1 < len2 && i < OPTS_MAX - 1; i++) { out[i] = (CHAR16)(opt[2 * i] | (opt[2 * i + 1] << 8)); if (!out[i]) break; }
          }
          out[i] = 0;
          if (out[0]) return 1;
        }
      }
      p += len;
    }
  }
  return 0;
}

/* Some distros (e.g. Pop!_OS's kernelstub) boot the kernel's EFI stub directly, with no
 * grub/shim/systemd-boot in sight. If none of the known loader names matched, take any other
 * .efi file in the directory that a boot entry gives a command line for, skipping shim's own helper
 * binaries. A directory can hold more than one, e.g. a normal kernel plus a recovery one (Pop!_OS) or
 * several generations (NixOS); prefer one that doesn't look like a recovery/rescue kernel, so that isn't
 * what boots by default. */
static int any_efi(EFI_FILE_HANDLE root, const CHAR16 *dname, CHAR16 *out, CHAR16 *opts) {
  EFI_FILE_HANDLE dir; CHAR16 dpath[140], full[160], fallback[160], fopts[OPTS_MAX]; UINT64 buf[64]; int have_fallback = 0;
  StrCpy(dpath, L"\\EFI\\"); StrCat(dpath, dname);
  if (EFI_ERROR(uefi_call_wrapper(root->Open, 5, root, &dir, dpath, EFI_FILE_MODE_READ, (UINT64)0))) return 0;
  for (;;) {
    UINTN sz = sizeof(buf); EFI_FILE_INFO *fi = (EFI_FILE_INFO *)buf;
    char low[32]; INTN q; int bad = 0;
    if (EFI_ERROR(uefi_call_wrapper(dir->Read, 3, dir, &sz, buf)) || sz == 0) break;
    if ((fi->Attribute & EFI_FILE_DIRECTORY) || StrLen(dpath) + 1 + StrLen(fi->FileName) >= 150) continue;
    narrow(fi->FileName, low, 32, 1);
    if (!has(low, ".efi")) continue;
    for (q = 0; q < (INTN)(sizeof(skip_efi) / sizeof(skip_efi[0])); q++) if (seq(low, skip_efi[q])) { bad = 1; break; }
    if (bad) continue;
    StrCpy(full, dpath); StrCat(full, L"\\"); StrCat(full, fi->FileName);
    if (!stub_opts(root, full, opts) && !fw_opts(full, opts)) continue;
    if (!has(low, "recovery") && !has(low, "rescue")) {
      StrCpy(out, full);
      uefi_call_wrapper(dir->Close, 1, dir);
      return 1;
    }
    if (!have_fallback) { StrCpy(fallback, full); StrCpy(fopts, opts); have_fallback = 1; }
  }
  uefi_call_wrapper(dir->Close, 1, dir);
  if (have_fallback) { StrCpy(out, fallback); StrCpy(opts, fopts); return 1; }
  return 0;
}

/* Does this volume look like an Arch Linux install? Arch puts its kernel and initramfs in the ESP root when the
 * ESP is mounted at /boot, mkinitcpio writes unified kernel images named arch-linux*.efi, and boot entries
 * are usually called arch*.conf. Used to tell Arch's GRUB / systemd-boot / rEFInd / Limine apart from others. */
static int is_arch_vol(EFI_FILE_HANDLE root) {
  static const CHAR16 *m[] = { L"\\vmlinuz-linux", L"\\vmlinuz-linux-lts", L"\\vmlinuz-linux-zen", L"\\vmlinuz-linux-hardened",
                               L"\\initramfs-linux.img", L"\\initramfs-linux-lts.img", L"\\initramfs-linux-zen.img",
                               L"\\EFI\\Linux\\arch-linux.efi", L"\\EFI\\Linux\\arch-linux-lts.efi", L"\\arch\\boot" };
  EFI_FILE_HANDLE dir; UINT64 buf[64]; int r = 0; INTN i;
  for (i = 0; i < (INTN)(sizeof(m) / sizeof(m[0])); i++) if (exists(root, (CHAR16 *)m[i])) return 1;
  if (EFI_ERROR(uefi_call_wrapper(root->Open, 5, root, &dir, L"\\loader\\entries", EFI_FILE_MODE_READ, (UINT64)0))) return 0;
  while (!r) {
    UINTN sz = sizeof(buf); EFI_FILE_INFO *fi = (EFI_FILE_INFO *)buf; char low[40];
    if (EFI_ERROR(uefi_call_wrapper(dir->Read, 3, dir, &sz, buf)) || sz == 0) break;
    if (StrLen(fi->FileName) > 36) continue;
    narrow(fi->FileName, low, 40, 1);
    if (has(low, "arch")) r = 1;
  }
  uefi_call_wrapper(dir->Close, 1, dir);
  return r;
}

/* classify() for a \EFI\<dir> that holds a boot loader. A directory named after a loader rather than a distro
 * (GRUB, systemd, limine, refind...) is labelled Arch Linux when the volume looks like Arch, else by loader. */
static void classify_loader(EFI_FILE_HANDLE root, int *arch, const char *low, const char *raw, char *key,
                            const char **label, INTN *icon, char *lbuf) {
  const char *gen = NULL;
  classify(low, raw, key, label, icon);
  if (*icon >= 0) return;
  if (seq(low, "grub")) gen = "GRUB";
  else if (seq(low, "systemd")) gen = "systemd-boot";
  else if (has(low, "limine")) gen = "Limine";
  else if (has(low, "refind")) gen = "rEFInd";
  else if (has(low, "syslinux")) gen = "Syslinux";
  else if (has(low, "gummiboot")) gen = "Gummiboot";
  if (!gen) return;
  if (*arch < 0) *arch = is_arch_vol(root);
  if (*arch) { lbuf[0] = 0; sapp(lbuf, 32, "Arch Linux (", 0); sapp(lbuf, 32, gen, 0); sapp(lbuf, 32, ")", 0); *label = lbuf; *icon = 7; }
  else *label = gen;
}

static INTN find_sub(const char *h, const char *n) {
  INTN hl = slen(h), nl = slen(n), i, j;
  for (i = 0; i + nl <= hl; i++) { for (j = 0; j < nl && h[i + j] == n[j]; j++) ; if (j == nl) return i; }
  return -1;
}

/* Name for a unified kernel image or bare kernel: the distro from the file name, plus the kernel flavour
 * ("arch-linux-lts.efi" -> "Arch Linux (linux-lts)", plain "arch-linux.efi" -> "Arch Linux"). arch says the
 * volume is known to be Arch, so a name that matches no distro is still Arch. */
static void kernel_label(const char *stem, int arch, char *key, const char *kprefix, char *label, INTN *icon) {
  char cls[32], var[32], kk[24]; const char *base; INTN i, j = 0, at;
  scpy(cls, stem, 32);
  at = find_sub(cls, "-fallback");                  /* classify() must not see "fallback": it makes a Slot B name */
  if (at >= 0) { for (i = at; cls[i + 9]; i++) cls[i] = cls[i + 9]; cls[i] = 0; }
  classify(cls, cls, kk, &base, icon);
  if (*icon < 0 && arch) { *icon = 7; base = "Arch Linux"; }
  at = find_sub(stem, "linux"); if (at < 0) at = 0;
  for (; stem[at + j] && j < 30; j++) var[j] = stem[at + j];
  var[j] = 0;
  if (*icon < 0) scpy(label, stem, 32);
  else {
    scpy(label, base, 32);
    if (!seq(var, "linux")) { sapp(label, 32, " (", 0); sapp(label, 32, var, 0); sapp(label, 32, ")", 0); }
  }
  key[0] = 0; sapp(key, 24, kprefix, 0); sapp(key, 24, stem, 0);
}

/* Unified kernel images (\EFI\Linux\*.efi) carry their own command line, so each one boots as it is. */
static void scan_uki(EFI_HANDLE h, EFI_FILE_HANDLE root, int *arch) {
  EFI_FILE_HANDLE dir; UINT64 buf[64];
  if (EFI_ERROR(uefi_call_wrapper(root->Open, 5, root, &dir, L"\\EFI\\Linux", EFI_FILE_MODE_READ, (UINT64)0))) return;
  for (;;) {
    UINTN sz = sizeof(buf); EFI_FILE_INFO *fi = (EFI_FILE_INFO *)buf;
    char low[48], key[24], label[32]; CHAR16 path[160]; INTN icon, n;
    if (EFI_ERROR(uefi_call_wrapper(dir->Read, 3, dir, &sz, buf)) || sz == 0) break;
    if ((fi->Attribute & EFI_FILE_DIRECTORY) || StrLen(fi->FileName) > 44) continue;
    narrow(fi->FileName, low, 48, 1);
    n = slen(low);
    if (n < 5 || !seq(low + n - 4, ".efi")) continue;
    low[n - 4] = 0;
    if (*arch < 0) *arch = is_arch_vol(root);
    kernel_label(low, *arch, key, "uki-", label, &icon);
    StrCpy(path, L"\\EFI\\Linux\\"); StrCat(path, fi->FileName);
    add_entry(key, label, icon, 0, h, path, NULL);
  }
  uefi_call_wrapper(dir->Close, 1, dir);
}

/* Bare EFI-stub kernels in the ESP root (Arch with the ESP mounted at /boot): vmlinuz-linux, -lts, -zen, ...
 * They need a command line, from a systemd-boot style entry or from a firmware boot entry; without one
 * the kernel would panic, so it is not listed. */
static void scan_kernels(EFI_HANDLE h, EFI_FILE_HANDLE root, int *arch) {
  EFI_FILE_HANDLE dir; UINT64 buf[64];
  if (EFI_ERROR(uefi_call_wrapper(root->Open, 5, root, &dir, L"\\", EFI_FILE_MODE_READ, (UINT64)0))) return;
  for (;;) {
    UINTN sz = sizeof(buf); EFI_FILE_INFO *fi = (EFI_FILE_INFO *)buf;
    char low[40], key[24], label[32], stem[32]; CHAR16 path[100], opts[OPTS_MAX]; INTN icon, i;
    if (EFI_ERROR(uefi_call_wrapper(dir->Read, 3, dir, &sz, buf)) || sz == 0) break;
    if ((fi->Attribute & EFI_FILE_DIRECTORY) || StrLen(fi->FileName) > 36) continue;
    narrow(fi->FileName, low, 40, 1);
    if (!(low[0] == 'v' && low[1] == 'm' && low[2] == 'l' && low[3] == 'i' && low[4] == 'n' && low[5] == 'u' &&
          low[6] == 'z' && low[7] == '-')) continue;
    StrCpy(path, L"\\"); StrCat(path, fi->FileName);
    if (!stub_opts(root, path, opts) && !fw_opts(path, opts)) continue;
    if (*arch < 0) *arch = is_arch_vol(root);
    for (i = 0; low[8 + i] && i < 31; i++) stem[i] = low[8 + i];
    stem[i] = 0;
    kernel_label(stem, *arch || (stem[0] == 'l' && stem[1] == 'i' && stem[2] == 'n'), key, "kernel-", label, &icon);
    add_entry(key, label, icon, 0, h, path, opts);
  }
  uefi_call_wrapper(dir->Close, 1, dir);
}

static void scan_vol(EFI_HANDLE h, INTN idx, int isself) {
  EFI_FILE_IO_INTERFACE *fs; EFI_FILE_HANDLE root, dir; INTN found = 0; int arch = -1;
  if (EFI_ERROR(uefi_call_wrapper(BS->HandleProtocol, 3, h, &FSG, (void **)&fs))) return;
  if (EFI_ERROR(uefi_call_wrapper(fs->OpenVolume, 2, fs, &root))) return;
  if (!EFI_ERROR(uefi_call_wrapper(root->Open, 5, root, &dir, L"\\EFI", EFI_FILE_MODE_READ, (UINT64)0))) {
    UINT64 buf[64];
    for (;;) {
      UINTN sz = sizeof(buf); EFI_FILE_INFO *fi = (EFI_FILE_INFO *)buf;
      char key[24], raw[32], low[32], lbuf[32]; CHAR16 path[160], opts[OPTS_MAX]; INTN k;
      if (EFI_ERROR(uefi_call_wrapper(dir->Read, 3, dir, &sz, buf)) || sz == 0) break;
      if (!(fi->Attribute & EFI_FILE_DIRECTORY) || StrLen(fi->FileName) > 100) continue;
      narrow(fi->FileName, raw, 32, 0);
      narrow(fi->FileName, low, 32, 1);
      if (seq(low, ".") || seq(low, "..") || seq(low, "boot") || seq(low, "bootr")) continue;
      if (seq(low, "linux")) { INTN before = nents; scan_uki(h, root, &arch); found += nents - before; continue; }
      for (k = 0; k < NCANDS; k++) {
        StrCpy(path, L"\\EFI\\"); StrCat(path, fi->FileName); StrCat(path, L"\\"); StrCat(path, (CHAR16 *)cands[k]);
        if (exists(root, path)) {
          const char *label; INTN icon;
          classify_loader(root, &arch, low, raw, key, &label, &icon, lbuf);
          add_entry(key, label, icon, 0, h, path, NULL);
          found++;
          break;
        }
      }
      if (k == NCANDS && any_efi(root, fi->FileName, path, opts)) {
        const char *label; INTN icon;
        classify_loader(root, &arch, low, raw, key, &label, &icon, lbuf);
        add_entry(key, label, icon, 0, h, path, opts);
        found++;
      }
    }
    uefi_call_wrapper(dir->Close, 1, dir);
  }
  if (!found && !isself && exists(root, L"\\EFI\\BOOT\\BOOTX64.EFI")) {
    char key[24] = "disk0", label[32] = "Boot disk ";
    key[4] = '0' + (char)(idx % 10); label[10] = '1' + (char)(idx % 9); label[11] = 0;
    INTN icon = -1;
    if (arch < 0) arch = is_arch_vol(root);
    if (arch) { icon = 7; scpy(label, "Arch Linux", 32); scpy(key, "arch-boot", 24); }
    add_entry(key, label, icon, 0, h, L"\\EFI\\BOOT\\BOOTX64.EFI", NULL);
  }
  scan_kernels(h, root, &arch);
  if (exists(root, L"\\System\\Library\\CoreServices\\boot.efi"))
    add_entry("macos", "macOS", 4, 0, h, L"\\System\\Library\\CoreServices\\boot.efi", NULL);
  uefi_call_wrapper(root->Close, 1, root);
}

void scan_all(EFI_HANDLE image) {
  EFI_LOADED_IMAGE *li = NULL; EFI_HANDLE self = NULL, *hs = NULL; UINTN n = 0, i, sz = 8; UINT64 sup = 0;
  nents = 0;
  if (!EFI_ERROR(uefi_call_wrapper(BS->HandleProtocol, 3, image, &LIG, (void **)&li)) && li) self = li->DeviceHandle;
  if (!EFI_ERROR(uefi_call_wrapper(BS->LocateHandleBuffer, 5, ByProtocol, &FSG, NULL, &n, &hs))) {
    for (i = 0; i < n; i++) scan_vol(hs[i], (INTN)i, hs[i] == self);
    FreePool(hs);
  }
  if (!EFI_ERROR(uefi_call_wrapper(RT->GetVariable, 5, L"OsIndicationsSupported", &GVG, NULL, &sz, &sup)) && (sup & 1))
    add_entry("fw", "UEFI Firmware", -1, 1, NULL, NULL, NULL);
}

void settings_sync(void) {
  INTN i; UINT32 j;
  for (i = 0; i < nents; i++) {
    int f = 0;
    for (j = 0; j < cfg.n; j++) if (seq(cfg.e[j].key, ents[i].key)) { f = 1; break; }
    if (!f && cfg.n < MAXE) {
      scpy(cfg.e[cfg.n].key, ents[i].key, 24);
      cfg.e[cfg.n].name[0] = 0;
      cfg.e[cfg.n].hidden = (is_slot_b_name(ents[i].key) || is_slot_b_name(ents[i].label)) ? 1 : 0;
      cfg.n++;
    }
  }
  if (!cfg.def[0] && cfg.n) {
    for (j = 0; j < cfg.n; j++) {
      if (!cfg.e[j].hidden) { scpy(cfg.def, cfg.e[j].key, 24); break; }
    }
    if (!cfg.def[0]) scpy(cfg.def, cfg.e[0].key, 24);
  }
}

INTN build_view(VRow *all) {
  INTN n = 0, i; UINT32 j;
  for (j = 0; j < cfg.n; j++)
    for (i = 0; i < nents; i++) if (seq(cfg.e[j].key, ents[i].key)) { all[n].ent = i; all[n].sidx = (INTN)j; n++; break; }
  return n;
}

const char *disp_name(VRow v) { return cfg.e[v.sidx].name[0] ? cfg.e[v.sidx].name : ents[v.ent].label; }
