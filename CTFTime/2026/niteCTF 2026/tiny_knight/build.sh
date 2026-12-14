#!/bin/bash
#
# build.sh - compile the exploit and rebuild tinyknite.iso with it inside
#            the initramfs (/init.cpio).
#
# The ISO is ISO9660 + ISOLINUX (El Torito), so the old "mount -o rw" approach
# can never work.  Instead we:
#   1. extract the ISO read-only (no root / loop mount needed),
#   2. unpack /init.cpio, install ./exploit, repack it,
#   3. rebuild the ISO while replaying the original El Torito boot record.
#
set -euo pipefail
cd "$(dirname "$0")"

ISO="${1:-tinyknite.iso}"
EXPLOIT_SRC="exploit.c"
EXPLOIT_BIN="exploit"
INITRAMFS="/init.cpio"          # path of the initramfs inside the ISO

# --- sanity checks -----------------------------------------------------------
for tool in gcc cpio xorriso; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "[!] missing required tool: $tool" >&2
        exit 1
    }
done
[ -f "$ISO" ]            || { echo "[!] ISO not found: $ISO" >&2; exit 1; }
[ -f "$EXPLOIT_SRC" ]    || { echo "[!] source not found: $EXPLOIT_SRC" >&2; exit 1; }

# --- build the exploit -------------------------------------------------------
echo "[*] Building $EXPLOIT_BIN"
gcc "$EXPLOIT_SRC" -o "$EXPLOIT_BIN" --static -pthread

# --- scratch space -----------------------------------------------------------
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
ISO_DIR="$WORK/iso"
ROOTFS_DIR="$WORK/rootfs"
mkdir -p "$ISO_DIR" "$ROOTFS_DIR"

# --- extract ISO (read-only, no mount) --------------------------------------
echo "[*] Extracting $ISO"
xorriso -osirrox on -indev "$ISO" -extract / "$ISO_DIR" >/dev/null

[ -f "$ISO_DIR$INITRAMFS" ] || {
    echo "[!] $INITRAMFS not found inside $ISO" >&2
    exit 1
}

# --- unpack initramfs --------------------------------------------------------
echo "[*] Unpacking $INITRAMFS"
( cd "$ROOTFS_DIR" && cpio -idm --quiet --no-absolute-filenames < "$ISO_DIR$INITRAMFS" )

# --- inject the exploit ------------------------------------------------------
install -m 0755 "$EXPLOIT_BIN" "$ROOTFS_DIR/exploit"

# --- repack initramfs --------------------------------------------------------
echo "[*] Repacking $INITRAMFS"
NEW_INITRAMFS="$WORK/init.cpio"
( cd "$ROOTFS_DIR" && find . -print0 | cpio --null -o -H newc --quiet ) > "$NEW_INITRAMFS"

# --- rebuild the ISO, replaying the original boot record ---------------------
echo "[*] Rebuilding $ISO"
NEW_ISO="$WORK/tinyknite.iso"
xorriso -indev "$ISO" \
        -outdev "$NEW_ISO" \
        -boot_image any replay \
        -overwrite on \
        -map "$NEW_INITRAMFS" "$INITRAMFS" \
        -commit >/dev/null

# keep a pristine copy the first time we overwrite the image
[ -f "$ISO.orig" ] || cp -p "$ISO" "$ISO.orig"
mv -f "$NEW_ISO" "$ISO"

echo "[+] Done. Run ./run.sh and type /exploit inside the guest."
