#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "$0")/../.." && pwd)"
DATA="$(cd -- "$ROOT/.." && pwd)"
TOOLS="$DATA/工具"
SDK="$DATA/netbridgeforswarm/netbridgeforswarm-feature-netbridge-wzc-v0.8.0-full"
REFERENCE="$SDK/nonros_preview/netbridge"
DEPS="$TOOLS/netbridge-v080/g11-deps"
WORK="${GCS_ARM_WORK:-$DEPS}"
COMMON="$TOOLS/netbridge-v06"
PREFIX="$DEPS/armhf"
TOOLCHAIN="${G11_TOOLCHAIN:-$TOOLS/G11工具链/gcc-arm-8.2-2018.08-x86_64-arm-linux-gnueabihf}"
ZENOH="$COMMON/zenoh-armv7-verified"
export CC="$TOOLCHAIN/bin/arm-linux-gnueabihf-gcc"
export CXX="$TOOLCHAIN/bin/arm-linux-gnueabihf-g++"
export G11_TOOLCHAIN_PREFIX="${CC%gcc}"
export G11_SYSROOT="$("$CC" -print-sysroot)"
export G11_TARGET_PREFIX="$PREFIX"
export LD_LIBRARY_PATH="$COMMON/sysroot/usr/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}"
TC="$REFERENCE/cmake/toolchains/g11-armv7.cmake"
PROTOC="$COMMON/sysroot/usr/bin/protoc"
JOBS="${GCS_ARM_JOBS:-4}"

configure_dep() {
    cmake -S "$1" -B "$2" -DCMAKE_TOOLCHAIN_FILE="$TC" -DCMAKE_BUILD_TYPE=MinSizeRel \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_INSTALL_LIBDIR=lib "${@:3}"
}

mkdir -p "$PREFIX" "$WORK/src"
mkdir -p "$PREFIX/include" "$PREFIX/lib"
cp -a /usr/include/nlohmann "$PREFIX/include/"
mode="${1:-}"
if [[ $mode == --dependencies || $mode == --openssl || $mode == --protobuf || $mode == --draco ]]; then
    for name in protobuf openssl; do
        if [[ $mode != --dependencies && $mode != --"$name" ]]; then continue; fi
        if [[ ! -f "$WORK/src/$name/.extracted" ]]; then
            mkdir -p "$WORK/src/$name"
            tar xf "$DEPS/$name.tar.gz" -C "$WORK/src/$name" --strip-components=1
            touch "$WORK/src/$name/.extracted"
        fi
    done
    if [[ ( $mode == --dependencies || $mode == --openssl ) && ! -f "$PREFIX/lib/libcrypto.a" ]]; then
        mkdir -p "$WORK/openssl-build"
        (
            cd "$WORK/openssl-build"
            env -u CC -u CXX perl "$WORK/src/openssl/Configure" linux-armv4 \
                --cross-compile-prefix="$G11_TOOLCHAIN_PREFIX" --prefix="$PREFIX" --libdir=lib \
                no-shared no-tests no-docs no-apps no-module -Os -fPIC
            make -j"$JOBS" build_libs
            make install_dev
        )
    fi
    if [[ ( $mode == --dependencies || $mode == --protobuf ) && ! -f "$PREFIX/lib/libprotobuf.a" ]]; then
        configure_dep "$WORK/src/protobuf" "$WORK/protobuf-build" -Dprotobuf_BUILD_TESTS=OFF \
            -Dprotobuf_BUILD_PROTOC_BINARIES=OFF -Dprotobuf_WITH_ZLIB=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5
        cmake --build "$WORK/protobuf-build" --target libprotobuf --parallel "$JOBS"
        mkdir -p "$PREFIX/include/google" "$PREFIX/lib"
        cp -a "$WORK/src/protobuf/src/google/protobuf" "$PREFIX/include/google/"
        cp "$WORK/protobuf-build/libprotobuf.a" "$PREFIX/lib/"
    fi
    if [[ ( $mode == --dependencies || $mode == --draco ) && ! -f "$PREFIX/lib/libdraco.a" ]]; then
        draco_src="${GCS_DRACO_TREE:-$SDK/third_party/draco}"
        configure_dep "$draco_src" "$WORK/draco-build" -DDRACO_TESTS=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5
        cmake --build "$WORK/draco-build" --target draco_static --parallel "$JOBS"
        # Compile only the SDK's point codec, without Draco command-line executables.
        cp "$WORK/draco-build/libdraco.a" "$PREFIX/lib/"
        mkdir -p "$PREFIX/include/draco"
        cp "$WORK/draco-build/draco/draco_features.h" "$PREFIX/include/draco/"
    fi
    exit 0
