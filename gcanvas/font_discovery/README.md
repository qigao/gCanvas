# Native installed-font discovery

`gCanvas::FontDiscovery` is an explicitly selected C11 static SDK component independent of renderers, GLFW and terminal code. Native family selection adapts ClearTTY commit `7318a47a2868fc2afcb478a97f713a79f4a21126` (Apache-2.0; retained license). One common physical selector verifies SFNT/TTC bytes through FreeType. Linux uses Fontconfig, macOS CoreText and Windows GDI. No synthetic style, family substitution or named-instance collection indices. Android is outside this desktop component.

Build the `gcanvas_font_discovery` Slate target and include `<gcanvas/font_discovery.h>`. Linux requires native Fontconfig development headers and libraries. The caller's allocator owns bytes and bounded FT scratch. Pass the returned collection index to the font constructor, which owns variation coordinates and rendering. Explicit file and legacy terminal decoding remain separate. The parent repository's native SDK matrix packages this target alongside Core/OpenGL/Window on Windows x64, Linux x64/arm64 and macOS arm64.

For an installed CMake package from the parent repository, select the font service component.

```cmake
find_package(gCanvas 0.8.0 EXACT CONFIG REQUIRED COMPONENTS FontDiscovery)
target_link_libraries(your_target PRIVATE gCanvas::FontDiscovery)
```

This imports only the font-service export and required font dependencies; no graphics or terminal dependency is introduced.

Build and run the font service test from the standalone repository root.

```sh
slate build --preset release --target gcanvas_font_discovery
slate test --preset release --filter gcanvas_font_discovery
```
