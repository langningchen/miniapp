#!/usr/bin/env bash
# Build the Anki C ABI bridge.
#
# Usage:
#   tools/build.sh            # host debug check + release build (x86_64)
#   tools/build.sh host       # host release build -> target/release/libanki.so
#   tools/build.sh armv7      # armv7 release build -> libanki-armv7.so
#   tools/build.sh y09        # armv7 uClibc release build -> libanki-y09.so (Y09 / RV1106)
#   tools/build.sh check      # cargo check (host)
#
# Environment overrides:
#   ARM_TOOLCHAIN_DIR  cross toolchain directory
#                      (default: ../jsapi/toolchains/arm-unknown-linux-gnueabihf)
#   UCLIBC_TOOLCHAIN_DIR  Bootlin armv7-eabihf--uclibc toolchain directory for
#                      the y09 mode (default: ../jsapi/toolchains/
#                      armv7-eabihf--uclibc--stable-2021.05-1)
#   PROTOC             path to host protoc (auto-downloaded into .tools/protoc
#                      if missing)
#   CARGO              cargo binary (default: cargo, falling back to ~/.cargo/bin/cargo)
set -euo pipefail

PROJECT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$PROJECT_DIR"

MODE=${1:-host}
TARGET_TRIPLE=armv7-unknown-linux-gnueabihf
TOOLCHAIN_DIR=${ARM_TOOLCHAIN_DIR:-"$PROJECT_DIR/../jsapi/toolchains/arm-unknown-linux-gnueabihf"}

if [ -z "${CARGO:-}" ]; then
  if command -v cargo >/dev/null 2>&1; then
    CARGO=$(command -v cargo)
  elif [ -x "$HOME/.cargo/bin/cargo" ]; then
    CARGO="$HOME/.cargo/bin/cargo"
  else
    echo "cargo not found; add it to PATH or set CARGO=..." >&2
    exit 1
  fi
fi

if [ -z "${PROTOC:-}" ]; then
  if [ -x "$PROJECT_DIR/.tools/protoc/bin/protoc" ]; then
    PROTOC="$PROJECT_DIR/.tools/protoc/bin/protoc"
  elif [ -x /tmp/protoc/bin/protoc ]; then
    PROTOC=/tmp/protoc/bin/protoc
  elif command -v protoc >/dev/null 2>&1; then
    PROTOC=$(command -v protoc)
  else
    echo "protoc not found; downloading a host copy into .tools/protoc"
    "$PROJECT_DIR/tools/fetch_protoc.sh"
    PROTOC="$PROJECT_DIR/.tools/protoc/bin/protoc"
  fi
fi
export PROTOC