fi

BUILD="${GCS_ARM_BUILD:-$TOOLS/netbridge-v080/g11-build}"
cmake -S "$ROOT/controller/netbridge" -B "$BUILD" -DCMAKE_BUILD_TYPE=MinSizeRel \
    -DCMAKE_TOOLCHAIN_FILE="$TC" -DGCS_NETBRIDGE_BUILD_RUNTIME=ON -DGCS_NETBRIDGE_BUILD_G11=ON \
    -DNETBRIDGE_SOURCE="$REFERENCE" -DZENOHCXX_SOURCE="$COMMON/deps/zenoh-cpp" \
    -Dzenohc_DIR="$ZENOH/lib/cmake/zenohc" -DGCS_ZENOH_RUNTIME_DIR="$ZENOH/lib" -DGCS_JSON_INCLUDE="$PREFIX/include" \
    -DProtobuf_INCLUDE_DIR="$PREFIX/include" -DProtobuf_LIBRARY="$PREFIX/lib/libprotobuf.a" \
    -DProtobuf_PROTOC_EXECUTABLE="$PROTOC" -DOPENSSL_ROOT_DIR="$PREFIX" -DOPENSSL_USE_STATIC_LIBS=ON \
    -DGCS_DRACO_SOURCE="${GCS_DRACO_TREE:-$SDK/third_party/draco}/src" -DGCS_DRACO_CONFIG="$PREFIX/include" \
    -DGCS_DRACO_LIBRARY="$PREFIX/lib/libdraco.a" -DGCS_HTTPLIB_INCLUDE="$DEPS" \
    -DCMAKE_BUILD_WITH_INSTALL_RPATH=ON -DCMAKE_INSTALL_RPATH='$ORIGIN'
cmake --build "$BUILD" --target gcs_netbridge gcs-netbridge-native-check --parallel "$JOBS"
OUT="$ROOT/controller/dist/g11/netbridge"
mkdir -p "$OUT"
cp "$BUILD/libgcs_netbridge.so" "$BUILD/gcs-netbridge-native-check" "$ZENOH/lib/libzenohc.so" "$OUT/"
cp -L "$("$CC" -print-file-name=libatomic.so.1)" "$OUT/libatomic.so.1"
STRIP="${G11_TOOLCHAIN_PREFIX}strip"
"$STRIP" --strip-unneeded "$OUT/libgcs_netbridge.so" "$OUT/gcs-netbridge-native-check"
if [[ -f "$DEPS/httplib.h" ]]; then
    cmake --build "$BUILD" --target gcs-netbridge-observe --parallel "$JOBS"
    cp "$BUILD/gcs-netbridge-observe" "$OUT/"
    "$STRIP" --strip-unneeded "$OUT/gcs-netbridge-observe"
fi
cp "$ROOT/controller/tools/run-g11-netbridge-device.sh" "$OUT/../run.sh"
mkdir -p "$OUT/../maps"
cp "$DATA/assets/maps/1118_topology/controller/cloud.gcp" "$DATA/assets/maps/1118_topology/controller/cloud.gcp.topo" "$OUT/../maps/"
if [[ -f "$DATA/assets/maps/1118_topology/controller/cloud.gcp.ground" ]]; then
    cp "$DATA/assets/maps/1118_topology/controller/cloud.gcp.ground" "$OUT/../maps/"
fi
echo "G11 communication binaries: $OUT"
