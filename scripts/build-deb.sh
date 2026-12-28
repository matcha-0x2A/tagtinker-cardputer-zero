#!/usr/bin/env bash
set -euo pipefail

VERSION="${1:-0.3.3}"
ARCH="${ARCH:-arm64}"
PKG_NAME="tagtinker"
STAGE_DIR="$(mktemp -d)"
OUT_DEB="${PKG_NAME}_${VERSION}_${ARCH}.deb"

trap 'rm -rf "$STAGE_DIR"' EXIT

make clean
make CC="${CC:-gcc}" VERSION="$VERSION"
make DESTDIR="$STAGE_DIR" PREFIX=/usr install-applaunch

mkdir -p "$STAGE_DIR/DEBIAN"
INSTALLED_KB="$(du -sk "$STAGE_DIR/usr" | awk '{print $1}')"

cat > "$STAGE_DIR/DEBIAN/control" <<EOF
Package: ${PKG_NAME}
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: ${ARCH}
Maintainer: matcha-0x2A <matcha-0x2A@users.noreply.github.com>
Homepage: https://github.com/matcha-0x2A/tagtinker-cardputer-zero
Depends: libc6
Recommends: zbar-tools
Installed-Size: ${INSTALLED_KB}
Description: Native Pricer ESL IR toolkit for M5Stack Cardputer Zero
 100% native C11 port of TagTinker / TagTinker-Enhanced for Cardputer Zero
 (Raspberry Pi CM0 / BCM2837). Drives GPIO12 (PWM0) via DMA at 1.25 MHz
 carrier for jitter-free PP4 ESL frames, with a 320x170 LCD + keyboard UI
 and CLI.
EOF

dpkg-deb --root-owner-group --build "$STAGE_DIR" "$OUT_DEB"
echo "Built $OUT_DEB"
