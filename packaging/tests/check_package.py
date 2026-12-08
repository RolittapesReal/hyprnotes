#!/usr/bin/env python3
"""Verify a built hyprnotes .pkg.tar.zst: files, modes, leaks, desktop entry, icon sizes, ELF linkage.
Usage: check_package.py [package]   (default: newest packaging/out/run.*/pkg or legacy out/pkg package)"""
import configparser, glob, gzip, io, json, os, posixpath, re, struct, subprocess, sys, tarfile, tempfile
from urllib.parse import unquote

root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
if len(sys.argv) > 1:
    pkg = sys.argv[1]
else:
    candidates = glob.glob(f"{root}/packaging/out/run.*/pkg/*.pkg.tar.zst")
    candidates += glob.glob(f"{root}/packaging/out/pkg/*.pkg.tar.zst")  # legacy output layout
    if not candidates:
        raise SystemExit("no package found under packaging/out/run.*/pkg or packaging/out/pkg")
    pkg = max(candidates, key=os.path.getmtime)
fails = []
def check(ok, msg):
    print(("ok   " if ok else "FAIL ") + msg)
    if not ok: fails.append(msg)

tf = tarfile.open(fileobj=io.BytesIO(subprocess.run(["zstd", "-dc", pkg], check=True, capture_output=True).stdout))
mem = {m.name: m for m in tf.getmembers()}
data = lambda n: tf.extractfile(mem[n]).read()
files = {n for n, m in mem.items() if m.isfile() and not n.startswith(".")}
project_version_match = re.search(r"^project\(hyprnotes VERSION ([0-9]+\.[0-9]+\.[0-9]+)",
                                  open(os.path.join(root, "CMakeLists.txt"), encoding="utf-8").read(), re.M)
pkgbuild = open(os.path.join(root, "packaging/arch/PKGBUILD"), encoding="utf-8").read()
pkgver_match = re.search(r"^pkgver=([0-9]+\.[0-9]+\.[0-9]+)$", pkgbuild, re.M)
pkgrel_match = re.search(r"^pkgrel=([0-9]+)$", pkgbuild, re.M)
if not project_version_match or not pkgver_match or not pkgrel_match:
    raise SystemExit("could not read project version/pkgver/pkgrel from source")
if pkgver_match.group(1) != project_version_match.group(1):
    raise SystemExit("PKGBUILD pkgver does not match the CMake project version")
expected_pkgver = f"{project_version_match.group(1)}-{pkgrel_match.group(1)}"

want = ["usr/bin/hyprnotes", "usr/share/applications/hyprnotes.desktop", "usr/share/icons/hicolor/scalable/apps/hyprnotes.svg",
        "usr/bin/hyprnotes-mcp", "usr/lib/hyprnotes/mcp/server.mjs", "usr/lib/hyprnotes/mcp/wire-client.mjs",
        "usr/lib/hyprnotes/mcp/package.json", "usr/lib/hyprnotes/mcp/package-lock.json",
        "usr/lib/hyprnotes/mcp/node_modules/@modelcontextprotocol/server/package.json",
        "usr/lib/hyprnotes/mcp/node_modules/@modelcontextprotocol/core/package.json",
        "usr/lib/hyprnotes/mcp/node_modules/zod/package.json",
        "usr/share/hyprnotes/themes/modernist-example.json", "usr/share/hyprnotes/autostart/hyprnotes.desktop",
        "usr/share/hyprnotes/hyprland/hyprnotes.conf", "usr/share/hyprnotes/hyprland/hyprnotes.lua",
        "usr/share/hyprnotes/examples/mods/uppercase-selection/uppercase_selection.c",
        "usr/include/hyprnotes/mod_api.h", "usr/share/hyprnotes/examples/plugins/word-count/plugin.json",
        "usr/share/doc/hyprnotes/plugins.md", "usr/share/doc/hyprnotes/plugin-api.md", "usr/share/doc/hyprnotes/README.md", "usr/share/doc/hyprnotes/install.md",
        "usr/share/doc/hyprnotes/assistants.md", "usr/share/doc/hyprnotes/beta.md",
        "usr/share/doc/hyprnotes/testing.md", "usr/share/doc/hyprnotes/smart-formatting.md",
        "usr/share/doc/hyprnotes/roadmap-to-1.0.md",
        "usr/share/doc/hyprnotes/settings.md", "usr/share/licenses/hyprnotes/LICENSE",
        "usr/share/licenses/hyprnotes/DM-Sans-OFL.txt", "usr/share/licenses/hyprnotes/DM-Sans-SOURCE.txt",
        "usr/share/doc/hyprnotes/images/app-organizer-light.png",
        "usr/share/doc/hyprnotes/images/settings-apply-discard-light.png"]
for w in want: check(w in files, f"contains {w}")

manifest = json.loads(data("usr/lib/hyprnotes/mcp/package.json"))
lock = json.loads(data("usr/lib/hyprnotes/mcp/package-lock.json"))
check(manifest.get("dependencies") == {"@modelcontextprotocol/server": "2.4.0", "zod": "4.6.7"},
      "companion manifest pins official SDK 2.4.0 and zod 4.6.7")
