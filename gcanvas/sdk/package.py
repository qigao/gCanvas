#!/usr/bin/env python3
"""Package the already built and tested gCanvas producer installation."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess

from contract import (HEADER_ONLY_TARGETS, PROFILES, ROOT, freetype_identity,
                      project_version, sdk_archive, sdk_package_path, sdk_targets,
                      verify_package_identity)
from restore_desktop_shader import dependency_identity


def stage_sdk(args, targets, version):
    args.stage.mkdir(parents=True, exist_ok=False)
    subprocess.run(
        ["slate", "install", "--preset", args.preset, "--build-dir", str(args.build),
         "--prefix", str(args.stage), "--components", "runtime,dev", "--targets", *targets],
        cwd=ROOT, check=True,
    )
    archives = {}
    for target in targets:
        path = args.stage / sdk_package_path(target)
        package = json.loads(path.read_text(encoding="utf-8"))
        verify_package_identity(package, target, version, args.profile)
        if target not in HEADER_ONLY_TARGETS:
            archive = f"lib{target}.a"
            if not (args.stage / "lib" / archive).is_file():
                raise SystemExit(f"Missing SDK archive {archive}")
            archives[target] = archive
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
    args.build = args.build.resolve()
    args.stage = args.stage.resolve()
    args.output = args.output.resolve()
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
    os_name, *_, arch = args.profile.split("-")
    shader_inputs = ROOT / "build/desktop-shader-sdk" / f"{os_name}-{arch}"
    dependency_licenses = shader_inputs / "share" / "licenses"
    if dependency_licenses.is_dir():
        shutil.copytree(dependency_licenses, license_dir.parent, dirs_exist_ok=True)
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
        "shader_runtime": True,
        "shader_dependencies": dependency_identity(args.profile),
        "build_configuration": "Release",
        "cxx_compiler_version": compiler,
    }
    (args.stage / "sdk-provenance.json").write_text(
        json.dumps(provenance, indent=2) + "\n", encoding="utf-8")
    (args.stage / "vcpkg-status.txt").write_text(status, encoding="utf-8")
    args.output.mkdir(parents=True, exist_ok=True)
    archive = args.output / sdk_archive(version, args.profile, sha)
    subprocess.run(
        ["slate", "fs", "pack", "-C", str(args.stage), str(archive),
         *sorted(path.name for path in args.stage.iterdir())],
        cwd=ROOT, check=True,
    )
    with archive.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    (args.output / "SHA256SUMS").write_text(
        f"{digest}  {archive.name}\n", encoding="ascii")
    print(f"{digest}  {archive.name}")


if __name__ == "__main__":
    main()
