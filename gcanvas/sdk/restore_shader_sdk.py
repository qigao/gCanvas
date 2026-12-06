"""Restore the pinned inputs for the native shader build."""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tarfile
from tempfile import TemporaryDirectory


SALTS_BASE_VERSION = "0.1.14"
SALTS_BASE_PROFILES = {
    "windows-x64": ("windows-llvm-mingw-x64", "534100bbe0c53bdbb1a35edf98a62f1848969d2c669ba7b5c3068a564b0ee3a0"),
    "linux-x64": ("linux-clang-x64", "f34f669a24c76b7e417202d9ff307fc2bb3a52fcef8ef3fd62e128797599b82b"),
    "macos-arm64": ("macos-clang-arm64", "0fba02ef87e34e06b7b5bf64eaf45aeae3223a36d3ff7d6d24707f62d9f19e99"),
    "android-x64": ("android-x64", "d6174cbc580d68f8f866d16899b3829467d9ab90f8078297bdb30b5a1357b012"),
}
CMETA_VERSION = "0.1.13"
CMETA_COMMIT = "6ff225143afee9beb66270c0dcf7992cbf895a5d"


def restore_base(root, host):
    profile, digest = SALTS_BASE_PROFILES[host]
    directory = f"salts-base-{SALTS_BASE_VERSION}"
    destination = root / (directory if host == "windows-x64" else f"{directory}-{host}")
    if not destination.exists():
        with TemporaryDirectory(dir=root) as temporary:
            archive = Path(temporary) / f"{directory}-{profile}.tar"
            url = f"https://github.com/qigao/salts-base/releases/download/v{SALTS_BASE_VERSION}/{archive.name}"
            subprocess.run(
                ["curl", "--fail", "--location", "--silent", "--show-error", "--retry", "2",
                 "--output", str(archive), url],
                check=True,
            )
            with archive.open("rb") as stream:
                if hashlib.file_digest(stream, "sha256").hexdigest() != digest:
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
    parser.add_argument("--host", choices=SALTS_BASE_PROFILES, default="windows-x64")
    parser.add_argument("--target", choices=["android-x64"])
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    restore_base(output, args.target or args.host)
    restore_cmeta(output)
    print(f"SaltsBase {SALTS_BASE_VERSION} and CMeta {CMETA_VERSION} are ready in {output}")
