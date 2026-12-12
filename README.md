# boot.R: a standalone UEFI bootloader

<img src="assets/boot.R.png" width="128" align="right" alt="boot.R icon">

[![release](https://gitlab.com/azevedomedia/boot.r/-/badges/release.svg)](https://gitlab.com/azevedomedia/boot.r/-/releases)
[![licence: GPL-3.0-or-later](https://img.shields.io/badge/licence-GPL--3.0--or--later-blue.svg)](LICENSE)

<p style="background-color:#ffeb3b;color:#000;padding:12px 16px;border-radius:6px;">
<strong>Use at your own risk.</strong> A boot manager runs before your operating system. boot.R has been tested in QEMU/OVMF, not on real hardware. Keep a live USB, and try it from a USB stick (<code>make image</code>) before installing it to your internal drive.
</p>

![boot.R menu](docs/menu.png)

A UEFI application written in plain C with no libraries (it carries its own tiny UEFI header, `src/uefi.h`), structured like rEFInd: scan every FAT volume's `\EFI\*` for loaders, draw a graphical menu through the Graphics Output Protocol, then `LoadImage`/`StartImage` the chosen one. The look and every setting from the prototype are implemented in the app itself.

## Build
Needs only a mingw-w64 cross compiler. It produces a PE32+ EFI application, so it builds the same on macOS and Linux.
```
brew install mingw-w64                      # Debian/Ubuntu: sudo apt install gcc-mingw-w64-x86-64
make                                        # -> bootR.efi (about 33 MB with photo themes, no dependencies)
make sign                                   # Authenticode-sign bootR.efi with keys/boot-r-sb.key
make image                                  # -> bootR.img, a 64 MiB USB-ready disk image (GPT + FAT32 ESP)
make dist                                   # -> dist/EFI/BOOT/BOOTX64.EFI, to copy onto an existing FAT32 stick
make deb                                    # -> boot-r_1.5.3_amd64.deb (Debian/Ubuntu package)
make flatpak                                # builds and installs the Flatpak (Linux, needs flatpak-builder)
make demo                                   # run in QEMU + OVMF with fake systems (needs qemu)
```
## Write the USB image
`bootR.img` boots on any x86_64 UEFI machine. With Secure Boot on, enroll `assets/boot-r-sb.cer` first (or turn Secure Boot off). It erases the stick. Pick the disk carefully:
```
diskutil list                               # find the stick, e.g. /dev/disk4 (check the size!)
diskutil unmountDisk /dev/disk4
sudo dd if=bootR.img of=/dev/rdisk4 bs=4m && diskutil eject /dev/disk4     # Linux: of=/dev/sdX bs=4M status=progress; sync
```
Or use balenaEtcher / Raspberry Pi Imager and choose `bootR.img`. Then pick the stick in your firmware's boot menu (F12, F8, Esc or Option, depending on the vendor).

## Install
**Debian / Ubuntu (recommended):** download `boot-r_1.5.3_amd64.deb` from the [latest release](https://gitlab.com/azevedomedia/boot.r/-/releases/permalink/latest), then `sudo apt install ./boot-r_1.5.3_amd64.deb` and run `sudo boot-r-install`. Installing the package changes nothing on its own; the command adds boot.R to your EFI partition, then opens a terminal window saying "boot.r successfully completed". With Secure Boot on, it starts boot.R through the distribution shim and asks you to enroll `boot-r-sb.cer`; confirm that enrollment in MokManager on the next reboot. `sudo boot-r-install --uninstall` removes it, and so does removing the package.

**Flatpak (self-hosted, optional):** download `boot-r.flatpak` from the [latest release](https://gitlab.com/azevedomedia/boot.r/-/releases/permalink/latest), then `flatpak install --user ./boot-r.flatpak` and open boot.R from the app menu. A sandbox cannot write to the EFI partition, so it asks the host to run the installer through `flatpak-spawn --host` and `pkexec`. That needs the `org.freedesktop.Flatpak` permission (Flathub does not accept it), plus `efibootmgr` and polkit on the host. Build it yourself with `make flatpak`.

**Flatpak, one step (from a source checkout, optional):** `./install-flatpak.sh` (run as your normal user, not root) does the whole thing: installs any missing host tools (`flatpak`, `flatpak-builder`, `efibootmgr`, `pkexec`, `zenity`), the Flatpak SDK and LLVM compiler, builds and installs the Flatpak, runs it to add boot.R to the EFI partition, moves boot.R to the front of the boot order, then shows an alert window. It asks for your password with `sudo` in a terminal, or a graphical polkit prompt otherwise. Remove it with `flatpak run io.bootr.BootR --uninstall`.

**Any Linux, from a source checkout:** the same installer as the package, run from the build directory.
```
sudo apt install efibootmgr
sudo ./install.sh
```
Copies the app to `<ESP>/EFI/bootR/` and adds it as the first boot entry, labelled `boot.R`. Existing entries stay; remove it with `efibootmgr -B`.

## Keys
- Left / Right: select a system. Enter: boot it. R: rescan.
- Up from the tiles: focus Rescan or Settings (Left/Right to switch, Enter to activate, Down to return).
- Any key cancels the auto-boot countdown.
- Settings: Default system, auto-boot timer, hide hints and Theme (Classic, Mist, Sandstorm), then the system list. Up/Down move between rows, Left/Right change a value, Enter activates. Esc or the back button leaves. In "Edit operating systems": pencil renames (type, Enter saves, Esc cancels), eye hides, arrows reorder.

## How it maps to rEFInd
| Piece | here | rEFInd |
| --- | --- | --- |
| Discover systems | `src/store.c` scan_all | `main.c` ScanForLoaders |
| Draw | `src/gfx.c` GOP back buffer + Blt | `screen.c` |
| Menu | `src/main.c` draw_menu | `menu.c` |
| Boot | LoadImage/StartImage in boot() | `launch_efi.c` |
| Firmware entry | sets OsIndications, cold reset | same |
| Settings | UEFI NVRAM variable `BootMenuSettings` | `refind.conf` |
| UEFI types, runtime glue | `src/uefi.h`, `src/rt.c` | gnu-efi / EDK2 |

The boot.R icon (`assets/boot.R.png`) is embedded two ways: as a pixel array in `src/icon.c` (drawn in the menu header and boot splash; regenerate with `tools/mkicon.py`) and as a Windows icon resource in the `.efi` itself, so it shows in Windows Explorer. `assets/boot.R.icns` is the macOS version. UEFI firmware has no app-icon concept, so the boot menu entry itself shows firmware's own graphic.

`src/assets.c` holds the generated font bitmaps, brand logos (Simple Icons) and UI icons (Lucide), so the app has no files to load. The large logo masks in `src/logos2.c` are rendered from the vectors in `assets/logos/` (Simple Icons, plus the Bazzite press kit logo) by `tools/mklogos.py`.

## Notes
- **Tested in QEMU + OVMF only:** the menu, boot handoff, settings (timer, hide hints, rename, hide, reorder, default system), persistence across reboots, and the USB image. Real firmware is unproven.
- Logos: Ubuntu (plus Kubuntu, Xubuntu, Lubuntu, Ubuntu MATE, Budgie, Studio, Cinnamon, Edubuntu), Windows, macOS, Debian, Pop!_OS, Fedora, Linux Mint, Arch, Manjaro, openSUSE, Zorin, Deepin, elementary, EndeavourOS, Raspberry Pi OS, KDE neon, MX Linux, Vanilla OS, NixOS, FreeBSD, Red Hat, Garuda, Bazzite, Android x86, Solus, CachyOS, Rocky, Gentoo, Void, Kali, ParrotOS, Alpine, Slackware. Flavours are matched by their \`\EFI\` folder name; most install under \`\EFI\ubuntu\`, so they show as Ubuntu. macOS shows up via OpenCore (\`\EFI\OC\`) or a readable \`\System\Library\CoreServices\boot.efi\`.
- Arch Linux: found however it is booted. GRUB, systemd-boot, rEFInd, Limine, Syslinux and Gummiboot directories on a volume that looks like Arch (kernel or initramfs in the ESP root, `arch*.conf` entries, `arch-linux*.efi`) show as "Arch Linux (loader)"; unified kernel images in `\EFI\Linux` (mkinitcpio's `arch-linux.efi`, `-lts`, and `-fallback`, which starts hidden) show one entry each; and bare EFISTUB kernels in the ESP root (`vmlinuz-linux`, `-lts`, `-zen`, `-hardened`) are listed when a `\loader\entries\*.conf` or an `efibootmgr --unicode` firmware entry gives their command line (without one the kernel would panic, so they are skipped). Not tested on a real Arch install: the firmware-entry lookup was written to the UEFI spec but could not be exercised in QEMU.
- Detected systems: other `\EFI\<dir>` loaders show with a disk icon. A volume with only a fallback `BOOTX64.EFI` shows as "Boot disk".
- Immutable Linux operating systems (e.g. Bazzite, SteamOS): Slot B / Slot 2 options are automatically hidden from the main bootloader menu by default. They are listed in Settings ("Edit operating systems") where users can toggle the eye icon to make them visible on the main menu whenever needed.
- Names are the distro folder name, not the version (Ubuntu, not Ubuntu 24.04). Rename in Settings.
- ASCII text only, x86_64 only. The menu uses the monitor's native resolution (from its EDID), up to 3840x2160, including 4K-class modes such as 3200x1800 and 3840x2160. If the firmware publishes no EDID, it keeps the firmware's mode when that is at least 1366x768 and at most 3840x2160; otherwise it picks the largest mode that fits in 3840x2160.
- Secure Boot: `bootR.efi` is Authenticode-signed with the boot.R certificate (`assets/boot-r-sb.crt`). Firmware trusts that signature after the certificate is enrolled in the UEFI signature database, or when boot.R is started by shim after the certificate is enrolled as a Machine Owner Key. The private key is not in the repository. Microsoft has not signed this binary, so stock firmware will not accept it until the certificate is enrolled. Loaders that boot.R starts must themselves be acceptable to Secure Boot.

## Screenshots
![settings](docs/settings.png)

| Mist | Sandstorm |
| --- | --- |
| ![Mist theme](docs/preview-mist.png) | ![Sandstorm theme](docs/preview-sandstorm.png) |

## Licence
boot.R is free software under the [GNU General Public License v3.0 or later](LICENSE). Copyright (C) 2026 Steven Azevedo.

The embedded brand logos come from [Simple Icons](https://simpleicons.org) (CC0-1.0), except the Bazzite logo, which is from the [Bazzite press kit](https://github.com/ublue-os/bazzite/tree/main/press_kit) (Apache-2.0), and the UI icons from [Lucide](https://lucide.dev) (ISC). The logos are trademarks of their owners and appear only to identify the operating systems they belong to.
