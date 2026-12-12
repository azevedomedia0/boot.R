#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Steven Azevedo
# Builds bootR.efi with clang + lld-link (the Flatpak SDK has no mingw). Run from the repository root.
set -eu
# Same freestanding flags as the Makefile. Backdrop files are raw photo arrays, so they are
# compiled at -O0 (as are the generated logo and large-font tables): optimising hundreds of thousands of integer initialisers does not change the bytes.
CFLAGS="--target=x86_64-pc-windows-msvc -std=gnu11 -Wall -ffreestanding -fshort-wchar -fno-stack-protector \
  -fno-stack-check -mno-red-zone -mno-stack-arg-probe -fno-builtin -fno-asynchronous-unwind-tables -fno-unwind-tables"
objs=""
for f in main gfx store mouse hid i2chid assets icon rt; do
  echo "cc src/$f.c"
  clang $CFLAGS -O2 -c "src/$f.c" -o "src/$f.o"
  objs="$objs src/$f.o"
done
for f in bgimg bgmetal bgsand logos2 fontbig; do
  echo "cc src/$f.c"
  clang $CFLAGS -O0 -c "src/$f.c" -o "src/$f.o"
  objs="$objs src/$f.o"
done
lld-link /nodefaultlib /subsystem:efi_application /entry:efi_main /base:0x100000 /filealign:512 /opt:ref \
  /out:bootR.efi $objs
