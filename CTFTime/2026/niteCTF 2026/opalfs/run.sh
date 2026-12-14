#!/bin/sh
ACCEL="-enable-kvm -cpu host"
[ -w /dev/kvm ] || ACCEL="-cpu qemu64,+smep,+smap"
exec qemu-system-x86_64 \
    -m 256M -smp 2 \
    $ACCEL \
    -kernel "$(dirname "$0")/bzImage" \
    -initrd "${INITRD:-$(dirname "$0")/initramfs.cpio.gz}" \
    -append "console=ttyS0 quiet loglevel=3 kaslr pti=on oops=panic panic=-1 panic_on_warn=1 ${EXTRA_APPEND}" \
    -nographic -no-reboot -monitor none -snapshot -nic none
