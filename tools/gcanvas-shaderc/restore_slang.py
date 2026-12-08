#!/usr/bin/env python3
"""Restore the pinned native Slang tool and record its actual runtime bytes.

Run before configuring the existing native gCanvas build. The compiler bundle
is a host tool; neither its libraries nor this lock belong to gCanvas runtime
link interfaces. Downloads use curl and require the published archive digest.
"""

import argparse
import hashlib
import json
import os
import pathlib
import stat
import subprocess
import tarfile
import tempfile
import zipfile


VERSION = "2026.23"
VCPKG_BASELINE = "5ee006c0f6b08462a0b1fe6005939b4ec57100a5"
NATIVE_LIBRARIES = {
    "spirv_cross": {"port": "spirv-cross", "version": "1.4.309.0"},
    "spirv_tools": {"port": "spirv-tools", "version": "1.4.309.0"},
    "picosha2": {"port": "picosha2", "version": "1.0.1"},
}
MAX_RUNTIME_FILES = 1024
MAX_RUNTIME_FILE_BYTES = 512 * 1024 * 1024
PROFILES = {
    "linux-clang-x64": {
        "archive": "slang-2026.23-linux-x86_64-glibc-2.28.tar.gz",
        "sha256": "4ae4dd4a045ed65e8cff7ab81dc9d1eee60674e927627b360276f21b155c8a81",
        "executable": "bin/slangc",
    },
    "linux-clang-arm64": {
        "archive": "slang-2026.23-linux-aarch64-glibc-2.28.tar.gz",
        "sha256": "c2a2e1ce89f94e6567f50f93102411db18ccc54c1046a63785cbf1d28b85a962",
        "executable": "bin/slangc",
    },
    "macos-clang-arm64": {
        "archive": "slang-2026.23-macos-aarch64.tar.gz",
        "sha256": "74cf600026e89e714540d07e200d59c9496be773b95fc39fe2495e8684216d88",
        "executable": "bin/slangc",
    },
    "windows-llvm-mingw-x64": {
        "archive": "slang-2026.23-windows-x86_64.zip",
        "sha256": "9fce5e31cc458a6e5752843c7b32f2f3c523efffdc65fad2031208fc0495c8b2",
        "executable": "bin/slangc.exe",
    },
    "windows-llvm-mingw-arm64": {
        "archive": "slang-2026.23-windows-aarch64.zip",
        "sha256": "1305277cb0632326792cd4d57046ad08ad1588bc17d3d56e1a8183df3f7fc855",
        "executable": "bin/slangc.exe",
    },
}
HOST_PROFILES = {
    "linux-x64": "linux-clang-x64",
    "linux-arm64": "linux-clang-arm64",
    "macos-arm64": "macos-clang-arm64",
    "windows-x64": "windows-llvm-mingw-x64",
    "windows-arm64": "windows-llvm-mingw-arm64",
}


