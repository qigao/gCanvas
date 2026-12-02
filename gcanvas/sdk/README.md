# Native desktop SDK

The native SDK workflow builds and tests the standalone project with Slate
0.1.22. Each archive includes static libraries, public headers, CMake package
exports, licenses and the producer's dependency and compiler information.

| Platform | Compiler | vcpkg triplet | Components |
| --- | --- | --- | --- |
| Windows x64 | LLVM-MinGW 20261020 | qigao-x64-windows-llvm-mingw | Core, OpenGL, Window, FontDiscovery |
| Linux x64 | Clang | x64-linux | Core, OpenGL, Window, FontDiscovery |
| Linux ARM64 | Clang | arm64-linux | Core, OpenGL, Window, FontDiscovery |
| macOS ARM64 | Apple Clang | arm64-osx | Core, OpenGL, FontDiscovery |

Every profile runs the selected native gCanvas and GraphLayout tests. Linux
also exercises OpenGL pixels with Xvfb and Mesa. The workflow extracts each
archive to a separate directory and links the existing gCanvas regressions
against its CMake exports.

Use the archive for your operating system, architecture and compiler ABI.
The released manifest records FreeType 2.13.3#0 and its installed vcpkg ABI.
Resolve FreeType and the platform font dependencies from a compatible SDK
dependency tree. OpenGL imports GLAD. Window also uses GLFW and the native
windowing libraries.

```cmake
find_package(gCanvas 0.0.1 EXACT CONFIG REQUIRED COMPONENTS FontDiscovery)
target_link_libraries(app PRIVATE gCanvas::FontDiscovery)
```

Set `gCanvas_DIR` to the extracted `lib/cmake/gCanvas` directory. The
FontDiscovery import resolves only the C11 font target and its dependencies.
Omit `COMPONENTS` to import all components for the selected profile.

## Publish the verified matrix

Dispatch the **gCanvas native SDK** workflow on the release commit. Supply its
successful run ID and exact commit to the publication script. Use an unused
output directory.

```powershell
gh workflow run native-sdk.yml --ref main
python gcanvas/sdk/release.py --repository qigao/gCanvas --head COMMIT --target COMMIT --run-id RUN_ID --version 0.0.1 --output build/sdk-publication
```

The script validates the workflow source, checks all four archives and
publishes the complete set with `gcanvas-sdk-manifest.json` and `SHA256SUMS`.
[Native SDK workflow](../../.github/workflows/native-sdk.yml)
