#!/usr/bin/env python3
"""Publish only artifacts from the fully qualified native SDK producer."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tarfile


from contract import COMPONENTS, PROFILES, freetype_identity

REQUIRED_WORKFLOWS = (
    "gCanvas native SDK",
    "Stun runtime conformance",
    "gCanvas OpenGLES runtime",
    "gCanvas Android EGL compile",
    "gCanvas Android runtime",
)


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
    require(args.run_id > 0, "Positive producer run ID required")

    # A squash merge may change the commit hash, never the tested source tree.
    repo = "repos/" + args.repository
    source_tree = gh_json("api", f"{repo}/git/commits/{args.head}")["tree"]["sha"]
    target_tree = gh_json("api", f"{repo}/git/commits/{args.target}")["tree"]["sha"]
    require(source_tree == target_tree, "Release target differs from tested source tree")

    pages = gh_json(
        "api", "--paginate", "--slurp",
        f"{repo}/actions/runs?head_sha={args.head}&event=pull_request&per_page=100",
    )
    latest = {}
    for page in pages:
        for run in page["workflow_runs"]:
            if run["head_sha"] != args.head:
                continue
            previous = latest.get(run["name"])
            if previous is None or run["id"] > previous["id"]:
                latest[run["name"]] = run
    evidence = {}
    for name in REQUIRED_WORKFLOWS:
        run = latest.get(name)
        require(run and run["status"] == "completed" and run["conclusion"] == "success",
                f"Exact-head native workflow is not successful: {name}")
        evidence[name] = run["id"]
    require(evidence["gCanvas native SDK"] == args.run_id,
            "Selected SDK run is not the successful latest exact-head producer")

    args.output.mkdir(parents=True, exist_ok=False)
    files = []
    packages = {}
    for profile, triplet in PROFILES.items():
        directory = args.output / profile
        directory.mkdir()
        artifact = f"gcanvas-sdk-{profile}-{args.head}"
        subprocess.run(["gh", "run", "download", str(args.run_id), "--repo",
                        args.repository, "--name", artifact, "--dir", str(directory)],
                       check=True)
        filename = f"gcanvas-{args.version}-desktop-gl-{profile}-{args.head[:12]}.tar"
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
        require(provenance["product"] == "gCanvas" and
                provenance["version"] == args.version and
                provenance["source_commit"] == args.head and
                provenance["profile"] == profile and
                provenance["vcpkg_triplet"] == triplet and
                provenance["build_configuration"] == "Release" and
                provenance["components"] == COMPONENTS and
                provenance["freetype"] == freetype and
                provenance["shader_runtime"] is False,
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
        "native_workflows": evidence,
        "packages": packages,
    }, indent=2) + "\n", encoding="utf-8")
    sums = args.output / "SHA256SUMS"
    sums.write_text("".join(
        f"{package['sha256']}  {package['name']}\n" for package in packages.values()
    ), encoding="ascii")
    notes = args.output / "release-notes.md"
    notes.write_text(
        f"Native desktop OpenGL SDK {args.version}\n\n"
        f"Tested source: `{args.head}`. Release commit: `{args.target}`.\n"
        f"Producer and native qualification: https://github.com/{args.repository}/actions/runs/{args.run_id}\n\n"
        "Static Core, OpenGL, Window and FontDiscovery libraries. Windows x64 LLVM-MinGW, "
        "Linux x64/arm64 Clang and macOS arm64 Apple Clang. "
        "Linux real GL pixels qualified; Windows/macOS hosted tests qualify native libraries and fonts, not GPU pixel parity. "
        "No ShaderRuntime, Vulkan, GLES, AndroidEGL, FlexUI or third-party binaries in these SDK archives. "
        "FreeType 2.13.3#0; the manifest records its actual ABI. "
        "Select one compatible downstream dependency graph. Exact source, dependency and SHA256 records "
        "are in the attached manifest.\n", encoding="utf-8")

    tag = f"gcanvas-v{args.version}"
    # Do not silently attach assets to a pre-existing tag or replace a release.
    tags = subprocess.check_output(
        ["git", "ls-remote", "--tags", "origin", f"refs/tags/{tag}"], text=True)
    require(not tags.strip(), f"Tag already exists: {tag}")
    subprocess.run(["gh", "release", "create", tag, "--repo", args.repository,
                    "--target", args.target, "--title", f"gCanvas {args.version} desktop GL SDK",
                    "--notes-file", str(notes), "--draft",
                    *[str(p) for p in files], str(manifest), str(sums)], check=True)
    # Only publish after every checked asset was attached to the draft.
    subprocess.run(["gh", "release", "edit", tag, "--repo", args.repository,
                    "--draft=false"], check=True)


if __name__ == "__main__":
    main()
