#!/usr/bin/env bash
set -euo pipefail
PROJECT_ROOT="$(cd -- "$(dirname -- "$0")/../.." && pwd)"
DATA_ROOT="$(cd -- "$PROJECT_ROOT/.." && pwd)"
SDK="${G11_SDK:-$DATA_ROOT/g11-sdk}"
STAGE="${G11_BUILD_DIR:-$DATA_ROOT/工具/g11-arm-build}"
TOOLCHAIN="${G11_TOOLCHAIN:-$DATA_ROOT/工具/G11工具链/gcc-arm-8.2-2018.08-x86_64-arm-linux-gnueabihf}"
OUT="$PROJECT_ROOT/controller/dist/g11"
EVIDENCE="${G11_EVIDENCE_DIR:-$DATA_ROOT/验收记录/G11原生迁移_2026-12-09}"
BASELINE=b3917ed3c3a0eef0afc6548ba6a00cffc61d2293
CC="$TOOLCHAIN/bin/arm-linux-gnueabihf-gcc"
test -x "$CC" || { echo "Missing verified Arm 8.2 toolchain: $CC" >&2; exit 1; }
test "$(git -C "$SDK" rev-parse HEAD)" = "$BASELINE" || { echo 'SDK baseline changed; review first.' >&2; exit 1; }
mkdir -p "$STAGE" "$OUT" "$EVIDENCE"
if test ! -f "$STAGE/sdk-baseline.txt"; then
  test -z "$(ls -A "$STAGE")" || { echo 'Build staging directory is not empty.' >&2; exit 1; }
  git -C "$SDK" archive "$BASELINE" | tar -xf - -C "$STAGE"
  printf '%s\n' "$BASELINE" > "$STAGE/sdk-baseline.txt"
fi
test "$(cat "$STAGE/sdk-baseline.txt")" = "$BASELINE" || exit 1
build_app() {
  local native="$1" log="$2"
  if ! make -C "$STAGE/app" -j4 default GCS_NATIVE_UI="$native" CC="$CC" \
       AR="$TOOLCHAIN/bin/arm-linux-gnueabihf-ar" \
       LD="$TOOLCHAIN/bin/arm-linux-gnueabihf-ld" > "$log" 2>&1; then
    tail -n 60 "$log" >&2
    return 1
  fi
}
if test ! -f "$OUT/vendor-baseline-app"; then
  echo 'Building unmodified vendor app with Arm GCC 8.2...'
  build_app 0 "$EVIDENCE/arm-baseline-build.log"
  cp "$STAGE/app/output/app" "$OUT/vendor-baseline-app"
fi
test -f "$SDK/gcs-overlay.json" || { echo 'Run prepare_g11_sdk.py first.' >&2; exit 1; }
cp "$SDK/app/Makefile" "$STAGE/app/Makefile"
cp "$SDK/app/lv_drivers/indev/evdev.c" "$STAGE/app/lv_drivers/indev/evdev.c"
cp "$SDK/app/yunzhuo/yunzhuo_main.c" "$STAGE/app/yunzhuo/yunzhuo_main.c"
cp "$SDK/app/yunzhuo/lvgl_ui/main_pages/ui_video.c" "$STAGE/app/yunzhuo/lvgl_ui/main_pages/ui_video.c"
mkdir -p "$STAGE/app/yunzhuo/lvgl_ui/gcs_native"
cp "$SDK/app/yunzhuo/lvgl_ui/gcs_native/"* "$STAGE/app/yunzhuo/lvgl_ui/gcs_native/"
echo 'Building integrated LVGL ground station...'
build_app 1 "$EVIDENCE/arm-native-build.log"
cp "$STAGE/app/output/app" "$OUT/app"
cp "$PROJECT_ROOT/controller/tools/g11-boot-app.sh" "$OUT/boot-app.sh"
"$TOOLCHAIN/bin/arm-linux-gnueabihf-readelf" -h -A -d "$OUT/app" > "$EVIDENCE/arm-elf.txt"
sha256sum "$OUT/vendor-baseline-app" "$OUT/app" > "$EVIDENCE/arm-app-sha256.txt"
cp "$SDK/gcs-overlay.json" "$OUT/source.json"
python3 "$PROJECT_ROOT/controller/tools/verify_g11_artifact.py" --sdk "$SDK" --toolchain "$TOOLCHAIN" --evidence "$EVIDENCE"
echo "Built: $OUT/app"
echo 'Build only: no device upload, firmware packaging, installation or flashing.'
