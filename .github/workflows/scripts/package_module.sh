#!/usr/bin/env bash
set -euo pipefail

VERSION="${1:?Usage: package_module.sh <version> <version_code> [github_output]}"
VERSION_CODE="${2:?Numeric versionCode is required}"
GITHUB_OUT="${3:-}"

ROOT_DIR="$(git rev-parse --show-toplevel)"
cd "$ROOT_DIR"

DIST_DIR="${ROOT_DIR}/dist"
BUILD_OUT="${ROOT_DIR}/build/out"
STAGE_DIR="$(mktemp -d "${TMPDIR:-/tmp}/zygotex-stage.XXXXXX")"
ASSET_NAME="ZygoteX-${VERSION}-release.zip"
ASSET_PATH="${DIST_DIR}/${ASSET_NAME}"
SHA256_PATH="${ASSET_PATH}.sha256"

cleanup() {
  rm -rf "$STAGE_DIR"
}
trap cleanup EXIT

mkdir -p "$DIST_DIR"

# The root Makefile creates:
# build/out/ZygoteX-<version>-<versionCode>-<commit>-release.zip
mapfile -t BUILT_ZIPS < <(
  find "$BUILD_OUT" -maxdepth 1 -type f \
    -name "ZygoteX-${VERSION}-${VERSION_CODE}-*-release.zip" \
    -print | sort
)

if [[ "${#BUILT_ZIPS[@]}" -ne 1 ]]; then
  echo "::error::Expected exactly one Makefile output ZIP, found ${#BUILT_ZIPS[@]}"
  echo "Searched in: $BUILD_OUT"
  find "$BUILD_OUT" -maxdepth 1 -type f -name '*.zip' -print 2>/dev/null || true
  exit 1
fi

unzip -q "${BUILT_ZIPS[0]}" -d "$STAGE_DIR"

REQUIRED_FILES=(
  "module.prop"
  "customize.sh"
  "post-fs-data.sh"
  "service.sh"
  "uninstall.sh"
)

for rel in "${REQUIRED_FILES[@]}"; do
  if [[ ! -s "${STAGE_DIR}/${rel}" ]]; then
    echo "::error::Required module file missing or empty: ${rel}"
    exit 1
  fi
done

if ! grep -q '^version=' "${STAGE_DIR}/module.prop"; then
  echo "::error::module.prop has no version field"
  exit 1
fi

if ! grep -q '^versionCode=' "${STAGE_DIR}/module.prop"; then
  echo "::error::module.prop has no versionCode field"
  exit 1
fi

# Verify every ABI configured by common.mk.
ARCHS=(arm64-v8a armeabi-v7a x86 x86_64)
for arch in "${ARCHS[@]}"; do
  for rel in \
    "lib/${arch}/libzygisk.so" \
    "lib/${arch}/libzygisk_ptrace.so" \
    "bin/${arch}/zygiskd"; do
    if [[ ! -s "${STAGE_DIR}/${rel}" ]]; then
      echo "::error::Missing compiled binary: ${rel}"
      exit 1
    fi
  done
done

# Remove accidental compiler/build files from the final module.
find "$STAGE_DIR" -type f \( \
  -name '*.o' -o \
  -name '*.d' -o \
  -name '*.a' -o \
  -name '*.map' -o \
  -name '.DS_Store' \
\) -delete

sed -i "s/^version=.*/version=${VERSION}/" "${STAGE_DIR}/module.prop"
sed -i "s/^versionCode=.*/versionCode=${VERSION_CODE}/" "${STAGE_DIR}/module.prop"

rm -f "$ASSET_PATH" "$SHA256_PATH"
(
  cd "$STAGE_DIR"
  zip -r9 -q "$ASSET_PATH" .
)

sha256sum "$ASSET_PATH" > "$SHA256_PATH"

# Verify the generated archive can be read and contains the module metadata.
unzip -tq "$ASSET_PATH"
unzip -p "$ASSET_PATH" module.prop | grep -Fx "version=${VERSION}"
unzip -p "$ASSET_PATH" module.prop | grep -Fx "versionCode=${VERSION_CODE}"

echo "Created: $ASSET_PATH"
echo "Checksum: $SHA256_PATH"

if [[ -n "$GITHUB_OUT" ]]; then
  {
    echo "asset_name=${ASSET_NAME}"
    echo "asset_path=dist/${ASSET_NAME}"
    echo "sha256_path=dist/${ASSET_NAME}.sha256"
  } >> "$GITHUB_OUT"
fi
