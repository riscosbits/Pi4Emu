#!/bin/sh
set -eu
cd "$(dirname "$0")"
prefix="${CROSS_COMPILE:-arm-none-eabi-}"
out=$(mktemp -d)
trap 'rm -f "$out/usb.elf" "$out/usb.ld"; rmdir "$out"' EXIT
cat >"$out/usb.ld" <<'LD'
ENTRY(_start)
SECTIONS {
 . = 0x8000;
 .text : { *(.entry) *(.text*) *(.rodata*) *(.data*) }
 . = ALIGN(4);
 __bss_start__ = .;
 .bss : { *(.bss*) *(COMMON) }
 . = ALIGN(4);
 __bss_end__ = .;
 ASSERT(. < 0xc000, "Pi4USB too large")
 /DISCARD/ : { *(.comment) *(.ARM.exidx*) }
}
LD
"${prefix}gcc" -marm -march=armv7ve -mfloat-abi=soft -Os -Wall -Werror -ffreestanding -fno-builtin -nostdlib -Wl,-T,"$out/usb.ld" Pi4USB.c -o "$out/usb.elf"
"${prefix}objcopy" -O binary "$out/usb.elf" Pi4USB,ff8
wc -c Pi4USB,ff8
