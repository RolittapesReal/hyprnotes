#!/usr/bin/env python3
"""Check candidate MCP docs against the companion source and package manifest."""
from pathlib import Path
import re

root = Path(__file__).resolve().parents[2]
expected = {
    "get_status", "search_notes", "read_note", "create_note",
    "append_note", "update_note", "get_operation_status",
}
server = (root / "tools/mcp/server.mjs").read_text()
docs = (root / "docs/assistants.md").read_text()
install_manifest = (root / "cmake/HyprnotesInstall.cmake").read_text()
package_check = (root / "packaging/tests/check_package.py").read_text()

registered = set(re.findall(r"registerTool\('([^']+)'", server))
documented = set(re.findall(r"^\| `([^`]+)` \|", docs, re.M))
assert registered == expected, f"server tools differ: {registered ^ expected}"
assert documented == expected, f"documented tools differ: {documented ^ expected}"
assert "${PROJECT_SOURCE_DIR}/docs/assistants.md" in install_manifest
assert '"usr/share/doc/hyprnotes/assistants.md"' in package_check
assert "${PROJECT_SOURCE_DIR}/docs/smart-formatting.md" in install_manifest
assert '"usr/share/doc/hyprnotes/smart-formatting.md"' in package_check
print("source tool list and packaged assistant docs match")
