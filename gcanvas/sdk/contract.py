"""Canonical native desktop SDK identity shared by packaging and publication."""

import json
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]

PROFILES = {
    "windows-llvm-mingw-x64": "qigao-x64-windows-llvm-mingw",
    "linux-clang-x64": "x64-linux",
    "linux-clang-arm64": "arm64-linux",
    "macos-clang-arm64": "arm64-osx",
}
TARGETS = {
    "Core": "gcanvas_core",
    "OpenGL": "gcanvas_opengl",
    "Window": "gcanvas_window",
    "FontDiscovery": "gcanvas_font_discovery",
}


def sdk_targets(profile):
    if profile not in PROFILES:
        raise SystemExit(f"Unsupported native SDK profile: {profile}")
    return {component: target for component, target in TARGETS.items()
            if component != "Window" or not profile.startswith("macos-")}


def manifest():
    return json.loads((ROOT / "vcpkg.json").read_text(encoding="utf-8"))


def project_version():
    version = json.loads((ROOT / "slate.json").read_text(encoding="utf-8"))["version"]
    if manifest()["version-semver"] != version:
        raise SystemExit("The Slate and vcpkg project versions differ")
    return version


def freetype_identity(status, triplet):
    """Read the producer's installed core package identity, not a version guess."""
    expected = next(p for p in manifest()["overrides"] if p["name"] == "freetype")
    cores = []
    for paragraph in status.replace("\r\n", "\n").split("\n\n"):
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
