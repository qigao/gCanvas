#!/usr/bin/env python3
"""Publish only artifacts from the fully qualified native SDK producer."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tarfile


from contract import (HEADER_ONLY_TARGETS, PROFILES, freetype_identity,
                      project_version, sdk_archive, sdk_package_path, sdk_targets,
                      verify_package_identity)
from restore_desktop_shader import dependency_identity


def gh_json(*args):
    return json.loads(subprocess.check_output(["gh", *args], text=True))


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--repository", required=True)
    parser.add_argument("--head", required=True)
    parser.add_argument("--target", required=True)
    parser.add_argument("--run-id", required=True, type=int)
    parser.add_argument("--version", required=True)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    require(re.fullmatch(r"[0-9a-f]{40}", args.head), "Exact producer HEAD required")
    require(re.fullmatch(r"[0-9a-f]{40}", args.target), "Exact release commit required")
    require(re.fullmatch(r"\d+\.\d+\.\d+", args.version), "Numeric SDK version required")
    require(args.version == project_version(), "Release version differs from project manifests")
    require(args.run_id > 0, "Positive producer run ID required")

    # A squash merge may change the commit hash, never the tested source tree.
    repo = "repos/" + args.repository
    source_tree = gh_json("api", f"{repo}/git/commits/{args.head}")["tree"]["sha"]
    target_tree = gh_json("api", f"{repo}/git/commits/{args.target}")["tree"]["sha"]
    require(source_tree == target_tree, "Release target differs from tested source tree")

    run = gh_json("api", f"{repo}/actions/runs/{args.run_id}")
    require(run["name"] == "gCanvas native SDK" and
            run["path"].split("@", 1)[0] == ".github/workflows/native-sdk.yml" and
            run["head_sha"] == args.head and run["status"] == "completed" and
            run["conclusion"] == "success",
            "The selected run must be the successful native SDK workflow for the tested commit")

    args.output.mkdir(parents=True, exist_ok=False)
    files = []
    packages = {}
    for profile, triplet in PROFILES.items():
        components = sdk_targets(profile)
        directory = args.output / profile
        directory.mkdir()
        artifact = f"gcanvas-sdk-{profile}-{args.head}"
        subprocess.run(["gh", "run", "download", str(args.run_id), "--repo",
                        args.repository, "--name", artifact, "--dir", str(directory)],
                       check=True)
        filename = sdk_archive(args.version, profile, args.head)
        archive = directory / filename
        with archive.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        require((directory / "SHA256SUMS").read_text(encoding="ascii").split() ==
                [digest, filename], f"SDK SHA256 mismatch for {profile}")
        with tarfile.open(archive, "r:") as package:
            member = package.getmember("sdk-provenance.json")
            require(member.isfile() and member.size <= 65536,
                    "Invalid SDK provenance record")
            with package.extractfile(member) as stream:
                provenance = json.load(stream)
            member = package.getmember("vcpkg-status.txt")
            require(member.isfile() and member.size <= 4 * 1024 * 1024,
                    "Invalid installed dependency status record")
            with package.extractfile(member) as stream:
                freetype = freetype_identity(stream.read().decode("utf-8"), triplet)
            require(set(provenance["archives"]) == set(components) - HEADER_ONLY_TARGETS,
                    f"Unexpected archive components for {profile}")
            for target, library in provenance["archives"].items():
                require(library == f"lib{target}.a" and
                        package.getmember(f"lib/{library}").isfile(),
                        f"Missing static library {library} for {profile}")
            for target in components:
                member = package.getmember(sdk_package_path(target))
                require(member.isfile() and member.size <= 65536,
                        f"Invalid Slate package for {target} on {profile}")
                with package.extractfile(member) as stream:
                    verify_package_identity(json.load(stream), target, args.version, profile)
            for path in ("include/gcanvas/font_discovery.h",
                         "include/graphlayout/orthogonal.h",
                         "share/licenses/gCanvas/LICENSE"):
                require(package.getmember(path).isfile(), f"Missing SDK file {path} for {profile}")
        require(provenance["product"] == "gCanvas" and
                provenance["version"] == args.version and
                provenance["source_commit"] == args.head and
                provenance["profile"] == profile and
                provenance["vcpkg_triplet"] == triplet and
                provenance["build_configuration"] == "Release" and
                provenance["components"] == components and
                provenance["freetype"] == freetype and
                provenance["shader_runtime"] is True and
                provenance["shader_dependencies"] == dependency_identity(profile),
                f"SDK identity mismatch for {profile}")
        target = args.output / filename
        archive.rename(target)
        files.append(target)
        packages[profile] = {"name": filename, "sha256": digest,
                             "provenance": provenance}

    manifest = args.output / "gcanvas-sdk-manifest.json"
    manifest.write_text(json.dumps({
        "version": args.version,
        "source_commit": args.head,
        "release_commit": args.target,
        "source_tree": source_tree,
        "producer_run": args.run_id,
        "native_workflows": {run["name"]: run["id"]},
        "packages": packages,
    }, indent=2) + "\n", encoding="utf-8")
    sums = args.output / "SHA256SUMS"
    sums.write_text("".join(
        f"{package['sha256']}  {package['name']}\n" for package in packages.values()
    ), encoding="ascii")
    notes = args.output / "release-notes.md"
    notes.write_text(
        f"Native Slate SDK {args.version}\n\n"
        f"Tested source: `{args.head}`. Release commit: `{args.target}`.\n"
        f"Producer and native qualification: https://github.com/{args.repository}/actions/runs/{args.run_id}\n\n"
        "Includes gCanvas Core, OpenGL, Vulkan, the Gaussian shader runtime, SVG, Window, FontDiscovery, and GraphLayout "
        "for Windows x64 LLVM-MinGW, Linux x64 and ARM64 Clang, and macOS ARM64 Apple Clang. "
        "Import the required `share/slate/<target>/pkg.json` files from the unpacked SDK. "
        "For the desktop shader runtime, also import the upstream `salts` and `cmeta_cmeta` "
        "packages at the versions in `sdk-provenance.json`.\n\n"
        "Slate builds and tests both the producer and relocated consumer. "
        "Linux also runs OpenGL pixel tests under Mesa. "
        "The attached manifest records each archive's components, checksum, toolchain and FreeType 2.13.3#0 ABI. "
        "Use the recorded ABI with your downstream dependencies.\n", encoding="utf-8")

    tag = f"v{args.version}"
    # Do not silently attach assets to a pre-existing tag or replace a release.
    tags = subprocess.check_output(
        ["git", "ls-remote", "--tags", "origin", f"refs/tags/{tag}"], text=True)
    require(not tags.strip(), f"Tag already exists: {tag}")
    subprocess.run(["gh", "release", "create", tag, "--repo", args.repository,
                    "--target", args.target, "--title", f"gCanvas {args.version} Slate SDK",
                    "--notes-file", str(notes), "--draft",
                    *[str(p) for p in files], str(manifest), str(sums)], check=True)
    # Only publish after every checked asset was attached to the draft.
    draft = gh_json("release", "view", tag, "--repo", args.repository, "--json", "assets,isDraft")
    require(draft["isDraft"] and
            {asset["name"] for asset in draft["assets"] if asset["state"] == "uploaded"} ==
            {path.name for path in files} | {manifest.name, sums.name},
            "The draft does not contain the complete SDK matrix")
    subprocess.run(["gh", "release", "edit", tag, "--repo", args.repository,
                    "--draft=false"], check=True)


if __name__ == "__main__":
    main()
