"""Host build invoked before the application scans generated sources."""
import os
import subprocess
import sys

def build_tools(source, build, annotations, cmake):
    build.mkdir(parents=True, exist_ok=True)
    cache = build / "CMakeCache.txt"
    if not cache.exists() or "COVA_ANNOTATION_ROOT:" in cache.read_text(encoding="utf-8"):
        subprocess.run([cmake, "-S", source, "-B", build, "-UCOVA_ANNOTATION_ROOT",
                        "-DCOVA_TOOL_ONLY=ON", "-DCMAKE_BUILD_TYPE=Release"], check=True)
    subprocess.run([cmake, "--build", build, "--config", "Release",
                    "--target", "covac", "--parallel", "8"], check=True)
    name = "covac.exe" if os.name == "nt" else "covac"
    compiler = build / "Release" / name
    if not compiler.exists():
        compiler = build / name
    plugins = build / "plugins"
    plugins.mkdir(exist_ok=True)
    subprocess.run([sys.executable, "-m", "SCons", "-j4", "-f", source / "scons/Processors.scons",
                    "annotations=" + str(annotations), "sdk=" + str(source / "tools/covac/processor")],
                   cwd=plugins, check=True)
    return compiler, plugins / ("processors.dll" if os.name == "nt" else "processors.so")
