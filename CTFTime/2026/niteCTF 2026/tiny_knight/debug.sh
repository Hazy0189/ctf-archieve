#!/bin/bash
cd "$(dirname "$0")"
exec qemu-system-x86_64 -cdrom tinyknite.iso -cpu qemu64,+smap,+smep -m 256M -nographic -monitor none -no-reboot -s
