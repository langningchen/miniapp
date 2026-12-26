#!/usr/bin/env bash
# Download a host protoc binary for prost-build. Anki's proto build script
# shells out to protoc; the device does not run protoc, only the build host.
set -euo pipefail

PROJECT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
VERSION=${PROTOC_VERSION:-25.3}
DEST="${PROTOC_DIR:-$PROJECT_DIR/.tools/protoc}"

if [ -x "$DEST/bin/protoc" ]; then
  echo "protoc already present: $DEST/bin/protoc"
  exit 0
fi

case "$(uname -s)-$(uname -m)" in
  Linux-x86_64)
    URL="https://github.com/protocolbuffers/protobuf/releases/download/v${VERSION}/protoc-${VERSION}-linux-x86_64.zip"
    ;;
  *)
    echo "Unsupported host for automatic protoc download: $(uname -s)-$(uname -m)" >&2
    echo "Install protoc 3.x/25.x and export PROTOC=/path/to/protoc" >&2
    exit 1
    ;;
esac

mkdir -p "$DEST"
TMP_ZIP=$(mktemp)
trap 'rm -f "$TMP_ZIP"' EXIT
echo "Downloading protoc ${VERSION} from $URL"
curl -fL --retry 3 --max-time 180 -o "$TMP_ZIP" "$URL"
unzip -oq "$TMP_ZIP" -d "$DEST"
chmod +x "$DEST/bin/protoc"
"$DEST/bin/protoc" --version
