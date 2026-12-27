#!/bin/sh
# boot2'yi GCC ile derler: boot2.bin
# Kullanim: SDK=<simplelink_cc2640r2_sdk yolu> ./build_boot2.sh
set -e
cd "$(dirname "$0")"
: "${SDK:=$HOME/ti/simplelink_cc2640r2_sdk_5_30_00_03}"
CFLAGS="-mcpu=cortex-m3 -mthumb -Os -fno-tree-loop-distribute-patterns -fno-delete-null-pointer-checks -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter -Wno-array-bounds -DDeviceFamily_CC26X0R2 -I$SDK/source -I."
arm-none-eabi-gcc $CFLAGS -c boot2_main.c -o boot2_main.o
arm-none-eabi-gcc $CFLAGS -c boot2_startup.c -o boot2_startup.o
arm-none-eabi-gcc $CFLAGS -c esp_link.c -o esp_link.o
arm-none-eabi-gcc -mcpu=cortex-m3 -mthumb -nostartfiles -nostdlib -Wl,--gc-sections -Wl,-Map=boot2.map -T boot2.ld \
    boot2_startup.o boot2_main.o esp_link.o \
    $SDK/source/ti/devices/cc26x0r2/driverlib/bin/gcc/driverlib.lib -lgcc -o boot2.elf
arm-none-eabi-size boot2.elf
arm-none-eabi-objcopy -O binary boot2.elf boot2.bin