def sha256_file(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def acquire_archive(archives, profile):
    archive = archives / profile["archive"]
    if not archive.exists():
        partial = archive.with_name(archive.name + ".part")
        url = (f"https://github.com/shader-slang/slang/releases/download/"
               f"v{VERSION}/{archive.name}")
        subprocess.run(
            ["curl", "--fail", "--silent", "--show-error", "--location",
             "--proto", "=https", "--proto-redir", "=https",
             "--connect-timeout", "15", "--max-time", "300",
             url, "--output", str(partial)], check=True)
        if sha256_file(partial) != profile["sha256"]:
            raise RuntimeError(f"Slang archive SHA256 mismatch: {partial}")
        partial.rename(archive)
    if sha256_file(archive) != profile["sha256"]:
        raise RuntimeError(f"Slang archive SHA256 mismatch: {archive}")
    return archive


def extract_archive(archive, destination):
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as bundle:
            for member in bundle.infolist():
                path = pathlib.PurePosixPath(member.filename)
                mode = member.external_attr >> 16
                if (path.is_absolute() or ".." in path.parts or
                        "\\" in member.filename or ":" in member.filename or
                        stat.S_ISLNK(mode)):
                    raise RuntimeError(f"Unsafe Slang archive member: {member.filename}")
            bundle.extractall(destination)
    else:
        with tarfile.open(archive) as bundle:
            bundle.extractall(destination, filter="data")


def runtime_files(sdk):
    files = []
    for directory in ("bin", "lib", "lib64"):
        for path in (sdk / directory).rglob("*"):
            if not path.is_file():
                continue
            if not path.resolve(strict=True).is_relative_to(sdk):
                raise RuntimeError(f"Slang runtime file escapes SDK: {path}")
            if path.stat().st_size > MAX_RUNTIME_FILE_BYTES:
                raise RuntimeError(f"Slang runtime file exceeds size limit: {path}")
            files.append({"path": path.relative_to(sdk).as_posix(),
                          "sha256": sha256_file(path)})
            if len(files) > MAX_RUNTIME_FILES:
                raise RuntimeError("Slang runtime file count exceeds limit")
    if not files:
        raise RuntimeError("Slang bundle contains no runtime files")
    return sorted(files, key=lambda entry: entry["path"])


def export_environment(executable, lock):
    environment = {
        "GCANVAS_SLANGC_EXECUTABLE": executable.as_posix(),
        "GCANVAS_SHADER_TOOLCHAIN_LOCK": lock.as_posix(),
    }
    with open(os.environ["GITHUB_ENV"], "a", encoding="utf-8") as output:
        for name, value in environment.items():
            output.write(f"{name}={value}\n")


def bundle_lock(sdk, profile_name):
    profile = PROFILES[profile_name]
    files = runtime_files(sdk)
    if not any(entry["path"] == profile["executable"] for entry in files):
        raise RuntimeError(f"Slang bundle lacks {profile['executable']}")
    return {
        "schema": 1,
        "host_profile": profile_name,
        "slang": {
            "repository": "shader-slang/slang",
            "version": VERSION,
            "archive": profile["archive"],
            "archive_sha256": profile["sha256"],
            "files": files,
        },
        "native_libraries": {"vcpkg_baseline": VCPKG_BASELINE, **NATIVE_LIBRARIES},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", required=True, type=pathlib.Path)
    parser.add_argument("--archives", required=True, type=pathlib.Path)
    parser.add_argument("--host", help="Slate host OS and architecture")
    parser.add_argument("--profile", choices=PROFILES, help="override the host profile")
    parser.add_argument("--export-env", action="store_true")
    args = parser.parse_args()
    profile_name = args.profile or HOST_PROFILES.get(args.host)
    if profile_name is None:
        parser.error("No default Slang bundle for this host. Select a --profile.")
    sdk = args.sdk.resolve()
    lock = sdk / "toolchain-lock.json"
    profile = PROFILES[profile_name]
    if sdk.exists():
        receipt = bundle_lock(sdk, profile_name)
        if json.loads(lock.read_text(encoding="utf-8")) != receipt:
            raise RuntimeError(f"Slang SDK differs from its lock: {lock}")
    else:
        archives = args.archives.resolve()
        sdk.parent.mkdir(parents=True, exist_ok=True)
        archives.mkdir(parents=True, exist_ok=True)
        archive = acquire_archive(archives, profile)
        with tempfile.TemporaryDirectory(prefix="gcanvas-slang-", dir=sdk.parent) as temporary:
            stage = pathlib.Path(temporary) / "sdk"
            stage.mkdir()
            extract_archive(archive, stage)
            receipt = bundle_lock(stage, profile_name)
            (stage / lock.name).write_text(
                json.dumps(receipt, indent=2, sort_keys=True) + "\n", encoding="utf-8")
            stage.rename(sdk)
    executable = sdk / profile["executable"]
    if args.export_env:
        export_environment(executable, lock)
    print(json.dumps({"executable": executable.as_posix(),
                      "lock": lock.as_posix(), "runtime_files": len(receipt["slang"]["files"]),
                      "archive_sha256": profile["sha256"]}, indent=2))


if __name__ == "__main__":
    main()
