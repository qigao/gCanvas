# gCanvas and GraphLayout

`gcanvas/` provides the C++17 canvas, renderer backends, and native window and
font services. `layout/` provides renderer-independent graph placement, routing,
and optimization. Their Slate targets share a root build and can be selected
individually.

## Build with Slate

Use Slate 0.1.21 with Ninja and pkgconf on your path. Copy `.env.example` to
`.env` and set the paths for your toolchain. Set `GCANVAS_VCPKG_ROOT` to a
bootstrapped vcpkg checkout at the registry revision in
`vcpkg.json`. From an x64 Visual Studio Developer PowerShell, restore
the pinned packages and build both modules.

```powershell
slate exec restore-dependencies -- --triplet x64-windows --host-triplet x64-windows
slate doctor --preset release
slate build --preset release
slate test --preset release
slate run --preset release --target gcanvas_showcase -- opengl
```

Use `release-msvc` with `VSDEVCMD_BAT` to let Slate initialize MSVC. For
`release-mingw`, set `LLVM_MINGW_ROOT` and point
`GCANVAS_VCPKG_INSTALLED_DIR` at a separate installation for the
`qigao-x64-windows-llvm-mingw` triplet. Restore it with the corresponding
vcpkg-cache overlay triplets and LLVM-MinGW toolchain environment. On Linux, use
the native `x64-linux` or `arm64-linux` triplet and install X11, xkbcommon, and
Fontconfig development packages for the desktop targets.

## Select a configuration

| Preset | Builds or runs |
| --- | --- |
| `release` | Canvas core, desktop OpenGL, font discovery, and graph algorithms. On Windows and Linux it includes Window and the showcase. |
| `gpu` | Desktop build with real-window OpenGL pixel and showcase smoke tests. |
| `vulkan` | Desktop OpenGL and Vulkan with dual-backend linkage and GPU tests. Restore with `--x-feature=vulkan`. |
| `svg` | Canvas core and the PlutoSVG adapter. Restore with `--x-feature=svg`. |
| `gles` | Linux OpenGL ES and its EGL smoke test. Requires native GLES and EGL development packages. |
| `shader-mingw` | Windows x64 LLVM-MinGW desktop build with image materials and shader contract tests. Restore with `--x-feature=shader`. |
| `shader-vulkan-mingw` | Windows x64 LLVM-MinGW OpenGL and Vulkan shader build with GPU pixel tests. Restore with `--x-feature=shader --x-feature=vulkan`. |
| `layout` | Graph libraries and their standalone tests. Requires a compiler and Ninja. |
| `layout-benchmarks` | Graph libraries and the force and stress comparison executables. |

`slate test --preset PRESET --list` shows the selected tests. Use `--label
gcanvas` or `--label layout` to run either suite, and `--label gpu` for GPU
tests. GPU tests require a display and a compatible driver.

Pass every feature flag you need in the same dependency restore to share one
vcpkg install tree.

## Windows shader build

Use the LLVM-MinGW setup above and restore the `shader` vcpkg feature. Then
run the SDK restore and shader tests from the repository root. The SDK
restore uses Python 3.12 or newer, Git, and curl.

```powershell
slate exec restore-shader-sdk
slate test --preset shader-mingw --label shader
slate run --preset shader-mingw --target gcanvas_showcase -- opengl --smoke
```

Restore both the `shader` and `vulkan` vcpkg features, then run the Vulkan
showcase and GPU pixel tests with
`slate test --preset shader-vulkan-mingw --label vulkan`.

The shader targets use the SaltsBase 0.1.14 core SDK and compile CMeta's
0.1.13 source against it. The published CMeta 0.1.13 SDK bundles SaltsBase
0.1.11. The test reads the committed Slang assets.
[SaltsBase 0.1.14](https://github.com/qigao/salts-base/releases/tag/v0.1.14) ·
[CMeta 0.1.13](https://github.com/qigao/cmeta/releases/tag/v0.1.13)

[gCanvas reference](gcanvas/README.md) ·
[GraphLayout reference](layout/README.md)

## Native SDK releases

Select the desktop archive for your operating system, CPU and compiler ABI.
The packages include the independent FontDiscovery C API. [Native SDK packages](gcanvas/sdk/README.md)

## Licenses

The standalone repository retains the license files from the original project
and gCanvas's upstream source. [Repository license](LICENSE) ·
[gCanvas upstream license](gcanvas/LICENSE) ·
[Third-party notices](THIRD_PARTY_NOTICES.md)
