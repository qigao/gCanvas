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

from contract import COMPONENTS, PROFILES, freetype_identity


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--stage", required=True, type=Path)
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--installed", required=True, type=Path)
    parser.add_argument("--profile", required=True)
    parser.add_argument("--triplet", required=True)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    if PROFILES.get(args.profile) != args.triplet:
        raise SystemExit(f"Unsupported native SDK profile/triplet: {args.profile}/{args.triplet}")
    root = Path(__file__).resolve().parents[3]
    sha = subprocess.check_output(
        ["git", "-C", str(root), "rev-parse", "HEAD"], text=True
    ).strip()
    # Consume the producer's generated build metadata, not incidental cache keys.
    build_metadata = dict(
        line.split("=", 1)
        for line in (args.build / "gcanvas-sdk-build.txt").read_text(
            encoding="utf-8").splitlines()
    )
    version = build_metadata["version"]
    status = (args.installed / "vcpkg" / "status").read_text(encoding="utf-8")
    license_dir = args.stage / "share" / "licenses" / "gCanvas"
    license_dir.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(root / "shared/gcanvas/LICENSE", license_dir / "LICENSE")
    provenance = {
        "product": "gCanvas",
        "version": version,
        "source_commit": sha,
        "profile": args.profile,
        "vcpkg_triplet": args.triplet,
        "vcpkg_tool_revision": os.environ["VCPKG_TOOL_REVISION"],
        "vcpkg_scripts_revision": os.environ["VCPKG_SCRIPTS_REVISION"],
        "vcpkg_cache_revision": os.environ["VCPKG_CACHE_REVISION"],
        "components": COMPONENTS,
        "freetype": freetype_identity(status, args.triplet),
        "shader_runtime": False,
        "build_configuration": "Release",
        "cxx_compiler": build_metadata["cxx_compiler"],
        "cxx_compiler_id": build_metadata["cxx_compiler_id"],
        "cxx_compiler_version": build_metadata["cxx_compiler_version"],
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
