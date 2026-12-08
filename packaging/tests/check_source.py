#!/usr/bin/env python3
"""Check release metadata and, optionally, the exact source archive."""
from pathlib import Path, PurePosixPath
import json
import re
import sys
import tarfile

root = Path(__file__).resolve().parents[2]
cmake = (root / "CMakeLists.txt").read_text()
pkgbuild = (root / "packaging/arch/PKGBUILD").read_text()
manifest = json.loads((root / "tools/mcp/package.json").read_text())
lock = json.loads((root / "tools/mcp/package-lock.json").read_text())
server = (root / "tools/mcp/server.mjs").read_text()
docs = (root / "docs/assistants.md").read_text()
install_manifest = (root / "cmake/HyprnotesInstall.cmake").read_text()
package_builder = (root / "packaging/build-package.sh").read_text()
package_check = (root / "packaging/tests/check_package.py").read_text()

expected_tools = {
    "get_status", "search_notes", "read_note", "create_note",
    "append_note", "update_note", "get_operation_status",
}
registered = set(re.findall(r"registerTool\('([^']+)'", server))
documented = set(re.findall(r"^\| `([^`]+)` \|", docs, re.M))
assert registered == expected_tools, f"server tools differ: {registered ^ expected_tools}"
assert documented == expected_tools, f"documented tools differ: {documented ^ expected_tools}"

version_match = re.search(r"^project\(hyprnotes VERSION ([0-9]+\.[0-9]+\.[0-9]+)", cmake, re.M)
pkgver_match = re.search(r"^pkgver=([0-9]+\.[0-9]+\.[0-9]+)$", pkgbuild, re.M)
pkgrel_match = re.search(r"^pkgrel=([0-9]+)$", pkgbuild, re.M)
server_match = re.search(r"new McpServer\(\{ name: 'hyprnotes', version: '([^']+)' \}\)", server)
assert version_match and pkgver_match and pkgrel_match and server_match, "release version metadata is missing or malformed"
version = version_match.group(1)
versions = {
    "CMake project": version,
    "PKGBUILD pkgver": pkgver_match.group(1),
    "MCP package.json": manifest.get("version"),
    "MCP package-lock root": lock.get("version"),
    "MCP package-lock package root": lock.get("packages", {}).get("", {}).get("version"),
    "MCP serverInfo": server_match.group(1),
}
assert set(versions.values()) == {version}, f"release versions disagree: {versions}"

assert manifest.get("dependencies") == {"@modelcontextprotocol/server": "2.4.0", "zod": "4.6.7"}
assert lock.get("packages", {}).get("", {}).get("dependencies") == manifest["dependencies"]
assert "docs/assistants.md" in install_manifest
assert '"usr/share/doc/hyprnotes/assistants.md"' in package_check
assert "docs/smart-formatting.md" in install_manifest
assert '"usr/share/doc/hyprnotes/smart-formatting.md"' in package_check
for guide in ("docs/settings.md", "docs/roadmap-to-1.0.md"):
    assert guide in install_manifest, f"install manifest omits {guide}"
assert '"usr/share/doc/hyprnotes/settings.md"' in package_check
assert "src/theme/fonts/OFL.txt" in install_manifest
assert '"usr/share/licenses/hyprnotes/DM-Sans-OFL.txt"' in package_check
assert "src/theme/fonts/SOURCE.txt" in install_manifest
assert '"usr/share/licenses/hyprnotes/DM-Sans-SOURCE.txt"' in package_check
for mapping in (
    '"](docs/" "]("',
    '"](LICENSE)" "](../../licenses/hyprnotes/LICENSE)"',
    '"](src/theme/fonts/OFL.txt)" "](../../licenses/hyprnotes/DM-Sans-OFL.txt)"',
    '"](src/theme/fonts/SOURCE.txt)" "](../../licenses/hyprnotes/DM-Sans-SOURCE.txt)"',
    '"](../examples/plugins)" "](../../hyprnotes/examples/plugins)"',
):
    assert mapping in install_manifest, f"install guide link mapping is missing: {mapping}"
for image in ("app-organizer-light.png", "settings-apply-discard-light.png"):
    assert f"docs/images/{image}" in install_manifest, f"install manifest omits {image}"
    assert f'"usr/share/doc/hyprnotes/images/{image}"' in package_check
assert "license=('MIT' 'OFL-1.1')" in pkgbuild
assert 'work=$(mktemp -d /tmp/hyprnotes-work.XXXXXX)' in package_builder
assert 'build=$(mktemp -d /tmp/hyprnotes-build.XXXXXX)' in package_builder
assert '"$run/workdir.path"' in package_builder and '"$run/builddir.path"' in package_builder
assert 'cp "$tarball" "$run/input/"' in package_builder
assert 'cp "$work/PKGBUILD" "$run/input/"' in package_builder

if len(sys.argv) > 2:
    raise SystemExit("usage: check_source.py [source-tar.gz]")
if len(sys.argv) == 2:
    archive_path = Path(sys.argv[1])
    expected_root = f"hyprnotes-{version}"
    with tarfile.open(archive_path, "r:gz") as archive:
        members = archive.getmembers()
        names = {str(PurePosixPath(member.name)) for member in members}
        required = {
            f"{expected_root}/docs/settings.md",
            f"{expected_root}/docs/roadmap-to-1.0.md",
            f"{expected_root}/docs/images/app-organizer-light.png",
            f"{expected_root}/docs/images/settings-apply-discard-light.png",
            f"{expected_root}/src/theme/fonts/OFL.txt",
            f"{expected_root}/src/theme/fonts/SOURCE.txt",
            f"{expected_root}/src/theme/fonts/DMSans-Variable.ttf",
            f"{expected_root}/src/theme/fonts/DMSans-Italic-Variable.ttf",
            f"{expected_root}/tools/mcp/node_modules/@modelcontextprotocol/server/package.json",
            f"{expected_root}/tools/mcp/node_modules/@modelcontextprotocol/core/package.json",
            f"{expected_root}/tools/mcp/node_modules/zod/package.json",
        }
        missing = required - names
        assert not missing, f"source archive is missing required release inputs: {sorted(missing)}"

        forbidden_names = []
        forbidden_prefixes = ("run-profile-", "native-retest-", "final-home-", "ctest-run-")
        for name in names:
            parts = PurePosixPath(name).parts
            if ".superpowers" in parts or "__pycache__" in parts or ".cache" in parts:
                forbidden_names.append(name)
            if len(parts) >= 2 and parts[0] == expected_root:
                if parts[1] == "build" or parts[1].startswith("build-"):
                    forbidden_names.append(name)
                if parts[1] == "packaging" and len(parts) > 2 and parts[2] == "out":
                    forbidden_names.append(name)
            if any(part.startswith(forbidden_prefixes) for part in parts):
                forbidden_names.append(name)
        assert not forbidden_names, f"source archive includes internal/build outputs: {sorted(set(forbidden_names))[:20]}"

        private_root = str(root.resolve()).encode()
        path_leaks = []
        for member in members:
            if not member.isfile():
                continue
            stream = archive.extractfile(member)
            if stream and private_root in stream.read():
                path_leaks.append(member.name)
        assert not path_leaks, f"source archive includes the private workspace path: {path_leaks[:20]}"

print(f"source metadata and tool list agree at {version}; Settings/OFL packaging is wired")
if len(sys.argv) == 2:
    print("source archive contains required offline inputs and no internal/build paths")
