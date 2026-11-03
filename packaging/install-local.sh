#!/bin/sh
# Builds the package from this working tree and installs it (asks for sudo). Restarts a running hyprnotes.
set -eu
cd "$(dirname "$0")/.."
packaging/build-package.sh
pkg=$(find packaging/out -type f -path '*/pkg/hyprnotes-*.pkg.tar.zst' -printf '%T@ %p\n' \
  | sort -nr | head -n 1 | cut -d' ' -f2-)
[ -n "$pkg" ] || { echo "install-local: no package was produced" >&2; exit 1; }
pkill -x hyprnotes || true
sudo pacman -U "$pkg"
