# Native gCanvas SDK: desktop OpenGL

This page describes the parent repository's SDK workflow. For the standalone
source release, use the root Slate build instructions. [Build with Slate](../../README.md#build-with-slate)

One producer builds and exports the actual static targets `gCanvas::Core`,
`gCanvas::OpenGL`, `gCanvas::Window`, and `gCanvas::FontDiscovery`. The
repository's root `vcpkg.json` selects FreeType **2.13.3#0** with the existing
published vcpkg-cache v0.1.9 infrastructure. The unshipped #3 cache
candidate is not an SDK input. This selection does not include ClearTTY's
three allocation rollback patches. The SDK does not bundle a second
FreeType or other third-party library. ClearTTY #54 qualified the same
FreeType port, but native build logs showed different libpng, host
CMake helper versions and Windows triplets. Both projects must select
the pinned upstream registry commit `5ee006c0f6b08462a0b1fe6005939b4ec57100a5`
with libpng 1.6.59#0, zlib 1.3.2#2 and FreeType 2.13.3#0. Do not downgrade
libpng to the older 1.6.58 producer. APNG and tools features are not selected.
The manifest embeds the official upstream Git registry with both `reference`
and `baseline` pinned to that commit. This separates port version resolution
from the vcpkg-cache v0.1.9 scripts checkout, whose builtin version database
lacks libpng 1.6.59. Retain the original GLFW 3.4#1 pin. Exact installed ABI comparison and
real downstream linkage remain required before consumer migration.

The native matrix is Windows x64 (LLVM-MinGW 20261020), Linux x64/ARM64 (host Clang),
and macOS ARM64 (Apple Clang). All four build the same four components and
execute the existing native regressions, including real installed-font
discovery. Linux additionally exercises real OpenGL framebuffer pixels under
X11/Xvfb with Mesa. Linux Window links native X11 and libxkbcommon
development libraries (pkg-config); FontDiscovery-only imports do not
require these Window dependencies. Hosted Windows/macOS CI does not establish physical GPU
pixel parity. The four architecture-matched archives are produced only after
native CTest succeeds. Each contains the actual installed headers, static
libraries, CMake exports, licenses, compiler/dependency/source provenance and
SHA256SUMS, including the installed FreeType version, port-version and ABI.
Downstream applications must choose a single compatible dependency graph.
`find_package(gCanvas CONFIG REQUIRED COMPONENTS FontDiscovery)` loads only
the independent C11 font target and its font dependencies, not GLFW, GLAD,
CMeta or renderer targets. The default package import still loads the built
components; both imports refer to the same exported native libraries.

There is no older SDK producer, alternate FreeType version, compatibility
package, installer/consumer fixture or synthetic CI lane. Only the selected
manifest identity is accepted; other SDK candidates are not publication inputs.

## Publish

After all five required exact-HEAD workflows succeed and the producer PR
merges, dispatch **Publish gCanvas native SDK** on master with the tested
PR HEAD, native SDK run ID and version (initially 0.8.0). The tested source
tree must equal the release commit tree. Publication validates all four
archives, their SHA256 and their actual dependency identity before publishing
the versioned release. Existing tags are never overwritten. The downstream
lock selects the official release URL, exact SHA256, profile and dependency
identity, not an Actions artifact. The release does not imply qualification
of Vulkan, GLES, AndroidEGL, ShaderRuntime, FlexUI or ClearTTY integration.
