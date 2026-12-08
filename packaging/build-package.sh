#!/bin/sh
# Builds the Arch package unprivileged from the working tree. Output: packaging/out/run.*/pkg/*.pkg.tar.zst
# Never installs anything. Every invocation gets fresh private work directories; existing packaging/out data is preserved.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$root/packaging/out
mkdir -p "$out"
run=$(mktemp -d "$out/run.XXXXXX")
work=$(mktemp -d /tmp/hyprnotes-work.XXXXXX)
build=$(mktemp -d /tmp/hyprnotes-build.XXXXXX)
src=$run/src
pkg=$run/pkg
chmod 700 "$work" "$build"
mkdir -p "$src" "$pkg"
printf '%s\n' "$work" > "$run/workdir.path"
printf '%s\n' "$build" > "$run/builddir.path"
ver=$(sed -n 's/^project(hyprnotes VERSION \([0-9.]*\).*/\1/p' "$root/CMakeLists.txt")
[ -n "$ver" ] || { echo "cannot read version from CMakeLists.txt" >&2; exit 1; }
if [ ! -f "$root/tools/mcp/node_modules/@modelcontextprotocol/server/package.json" ] \
    || [ ! -f "$root/tools/mcp/node_modules/@modelcontextprotocol/core/package.json" ] \
    || [ ! -f "$root/tools/mcp/node_modules/zod/package.json" ]; then
    echo "locked MCP production dependencies must be staged offline in tools/mcp/node_modules before packaging" >&2
    exit 1
fi
tarball=$work/hyprnotes-$ver.tar.gz
tar -C "$root" --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 \
    --transform "s,^\.,hyprnotes-$ver," \
    --exclude='./.superpowers' --exclude='./build' --exclude='./build-*' --exclude='./packaging/out' \
    --exclude='./docs/superpowers' --exclude='./docs/benchmarks' --exclude='*/__pycache__' --exclude='*/.cache' \
    -czf "$tarball" ./CMakeLists.txt ./README.md ./CHANGELOG.md ./SECURITY.md ./LICENSE ./cmake ./src ./tools ./tests/unit ./tests/tools ./tests/fuzz ./examples ./docs ./packaging
python3 "$root/packaging/tests/check_source.py" "$tarball"
sum=$(sha256sum "$tarball" | cut -d' ' -f1)
sed -e "s/^pkgver=.*/pkgver=$ver/" -e "s/^sha256sums=.*/sha256sums=('$sum')/" "$root/packaging/arch/PKGBUILD" > "$work/PKGBUILD"
mkdir -p "$run/input"
cp "$tarball" "$run/input/"
cp "$work/PKGBUILD" "$run/input/"
cd "$work"
BUILDDIR=$build SRCDEST=$work PKGDEST=$pkg SRCPKGDEST=$pkg \
  makepkg -f --nocheck --noprogressbar "$@"
ls -1 "$pkg"/*.pkg.tar.zst
