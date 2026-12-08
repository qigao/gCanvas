"""Restore the pinned inputs for the native shader build."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tarfile
from tempfile import TemporaryDirectory

from restore_desktop_shader import PROFILES, restore as restore_desktop

HOST_PROFILES = {
    "windows-x64": "windows-llvm-mingw-x64",
    "windows-arm64": "windows-llvm-mingw-arm64",
    "linux-x64": "linux-clang-x64",
    "linux-arm64": "linux-clang-arm64",
    "macos-arm64": "macos-clang-arm64",
}
SALTS_BASE_VERSION = "0.1.14"
ANDROID_SALTS_BASE_SHA256 = "d6174cbc580d68f8f866d16899b3829467d9ab90f8078297bdb30b5a1357b012"
CMETA_VERSION = "0.1.13"
CMETA_COMMIT = "6ff225143afee9beb66270c0dcf7992cbf895a5d"


def restore_android_base(root):
    destination = root / f"salts-base-{SALTS_BASE_VERSION}-android-x64"
    if not destination.exists():
        with TemporaryDirectory(dir=root) as temporary:
            archive = Path(temporary) / f"{destination.name}.tar"
            url = f"https://github.com/qigao/salts-base/releases/download/v{SALTS_BASE_VERSION}/{archive.name}"
            subprocess.run(
                ["curl", "--fail", "--location", "--silent", "--show-error", "--retry", "2",
                 "--output", str(archive), url],
                check=True,
            )
            with archive.open("rb") as stream:
                if hashlib.file_digest(stream, "sha256").hexdigest() != ANDROID_SALTS_BASE_SHA256:
                    raise SystemExit("SaltsBase SDK checksum mismatch")
            extracted = Path(temporary) / "sdk"
            with tarfile.open(archive) as stream:
                stream.extractall(extracted, filter="data")
            extracted.rename(destination)

    metadata = destination / "share" / "slate" / "salts" / "pkg.json"
    package = json.loads(metadata.read_text(encoding="utf-8"))
    if package["version"] != SALTS_BASE_VERSION:
        raise SystemExit(f"Unexpected SaltsBase version in {metadata}")


def restore_cmeta(root):
    destination = root / f"cmeta-{CMETA_VERSION}-source"
    if not destination.exists():
        with TemporaryDirectory(dir=root) as temporary:
            source = Path(temporary) / "source"
            subprocess.run(
                ["git", "-c", "advice.detachedHead=false", "clone", "--quiet", "--depth", "1",
                 "--branch", f"v{CMETA_VERSION}", "https://github.com/qigao/cmeta.git", str(source)],
                check=True,
            )
            revision = subprocess.check_output(
                ["git", "-C", str(source), "rev-parse", "HEAD"], text=True
            ).strip()
            if revision != CMETA_COMMIT:
                raise SystemExit(f"Unexpected CMeta v{CMETA_VERSION} source commit")
            archive = Path(temporary) / "cmeta.tar"
            subprocess.run(
                ["git", "-C", str(source), "archive", "--format=tar", f"--output={archive}",
                 revision, "cmeta/include", "cmeta/src", "LICENSE", "NOTICE", "THIRD_PARTY_NOTICES.md"],
                check=True,
            )
            extracted = Path(temporary) / "cmeta"
            with tarfile.open(archive) as stream:
                stream.extractall(extracted, filter="data")
            (extracted / "source-revision").write_text(revision + "\n", encoding="ascii")
            extracted.rename(destination)

    if (destination / "source-revision").read_text(encoding="ascii").strip() != CMETA_COMMIT:
        raise SystemExit(f"Unexpected CMeta source commit at {destination}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--host", default="windows-x64")
    parser.add_argument("--target", choices=("android-x64", *PROFILES))
    args = parser.parse_args()
    output = args.output.resolve()
    profile = args.target or HOST_PROFILES.get(args.host)
    if profile is None:
        parser.error(f"No default shader SDK for {args.host}. Select a --target profile.")
    if profile == "android-x64":
        output /= "shader-sdk"
        output.mkdir(parents=True, exist_ok=True)
        restore_android_base(output)
        restore_cmeta(output)
    else:
        output = output / "desktop-shader-sdk" / profile
        restore_desktop(output, profile)
    print(f"Shader SDK inputs are ready in {output}")
