#!/usr/bin/env bash
set -euo pipefail
PROJECT_ROOT="$(cd -- "$(dirname -- "$0")/../.." && pwd)"
DATA_ROOT="$(cd -- "$PROJECT_ROOT/.." && pwd)"
BUILD="$DATA_ROOT/工具/g11-native-preview"
PREVIEW="$BUILD/gcs-g11-preview"
rebuild=false
if [[ ${1:-} == --rebuild ]]; then
    rebuild=true
    shift
fi
if [[ $rebuild == true || ! -x "$PREVIEW" ]]; then
    cmake -S "$PROJECT_ROOT/controller/lvgl" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release
    cmake --build "$BUILD" --parallel 4
fi
export GCS_CLOUD_PATH="${GCS_CLOUD_PATH:-$DATA_ROOT/assets/maps/1118_topology/controller/cloud.gcp}"
exec "$PREVIEW" "$@"
