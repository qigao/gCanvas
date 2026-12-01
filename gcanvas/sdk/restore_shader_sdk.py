"""Restore the pinned inputs for the Windows LLVM-MinGW shader build."""

import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tarfile
from tempfile import TemporaryDirectory


SALTS_BASE_VERSION = "0.1.14"
SALTS_BASE_ARCHIVE = f"salts-base-{SALTS_BASE_VERSION}-windows-llvm-mingw-x64.tar"
SALTS_BASE_SHA256 = "534100bbe0c53bdbb1a35edf98a62f1848969d2c669ba7b5c3068a564b0ee3a0"
CMETA_VERSION = "0.1.13"
CMETA_COMMIT = "6ff225143afee9beb66270c0dcf7992cbf895a5d"


def restore_base(root):
    destination = root / f"salts-base-{SALTS_BASE_VERSION}"
    if not destination.exists():
        with TemporaryDirectory(dir=root) as temporary:
            archive = Path(temporary) / SALTS_BASE_ARCHIVE
            url = f"https://github.com/qigao/salts-base/releases/download/v{SALTS_BASE_VERSION}/{archive.name}"
            subprocess.run(
                ["curl", "--fail", "--location", "--silent", "--show-error", "--retry", "2",
                 "--output", str(archive), url],
                check=True,
            )
            with archive.open("rb") as stream:
                if hashlib.file_digest(stream, "sha256").hexdigest() != SALTS_BASE_SHA256:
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
    output = Path(sys.argv[1]).resolve()
    output.mkdir(parents=True, exist_ok=True)
    restore_base(output)
    restore_cmeta(output)
    print(f"SaltsBase {SALTS_BASE_VERSION} and CMeta {CMETA_VERSION} are ready in {output}")
