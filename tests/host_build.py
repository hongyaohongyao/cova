"""Build trusted fixture processors with the same CMake target as consumers."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
args = sys.argv[1:]
def option(name, default):
    while name in args:
        i = args.index(name)
        default = args[i+1]
        del args[i:i+2]
    return default

sdk = option("--sdk", root / "tools/covac/processor")
cxx = option("--host-cxx", "c++")
std = option("--host-std", "14")
if std not in ("11", "14", "17", "20"):
    sys.exit("invalid --host-std")
def run(*command):
    result = subprocess.run(command)
    if result.returncode:
        sys.exit(result.returncode)

if "--allow-annotations" in args:
    base = Path(args[2]).resolve()
    if (base / "src/cova").exists():
        base = base / "src"
    elif base.name == "cova":
        base = base.parent
    ann = base / "annotation"
    if "--annotation-root" in args:
        ann = Path(args[args.index("--annotation-root")+1])
    manifest = args[args.index("--annotation-list")+1] if "--annotation-list" in args else ""
    if any(ann.rglob("*.cpp")):
        host = Path(args[args.index("-o")+1]).resolve() / "compiler"
        run("cmake", "-S", root / "cmake/host", "-B", host, "-G", "Ninja",
            "-DCOMPILER="+Path(args[0]).resolve().as_posix(), "-DANNOTATIONS="+ann.as_posix(),
            "-DCOVA_PROCESSOR_MANIFEST="+manifest, "-DSDK="+str(sdk), "-DHOST_STD="+std, "-DCMAKE_CXX_COMPILER="+cxx,
            "-DCMAKE_CXX_COMPILER_WORKS=1")
        run("cmake", "--build", host, "--parallel", "2")
        args += ["--processors", host / ("processors.dll" if sys.platform=="win32" else "processors.so")]
run(*args)