check(lock.get("packages", {}).get("node_modules/@modelcontextprotocol/server", {}).get("version") == "2.4.0"
      and lock.get("packages", {}).get("node_modules/zod", {}).get("version") == "4.6.7",
      "companion lockfile contains exact SDK and zod versions")
server_version = re.search(rb"new McpServer\(\{ name: 'hyprnotes', version: '([^']+)' \}\)",
                           data("usr/lib/hyprnotes/mcp/server.mjs"))
check(manifest.get("version") == project_version_match.group(1)
      and lock.get("version") == project_version_match.group(1)
      and lock.get("packages", {}).get("", {}).get("version") == project_version_match.group(1)
      and server_version is not None and server_version.group(1).decode() == project_version_match.group(1),
      "packaged MCP manifest, lockfile and server version match CMake")
check(re.search(r"^pkgver = " + re.escape(expected_pkgver) + r"$", data(".PKGINFO").decode(), re.M) is not None,
      f"PKGINFO pkgver matches CMake and PKGBUILD ({expected_pkgver})")
wrapper = data("usr/bin/hyprnotes-mcp").decode()
check(wrapper.count("mcp_root='/usr/lib/hyprnotes/mcp'") == 1
      and 'exec "$node_bin" "$mcp_root/server.mjs"' in wrapper,
      "installed companion wrapper uses the absolute /usr/lib payload prefix")

# modes: executable 0755, everything else non-executable and not group/world writable
check(mem["usr/bin/hyprnotes"].mode & 0o777 == 0o755, "usr/bin/hyprnotes mode 0755")
check(mem["usr/bin/hyprnotes-mcp"].mode & 0o777 == 0o755, "usr/bin/hyprnotes-mcp mode 0755")
executables = {"usr/bin/hyprnotes", "usr/bin/hyprnotes-mcp"}
bad = [n for n in files if n not in executables and mem[n].mode & 0o133]
check(not bad, f"non-binary files are 0644-style (bad: {bad})")
check(all(m.uname == "root" and m.gname == "root" for m in mem.values()), "all entries owned by root")
check(all(n == "usr" or n.startswith(("usr/", ".")) for n in mem), "everything under usr/")
allowed_exec = executables
check(not [n for n in files if n.startswith("usr/") and n not in allowed_exec and data(n)[:4] == b"\x7fELF"], "no stray ELF files")

# leaks
# docs may show example paths such as /home/me; everything else must be free of /home and build paths
leak = re.compile(rb"/home/|/run/media|packaging/out|/tmp/|/root/")
host = re.compile(re.escape(os.path.expanduser("~").encode()) + rb"|/run/media")
text_leaks = [n for n in files if n != "usr/bin/hyprnotes" and not n.endswith(".png")
              and (host if n.startswith("usr/share/doc/") else leak).search(data(n))]
check(not text_leaks, f"no /home or build paths in data files (hits: {text_leaks})")
for executable in sorted(executables):
    ex = data(executable)
    bin_leaks = sorted({m.group(0) for m in re.finditer(rb"(/home/[\x21-\x7e]*|/run/media[\x21-\x7e]*|packaging/out[\x21-\x7e]*)", ex)})
    check(not bin_leaks, f"no /home or build path strings in {executable} (hits: {bin_leaks[:5]})")
pkginfo = data(".PKGINFO").decode()
check("/home" not in pkginfo and "/run/media" not in pkginfo, ".PKGINFO has no host paths")
metadata_paths = []
private_workspace = os.path.realpath(root).encode()
private_home = os.path.expanduser("~").encode()
for metadata_name in (".PKGINFO", ".BUILDINFO", ".MTREE"):
    check(metadata_name in mem, f"package includes {metadata_name}")
    if metadata_name not in mem:
        continue
    metadata = data(metadata_name)
    if metadata_name == ".MTREE" and metadata.startswith(b"\x1f\x8b"):
        metadata = gzip.decompress(metadata)
    if private_workspace in metadata or private_home in metadata or b"/home/" in metadata:
        metadata_paths.append(metadata_name)
check(not metadata_paths,
      f"package metadata has no private workspace or home paths (hits: {metadata_paths})")

# desktop entry
for path, must in (("usr/share/applications/hyprnotes.desktop",
                    {"Exec": "hyprnotes --show-organizer", "Icon": "hyprnotes", "Terminal": "false", "StartupWMClass": "hyprnotes"}),):
    cp = configparser.RawConfigParser(strict=True); cp.optionxform = str
    cp.read_string(data(path).decode())
    de = cp["Desktop Entry"]
    for k, v in must.items(): check(de.get(k) == v, f"desktop {k}={v}")
    check("NewNote" in de.get("Actions", "").split(";"), "desktop Actions has NewNote")
    check(cp["Desktop Action NewNote"].get("Exec") == "hyprnotes --new-note", "NewNote Exec=hyprnotes --new-note")
