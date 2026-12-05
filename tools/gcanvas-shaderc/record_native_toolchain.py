"""Record the pinned native compiler inputs from the selected vcpkg triplet."""

import hashlib
import json
from pathlib import Path
import re
import sys

from restore_slang import NATIVE_LIBRARIES, VCPKG_BASELINE


def package_identity(prefix, port, version):
    metadata = prefix / "share" / port / "vcpkg.spdx.json"
    packages = json.loads(metadata.read_text(encoding="utf-8"))["packages"]
    installed = [package for package in packages if package["SPDXID"] == "SPDXRef-port"]
    if len(installed) != 1 or (installed[0]["name"], installed[0]["versionInfo"]) != (port, version):
        raise SystemExit(f"Expected {port} {version} in {metadata}")

    digests = [
        checksum["checksumValue"]
        for package in packages if package["SPDXID"] == "SPDXRef-resource-0"
        for checksum in package.get("checksums", [])
        if checksum["algorithm"] == "SHA512"
    ]
    if len(digests) != 1 or not re.fullmatch(r"[0-9a-f]{128}", digests[0]):
        raise SystemExit(f"Missing verified source SHA512 for {port} in {metadata}")
    return {"version": version, "source_sha512": digests[0]}


def main(prefix, output):
    native_inputs = {
        name: package_identity(prefix, **library)
        for name, library in NATIVE_LIBRARIES.items()
    }
    header = prefix / "include" / "picosha2.h"
    native_inputs["picosha2"]["header_sha256"] = hashlib.sha256(header.read_bytes()).hexdigest()
    identity = json.dumps(native_inputs, separators=(",", ":"), sort_keys=True)
    generated = (
        "#pragma once\n"
        "namespace gcanvas_shaderc_build {\n"
        f'inline constexpr char vcpkg_baseline[] = "{VCPKG_BASELINE}";\n'
        f'inline constexpr char native_inputs_json[] = R"gcanvas({identity})gcanvas";\n'
        "}\n"
    )
    if output.is_file() and output.read_text(encoding="ascii") == generated:
        return
    output.parent.mkdir(parents=True, exist_ok=True)
    output.write_text(generated, encoding="ascii", newline="\n")


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]))
