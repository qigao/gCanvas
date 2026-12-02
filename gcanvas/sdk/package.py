#!/usr/bin/env python3
"""Package the already built and tested gCanvas producer installation."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile

from contract import PROFILES, ROOT, freetype_identity, project_version, sdk_targets


def stage_sdk(args, components, version):
    graph = json.loads(subprocess.check_output(
        ["slate", "graph", "--preset", args.preset, "--build-dir", str(args.build),
         "--format", "json"], cwd=ROOT, encoding="utf-8"))
    platform = f'{args.profile.split("-", 1)[0]}-{args.profile.rsplit("-", 1)[1]}'
    compiler = "llvm-mingw" if platform.startswith("windows") else "clang"
    if graph["platform"] != platform or graph["compiler"] != compiler:
        raise SystemExit(f"Slate graph does not match SDK profile {args.profile}")
    selected = {target["name"] for target in graph["targets"] if target["kind"] == "static"}
    built_libraries = Path(graph["buildDirectory"]) / "lib"
    libraries = args.stage / "lib"
    libraries.mkdir(parents=True, exist_ok=False)
    archives = {}
    for component, target in components.items():
        if target not in selected:
            raise SystemExit(f"Slate did not select SDK target {target}")
        path = built_libraries / f"lib{target}.a"
        if not path.is_file():
            raise SystemExit(f"Static SDK archive is missing: {path}")
        shutil.copy2(path, libraries)
        archives[component] = path.name

    shutil.copytree(ROOT / "gcanvas/include", args.stage / "include")
    config_dir = libraries / "cmake" / "gCanvas"
    config_dir.mkdir(parents=True)
    config = Path(__file__).with_name("gCanvasConfig.cmake.in").read_text(encoding="utf-8")
    config = config.replace("@components@", ";".join(components))
    for component, archive in archives.items():
        config = config.replace(f"@{component}@", archive)
    (config_dir / "gCanvasConfig.cmake").write_text(config, encoding="utf-8")
    (config_dir / "gCanvasConfigVersion.cmake").write_text(
        f'set(PACKAGE_VERSION "{version}")\n'
        'if(PACKAGE_FIND_VERSION VERSION_EQUAL PACKAGE_VERSION)\n'
        '  set(PACKAGE_VERSION_EXACT TRUE)\n'
        '  set(PACKAGE_VERSION_COMPATIBLE TRUE)\n'
        'endif()\n', encoding="utf-8")
    return archives


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--stage", required=True, type=Path)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--preset", required=True)
    parser.add_argument("--cxx", required=True)
    parser.add_argument("--installed", required=True, type=Path)
    parser.add_argument("--profile", required=True)
    parser.add_argument("--triplet", required=True)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    if PROFILES.get(args.profile) != args.triplet:
        raise SystemExit(f"Unsupported native SDK profile/triplet: {args.profile}/{args.triplet}")
    sha = subprocess.check_output(
        ["git", "-C", str(ROOT), "rev-parse", "HEAD"], text=True
    ).strip()
    version = project_version()
    status = (args.installed / "vcpkg" / "status").read_text(encoding="utf-8")
    freetype = freetype_identity(status, args.triplet)
    components = sdk_targets(args.profile)
    compiler = subprocess.check_output([args.cxx, "--version"], encoding="utf-8").splitlines()[0]
    archives = stage_sdk(args, components, version)
    license_dir = args.stage / "share" / "licenses" / "gCanvas"
    license_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(ROOT / "gcanvas/LICENSE", license_dir / "LICENSE")
    shutil.copyfile(ROOT / "gcanvas/font_discovery/LICENSE", license_dir / "FontDiscovery-LICENSE")
    shutil.copyfile(ROOT / "LICENSE", license_dir / "PROJECT-LICENSE")
    shutil.copyfile(ROOT / "NOTICE", license_dir / "NOTICE")
    shutil.copyfile(ROOT / "THIRD_PARTY_NOTICES.md", license_dir / "THIRD_PARTY_NOTICES.md")
    provenance = {
        "product": "gCanvas",
        "version": version,
        "source_commit": sha,
        "profile": args.profile,
        "vcpkg_triplet": args.triplet,
        "vcpkg_tool_revision": os.environ["VCPKG_TOOL_REVISION"],
        "vcpkg_scripts_revision": os.environ["VCPKG_SCRIPTS_REVISION"],
        "vcpkg_cache_revision": os.environ["VCPKG_CACHE_REVISION"],
        "components": list(components),
        "archives": archives,
        "freetype": freetype,
        "shader_runtime": False,
        "build_configuration": "Release",
        "cxx_compiler_version": compiler,
    }
    (args.stage / "sdk-provenance.json").write_text(
        json.dumps(provenance, indent=2) + "\n", encoding="utf-8")
    (args.stage / "vcpkg-status.txt").write_text(status, encoding="utf-8")
    args.output.mkdir(parents=True, exist_ok=True)
    archive = args.output / f"gcanvas-{version}-desktop-gl-{args.profile}-{sha[:12]}.tar"
    with tarfile.open(archive, "w") as out:
        for path in sorted(args.stage.iterdir()):
            out.add(path, arcname=path.name)
    with archive.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    (args.output / "SHA256SUMS").write_text(
        f"{digest}  {archive.name}\n", encoding="ascii")
    print(f"{digest}  {archive.name}")


if __name__ == "__main__":
    main()