au = data("usr/share/hyprnotes/autostart/hyprnotes.desktop").decode()
check("X-Hyprnotes-Managed=true" in au and "Exec=hyprnotes --background" in au, "autostart template marker and Exec")

# icons
for s in (16, 32, 48, 128, 256):
    n = f"usr/share/icons/hicolor/{s}x{s}/apps/hyprnotes.png"
    ok = n in files and data(n)[:8] == b"\x89PNG\r\n\x1a\n" and struct.unpack(">II", data(n)[16:24]) == (s, s)
    check(ok, f"icon {s}x{s} is a {s}x{s} PNG")
check(b"<svg" in data("usr/share/icons/hicolor/scalable/apps/hyprnotes.svg"), "scalable svg icon")

# package metadata and linkage
check(re.search(r"^pkgname = hyprnotes$", pkginfo, re.M) and re.search(r"^arch = x86_64$", pkginfo, re.M), "PKGINFO name/arch")
check(re.search(r"^license = MIT$", pkginfo, re.M), "PKGINFO license MIT")
check(re.search(r"^license = OFL-1\.1$", pkginfo, re.M), "PKGINFO license OFL-1.1 for bundled DM Sans")
source_ofl = open(os.path.join(root, "src/theme/fonts/OFL.txt"), "rb").read()
check(data("usr/share/licenses/hyprnotes/DM-Sans-OFL.txt") == source_ofl,
      "installed DM Sans OFL is byte-identical to the bundled font license")
deps = set(re.findall(r"^depend = (\S+)", pkginfo, re.M))
check({"qt6-base", "qt6-svg", "qt6-wayland", "md4c", "sqlite>=3.35", "nodejs>=20"} <= deps, f"PKGINFO depends {sorted(deps)}")   # search needs SQLite 3.35+
with tempfile.NamedTemporaryFile(prefix="hyprnotes-package-check-") as extracted:
    extracted.write(data("usr/bin/hyprnotes")); extracted.flush()
    needed = re.findall(r"Shared library: \[(\S+)\]", subprocess.run(["readelf", "-d", extracted.name], capture_output=True, text=True).stdout)
check("libQt6Widgets.so.6" in needed and "libmd4c.so.0" in needed, f"NEEDED {needed}")
check(not any("benchmark" in n or "experiments" in n for n in mem), "no benchmark/experiment files")

def mask_fenced_code(markdown):
    lines = []
    fence = None
    for line in markdown.splitlines():
        match = re.match(r"^\s*(`{3,}|~{3,})", line)
        if fence is None and match:
            fence = (match.group(1)[0], len(match.group(1)))
            continue
        if fence is not None:
            if re.match(r"^\s*" + re.escape(fence[0]) + r"{" + str(fence[1]) + r",}\s*$", line):
                fence = None
            continue
        lines.append(line)
    return "\n".join(lines)

markdown_link = re.compile(r"!?\[[^\]]*\]\(([^)\n]+)\)")
local_link_failures = []
for name in sorted(n for n in files if n.startswith("usr/share/doc/hyprnotes/") and n.endswith(".md")):
    markdown = mask_fenced_code(data(name).decode("utf-8", errors="replace"))
    for raw_target in markdown_link.findall(markdown):
        target = raw_target.strip()
        if target.startswith("<") and ">" in target:
            target = target[1:target.index(">")]
        else:
            target = target.split(None, 1)[0]
        if not target or target.startswith("//") or re.match(r"^[A-Za-z][A-Za-z0-9+.-]*:", target):
            continue
        target = unquote(target.split("#", 1)[0].split("?", 1)[0])
        if not target:
            continue
        resolved = posixpath.normpath(posixpath.join(posixpath.dirname(name), target))
        exists = resolved in mem or resolved + "/" in mem or any(n.startswith(resolved.rstrip("/") + "/") for n in mem)
        if not exists:
            local_link_failures.append(f"{name} -> {target} (resolved {resolved})")
check(not local_link_failures,
      f"installed primary-guide local links resolve (missing: {local_link_failures[:30]})")

forbidden_components = {
    ".superpowers", "__pycache__", ".cache", "build-08", "build-static-out",
    "build-sanitize-out", "build-cov", "build-stress", "build-fuzz",
}
profile_prefixes = ("run-profile-", "native-retest-", "final-home-", "ctest-run-", "mcp-run-")
internal_paths = []
for name in mem:
    parts = name.split("/")
    if any(part in forbidden_components or part.startswith(profile_prefixes) for part in parts):
        internal_paths.append(name)
    if any(parts[i:i + 2] == ["packaging", "out"] for i in range(max(0, len(parts) - 1))):
        internal_paths.append(name)
    if len(parts) > 1 and parts[0] == "usr" and parts[1].startswith("build-"):
        internal_paths.append(name)
check(not internal_paths, f"no internal report, profile, cache, or build paths (hits: {sorted(set(internal_paths))[:20]})")

print(f"{len(fails)} failure(s)")
sys.exit(1 if fails else 0)