case "$MODE" in
  check)
    "$CARGO" check --manifest-path "$PROJECT_DIR/Cargo.toml"
    ;;
  host)
    "$CARGO" build --release --manifest-path "$PROJECT_DIR/Cargo.toml"
    echo "host library: $PROJECT_DIR/target/release/libanki.so"
    ;;
  armv7)
    CC_BIN="$TOOLCHAIN_DIR/bin/arm-unknown-linux-gnueabihf-gcc"
    AR_BIN="$TOOLCHAIN_DIR/bin/arm-unknown-linux-gnueabihf-ar"
    if [ ! -x "$CC_BIN" ] && [ -x "$PROJECT_DIR/../jsapi/toolchains/arm-glibc219-gcc" ]; then
      # 兼容设备1 glibc 2.23 的包装编译器（Bootlin gcc + glibc 2.19 sysroot）。
      CC_BIN="$PROJECT_DIR/../jsapi/toolchains/arm-glibc219-gcc"
      AR_BIN="$PROJECT_DIR/../jsapi/toolchains/armv7-eabihf--glibc--stable-2021.05-1/bin/arm-buildroot-linux-gnueabihf-ar"
    fi
    if [ ! -x "$CC_BIN" ]; then
      echo "cross compiler not found: $CC_BIN" >&2
      echo "set ARM_TOOLCHAIN_DIR to the crosstool-NG arm-unknown-linux-gnueabihf toolchain" >&2
      exit 1
    fi
    export CC_armv7_unknown_linux_gnueabihf="$CC_BIN"
    export AR_armv7_unknown_linux_gnueabihf="$AR_BIN"
    export CARGO_TARGET_ARMV7_UNKNOWN_LINUX_GNUEABIHF_LINKER="$CC_BIN"
    # Some C build scripts (zstd-sys, libsqlite3-sys, ring) use these too.
    export CC_armv7_unknown_linux_gnueabihf_cc="$CC_BIN"
    "$CARGO" build --release --target "$TARGET_TRIPLE" --manifest-path "$PROJECT_DIR/Cargo.toml"
    ARTIFACT="$PROJECT_DIR/target/$TARGET_TRIPLE/release/libanki.so"
    cp "$ARTIFACT" "$PROJECT_DIR/libanki-armv7.so"
    echo "armv7 library: $PROJECT_DIR/libanki-armv7.so"
    ls -l "$PROJECT_DIR/libanki-armv7.so"
    ;;
  y09)
    # Second device (Y09, Rockchip RV1106): uClibc-ng 1.0.43, hard-float.
    # rustup has no prebuilt std for armv7-unknown-linux-uclibceabihf (tier 3),
    # so this mode needs the nightly toolchain + rust-src and -Z build-std.
    UCLIBC_TRIPLE=armv7-unknown-linux-uclibceabihf
    UCLIBC_TOOLCHAIN_DIR=${UCLIBC_TOOLCHAIN_DIR:-$PROJECT_DIR/../jsapi/toolchains/armv7-eabihf--uclibc--stable-2021.05-1}
    UCLIBC_PREFIX=arm-buildroot-linux-uclibcgnueabihf-
    CC_BIN="$UCLIBC_TOOLCHAIN_DIR/bin/${UCLIBC_PREFIX}gcc"
    AR_BIN="$UCLIBC_TOOLCHAIN_DIR/bin/${UCLIBC_PREFIX}ar"
    if [ ! -x "$CC_BIN" ]; then
      echo "uClibc cross compiler not found: $CC_BIN" >&2
      echo "set UCLIBC_TOOLCHAIN_DIR to the Bootlin armv7-eabihf--uclibc toolchain" >&2
      exit 1
    fi
    if ! "$CARGO" +nightly --version >/dev/null 2>&1; then
      echo "y09 mode needs cargo +nightly with the rust-src component (for -Z build-std)" >&2
      exit 1
    fi
    export CC_armv7_unknown_linux_uclibceabihf="$CC_BIN"
    export CC_armv7_unknown_linux_uclibceabihf_cc="$CC_BIN"
    export AR_armv7_unknown_linux_uclibceabihf="$AR_BIN"
    export CARGO_TARGET_ARMV7_UNKNOWN_LINUX_UCLIBCEABIHF_LINKER="$CC_BIN"
    export CARGO_TARGET_ARMV7_UNKNOWN_LINUX_UCLIBCEABIHF_AR="$AR_BIN"
    # The uClibc target has no unwinder support in std here; build std/panic_abort
    # with panic=abort so the .so only needs libc.so.0 + libgcc_s.so.1 + libatomic.
    export CARGO_PROFILE_RELEASE_PANIC=abort
    # Cargo >= 1.99 nests build-script output as build/<pkg>/<hash>/out, which
    # breaks anki's relative `OUT_DIR/../../anki_descriptors.bin` convention
    # (anki_proto writes under build/anki_proto/, anki reads under build/anki/).
    # Pin both build scripts to one shared file via DESCRIPTORS_BIN.
    export DESCRIPTORS_BIN="$PROJECT_DIR/target/anki_descriptors-y09.bin"
    if [ ! -f "$DESCRIPTORS_BIN" ]; then
      # Generate the descriptor set first so anki's build script cannot race it.
      "$CARGO" +nightly build --release --target "$UCLIBC_TRIPLE" \
        -Z build-std=std,panic_abort -p anki_proto \
        --manifest-path "$PROJECT_DIR/Cargo.toml"
    fi
    "$CARGO" +nightly build --release --target "$UCLIBC_TRIPLE" \
      -Z build-std=std,panic_abort \
      --manifest-path "$PROJECT_DIR/Cargo.toml"
    ARTIFACT="$PROJECT_DIR/target/$UCLIBC_TRIPLE/release/libanki.so"
    cp "$ARTIFACT" "$PROJECT_DIR/libanki-y09.so"
    echo "y09 (uClibc) library: $PROJECT_DIR/libanki-y09.so"
    ls -l "$PROJECT_DIR/libanki-y09.so"
    ;;
  *)
    echo "unknown mode: $MODE (use check|host|armv7|y09)" >&2
    exit 2
    ;;
esac
