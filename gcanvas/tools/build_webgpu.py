"""Generate and build the Emscripten Ninja graph from the gCanvas core source list."""

import argparse
import json
import os
from pathlib import Path
import shlex
import subprocess
import sys


def ninja_path(path):
    return Path(path).as_posix().replace("$", "$$").replace(" ", "$ ").replace(":", "$:")


def command_arg(path):
    value = Path(path).as_posix()
    quoted = subprocess.list2cmdline([value]) if os.name == "nt" else shlex.quote(value)
    return quoted.replace("$", "$$")


def main():
    canvas = Path(__file__).resolve().parents[1]
    root = canvas.parent
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emsdk", type=Path, default=os.environ.get("EMSDK"),
                        help="activated Emscripten SDK root, defaults to EMSDK")
    parser.add_argument("--stb-include", type=Path, default=os.environ.get("GCANVAS_STB_INCLUDE_DIR"),
                        help="directory with stb_image.h and stb_image_write.h")
    parser.add_argument("--build-dir", type=Path, default=root / "build" / "webgpu")
    parser.add_argument("--test", action="store_true", help="also build the browser pixel tests")
    parser.add_argument("--split", action="store_true",
                        help="emit separate HTML, JavaScript, and Wasm files for HTTP hosting")
    options = parser.parse_args()

    if options.emsdk is None:
        parser.error("activate the Emscripten SDK or pass --emsdk")
    sdk = options.emsdk.resolve() / "upstream" / "emscripten"
    if not (sdk / "em++.py").is_file() or not (sdk / "emar.py").is_file():
        parser.error(f"Emscripten compiler and archiver not found in {sdk}")

    def has_stb_headers(directory):
        return all((directory / header).is_file()
                   for header in ("stb_image.h", "stb_image_write.h"))

    stb = options.stb_include
    if stb is None:
        installed_dir = Path(os.environ.get("GCANVAS_VCPKG_INSTALLED_DIR",
                                            root / "build" / "vcpkg_installed"))
        stb = next((path for path in sorted(installed_dir.glob("*/include"))
                    if has_stb_headers(path)), None)
    if stb is None or not has_stb_headers(stb):
        parser.error("pass --stb-include with the directory containing the two stb headers")

    output = options.build_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    core = json.loads((canvas / "module.json").read_text(encoding="utf-8"))["targets"]["gcanvas_core"]
    sources = [canvas / file for file in core["sources"]["files"]]
    sources.extend(sorted((canvas / "src" / "backends" / "webgpu").glob("*.cpp")))
    pages = [canvas / "examples" / "webgpu_demo.cpp"]
    if options.test:
        pages.append(canvas / "tests" / "webgpu_layer_test.cpp")
    shell = canvas / "examples" / "webgpu_shell.html"
    link_mode = "" if options.split else " -sSINGLE_FILE=1"
    rules = [
        f"cxx = {command_arg(sys.executable)} {command_arg(sdk / 'em++.py')}",
        f"ar = {command_arg(sys.executable)} {command_arg(sdk / 'emar.py')}",
        "ports = --use-port=emdawnwebgpu -sUSE_FREETYPE=1",
        f"includes = -I{command_arg(canvas / 'include')} -I{command_arg(canvas / 'src')}"
        f" -isystem {command_arg(stb.resolve())}",
        "rule compile",
        "  command = $cxx $ports $includes -std=c++17 -O2 -fwasm-exceptions -MMD "
        "-MF $out.d -c $in -o $out",
        "  depfile = $out.d",
        "  deps = gcc",
        "  description = CXX $in",
        "rule archive",
        "  command = $ar rcs $out $in",
        "  description = AR $out",
        "rule link",
        f"  command = $cxx $ports -O2 -fwasm-exceptions -sALLOW_MEMORY_GROWTH=1 "
        f"-sENVIRONMENT=web{link_mode} --shell-file {command_arg(shell)} $in -o $page",
        "  description = LINK $page",
    ]
    objects = []
    for source in [*sources, *pages]:
        object_path = Path("obj") / source.relative_to(canvas).with_suffix(".o")
        (output / object_path.parent).mkdir(parents=True, exist_ok=True)
        objects.append(ninja_path(object_path))
        rules.append(f"build {objects[-1]}: compile {ninja_path(source)}")
    archive_edge = f"build libgcanvas_webgpu.a: archive {' '.join(objects[:len(sources)])}"
    rules.append(archive_edge)
    for page, object_path in zip(pages, objects[len(sources):]):
        name = page.stem
        outputs = f"{name}.html {name}.js {name}.wasm" if options.split else f"{name}.html"
        rules.extend([
            f"build {outputs}: link {object_path} libgcanvas_webgpu.a | {ninja_path(shell)}",
            f"  page = {name}.html",
        ])
    rules.append(f"default {' '.join(page.stem + '.html' for page in pages)}")
    graph = output / "build.ninja"
    content = "\n".join(rules) + "\n"
    previous = graph.read_text(encoding="utf-8") if graph.exists() else ""
    if previous != content:
        old_archive = next((line for line in previous.splitlines()
                            if line.startswith("build libgcanvas_webgpu.a: archive ")), "")
        if old_archive and old_archive != archive_edge:
            # ar replaces listed members but retains members omitted from the new graph.
            (output / "libgcanvas_webgpu.a").unlink(missing_ok=True)
        graph.write_text(content, encoding="utf-8")

    env = os.environ.copy()
    config = options.emsdk.resolve() / ".emscripten"
    if config.is_file():
        env["EM_CONFIG"] = str(config)
    return subprocess.run(["ninja", "-C", str(output)], env=env, check=False).returncode


if __name__ == "__main__":
    sys.exit(main())
