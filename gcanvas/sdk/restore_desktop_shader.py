"""Prepare the published SaltsBase and CMeta inputs for the desktop shader SDK."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import tarfile
from tempfile import TemporaryDirectory

from contract import PROFILES

# Match the shared runtime used by Stun's native SDK. The development shader
# presets keep their own dependency versions.
INPUTS = {
    "salts-base": (
        "0.1.8",
        {
            "windows-llvm-mingw-x64": "2e787586e418ed1943d680b56a90cd725e545e77bdd3203fcc5f81a6799c7a28",
            "linux-clang-x64": "0414ecf3e6dfcefc61073c09b6ad5a41423eb1654572d8d6cfb9792d2212a585",
            "linux-clang-arm64": "0f8139280ca73b6e4e9837f8682d1c393f3b975c242e05017f543c802fc662f7",
            "macos-clang-arm64": "9c189b94732cfec35231d1ba262efdbb7414013b181a531fa1bae2caf2959dbe",
        },
    ),
    "cmeta": (
        "0.1.7",
        {
            "windows-llvm-mingw-x64": "9a6432e909e0f8e305bf1e7870a2448794285ff216d7a78a0ef69d8b7434d274",
            "linux-clang-x64": "87c8cafc020b38f674f56055a22684a1446af9f943cfaefab7f865f78088f92a",
            "linux-clang-arm64": "3d2e52d3dd9dea2cfe7d2543f8cc22d3b3e0721930325279887f7a32a60cc870",
            "macos-clang-arm64": "9368f32607b4fe085db0229693c004dd6debcf22108f9038be914c8a8e6d28ae",
        },
    ),
}
LIBSALTS = {
    "windows": ("lib/libsalts.dll.a", "bin/libsalts.dll"),
    "linux": ("lib/libsalts.so", "lib/libsalts.so"),
    "macos": ("lib/libsalts.dylib", "lib/libsalts.dylib"),
}


def dependency_identity(profile):
    return {
        name: {"version": version, "sha256": digests[profile]}
        for name, (version, digests) in INPUTS.items()
    }


def extract_sdk(directory, name, profile, identity):
    version = identity["version"]
    archive = directory / f"{name}-{version}-{profile}.tar"
    url = f"https://github.com/qigao/{name}/releases/download/v{version}/{archive.name}"
    subprocess.run(["curl", "--fail", "--location", "--silent", "--show-error",
                    "--retry", "2", "--output", str(archive), url], check=True)
    with archive.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != identity["sha256"]:
            raise SystemExit(f"Published {name} SDK checksum mismatch")
    destination = directory / name
    with tarfile.open(archive) as stream:
        stream.extractall(destination, filter="data")
    return destination


def restore(output, profile):
    os_name, *_, arch = profile.split("-")
    salts_link, salts_runtime = LIBSALTS[os_name]
    cmeta_link = "lib/libcmeta_cmeta.a"
    identity = dependency_identity(profile)
    receipt = output / "shader-sdk-inputs.json"
    if output.exists():
        if json.loads(receipt.read_text(encoding="utf-8")) != identity:
            raise SystemExit(f"Unexpected shader dependencies at {output}")
        return

    output.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=output.parent) as temporary:
        directory = Path(temporary)
        roots = {name: extract_sdk(directory, name, profile, package)
                 for name, package in identity.items()}
        prefix = directory / "prefix"
        for root in roots.values():
            shutil.copytree(root / "include", prefix / "include", dirs_exist_ok=True)
        for name, file in (("salts-base", salts_link), ("salts-base", salts_runtime),
                           ("cmeta", cmeta_link)):
            destination = prefix / file
            destination.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(roots[name] / file, destination)
        licenses = roots["salts-base"] / "share" / "licenses"
        if licenses.is_dir():
            shutil.copytree(licenses, prefix / "share" / "licenses")
        package = prefix / "share" / "slate" / "cmeta" / "pkg.json"
        package.parent.mkdir(parents=True)
        package.write_text(json.dumps({
            "kind": "prebuilt",
            "name": "cmeta",
            "version": identity["cmeta"]["version"],
            "os": os_name,
            "arch": arch,
            "abi": "mingw" if os_name == "windows" else os_name,
            "config": "release",
            "public": {
                "includeDirs": ["../../../include"],
                "libs": [f"../../../{cmeta_link}", f"../../../{salts_link}"],
            },
            "runtimeBins": [f"../../../{salts_runtime}"],
        }, indent=2) + "\n", encoding="utf-8")
        (prefix / receipt.name).write_text(json.dumps(identity, indent=2) + "\n", encoding="utf-8")
        prefix.rename(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--profile", required=True, choices=PROFILES)
    args = parser.parse_args()
    restore(args.output.resolve(), args.profile)
