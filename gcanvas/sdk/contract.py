"""Canonical native desktop SDK identity shared by packaging and publication."""

PROFILES = {
    "windows-llvm-mingw-x64": "qigao-x64-windows-llvm-mingw",
    "linux-clang-x64": "x64-linux",
    "linux-clang-arm64": "arm64-linux",
    "macos-clang-arm64": "arm64-osx",
}
COMPONENTS = ["Core", "OpenGL", "Window", "FontDiscovery"]

import json
from pathlib import Path


def freetype_identity(status, triplet):
    """Read the producer's installed core package identity, not a version guess."""
    manifest_path = Path(__file__).resolve().parents[2] / "vcpkg.json"
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    expected = next(p for p in manifest["overrides"] if p["name"] == "freetype")
    cores = []
    for paragraph in status.split("\n\n"):
        fields = dict(
            line.split(": ", 1) for line in paragraph.splitlines()
            if line and not line[0].isspace() and ": " in line
        )
        if (fields.get("Package") == "freetype"
                and fields.get("Architecture") == triplet
                and "Feature" not in fields
                and fields.get("Status") == "install ok installed"):
            cores.append(fields)
    if len(cores) != 1:
        raise SystemExit(f"Expected one installed FreeType core package for {triplet}")
    core = cores[0]
    actual = {"version": core["Version"],
              "port_version": int(core.get("Port-Version", "0")),
              "abi": core["Abi"]}
    if (actual["version"] != expected["version"]
            or actual["port_version"] != expected["port-version"]
            or not actual["abi"]):
        raise SystemExit(f"FreeType dependency identity mismatch: {actual}")
    return actual
