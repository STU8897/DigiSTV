#!/usr/bin/env bash
# Build the DigiSTV overlay-app blob (DigiSTV.app).
# Same contract as the other apps of the F4HWN firmware: run from this app's
# directory (App/apps/digistv/), by ../../../compile-app.sh inside the
# uvk1-uvk5v3 Docker image, or by hand with arm-none-eabi-gcc in PATH.
set -euo pipefail

APP="$(basename "$PWD")"            # digistv
APP_NAME="DigiSTV"                  # <-- the only per-app line
APP_VER="1.0"
APP_API_MIN=3                       # asset_read, append_u32, af_capture_*, cycles_48mhz, blit_page
APP_VMA=${APP_VMA:-0x20000280}      # pinned overlay VMA (Core/py32f071xb.ld)
OUT="${APP_NAME// /}"

CC=/opt/toolchain/bin/arm-none-eabi-gcc
OBJCOPY=/opt/toolchain/bin/arm-none-eabi-objcopy
command -v arm-none-eabi-gcc >/dev/null 2>&1 && { CC=arm-none-eabi-gcc; OBJCOPY=arm-none-eabi-objcopy; }

CFLAGS="-mcpu=cortex-m0plus -mthumb -Os -fno-jump-tables -std=gnu11 -ffreestanding -fno-builtin -fno-common \
  -fomit-frame-pointer -ffunction-sections -fdata-sections -Wall -Wextra"
LDFLAGS="-nostdlib -nostartfiles -T app.ld -Wl,--defsym,APP_VMA=${APP_VMA} \
  -Wl,--gc-sections -Wl,-Map=${APP}.map -Wl,--build-id=none -Wl,--no-warn-rwx-segments"

rm -f ./*.app ./*.elf ./*.bin ./*.o

step() { printf '\r  [%d/4] %-8s' "$1" "$2"; }
trap 'printf "\r  build failed            \n"' ERR

step 1 assets  ; APP_VER="$APP_VER" python3 ./gen_assets.py "${APP}_assets.bin" "${APP}_assets.h"
step 2 compile ; "$CC" $CFLAGS $LDFLAGS "${APP}_app.c" -lgcc -o "${APP}.elf" \
                   || { "$CC" $CFLAGS -c "${APP}_app.c" -o "${APP}.o"; false; }
step 3 objcopy ; "$OBJCOPY" -O binary "${APP}.elf" "${APP}.bin"
step 4 pack    ; python3 ../pack_app.py "${APP}.bin" "${OUT}.app" \
                   --name "$APP_NAME" --ver "$APP_VER" --api-min "$APP_API_MIN" --vma "${APP_VMA}" \
                   --shortcut none --assets "${APP}_assets.bin" >/dev/null
trap - ERR

BYTES=$(wc -c < "${APP}.bin")
if [ "$BYTES" -gt 4096 ]; then
  printf '\r  OVERFLOWS 4 KiB (%d B)     \n' "$BYTES"; exit 1
fi
printf '\r  OK %-8s %4d B  (%3d%% of 4 KiB)  ->  %s.app   \n' "$APP_NAME" "$BYTES" "$(( BYTES * 100 / 4096 ))" "$OUT"
