"""Regenerate the checked-in parser without Node or npm."""
import base64
import hashlib
import io
import json
from pathlib import Path
import subprocess
import sys
import tarfile
import urllib.request

root = Path(__file__).resolve().parent
cpp = root.parent / "third_party/tree-sitter-cpp"
if not (cpp / "grammar.js").is_file():
    sys.exit("Run git submodule update --init third_party/tree-sitter-cpp first")
cli = sys.argv[1] if len(sys.argv) > 1 else "tree-sitter"
version = json.loads((root / "package.json").read_text())["devDependencies"]["tree-sitter-cli"]
if subprocess.check_output([cli, "--version"], text=True).split()[1] != version:
    sys.exit(f"Expected tree-sitter-cli {version}")

# Use the C grammar locked by the upstream submodule. Never run npm install scripts.
dep = json.loads((cpp / "package-lock.json").read_text())["packages"]["node_modules/tree-sitter-c"]
cache = root / "node_modules/tree-sitter-c"
cache.mkdir(parents=True, exist_ok=True)
archive = cache / ("tree-sitter-c-" + dep["version"] + ".tgz")
if archive.is_file():
    data = archive.read_bytes()
else:
    with urllib.request.urlopen(dep["resolved"], timeout=60) as response:
        data = response.read()
if "sha512-" + base64.b64encode(hashlib.sha512(data).digest()).decode() != dep["integrity"]:
    sys.exit("Invalid tree-sitter-c archive checksum")
archive.write_bytes(data)
with tarfile.open(fileobj=io.BytesIO(data)) as package:
    for name in ("grammar.js", "LICENSE", "package.json"):
        (cache / name).write_bytes(package.extractfile("package/" + name).read())

subprocess.run([cli, "generate", "--js-runtime", "native", "--abi", "14"], cwd=root, check=True)
scanner = (cpp / "src/scanner.c").read_text(encoding="utf-8")
(root / "src/scanner.c").write_bytes(scanner.replace(
    "tree_sitter_cpp_external_scanner", "tree_sitter_cova_external_scanner").encode())
