# Repository Guidelines

## Project Structure

This repository brings together NanoGUI's former `shared/gcanvas/` and `shared/layout/` modules.

- `gcanvas/` is the 2D canvas library for OpenGL, OpenGL ES, and Vulkan. Within it, `include/gcanvas/` holds public headers, `src/` holds implementations, `shaders/` and `src/shaders/` hold shader assets, and `tests/` and `examples/` hold regressions and the showcase.
- `layout/` provides renderer-independent graph placement, routing, and optimization. Its public headers are in `include/graphlayout/`, with implementations in `src/`, tests in `tests/`, and benchmarks in `benchmarks/`.

## Build and Development

Manage both modules in a root `slate.json` with `"modules": ["gcanvas", "layout"]`. Define targets in each module's `module.json` and use module-local `include` entries for tests and examples. Use the `$slate` skill for manifest changes.

Run these from the root. Replace `PRESET` with a configured preset name.

- `slate build --preset PRESET` builds the selected configuration with Ninja.
- `slate run --preset PRESET --target gcanvas_showcase -- opengl` runs the showcase with a preset that enables desktop OpenGL and window support.
- `slate test --preset PRESET --list` lists registered tests. Drop `--list` to run them.

Build the standalone layout libraries with `slate build --preset layout`. The root `vcpkg.json` pins the canvas dependencies. CMake supports the additional canvas platforms and SDK builds. [gCanvas build instructions](gcanvas/README.md#build)

## Coding Style

Use C++17, four-space indentation, and snake_case for functions and filenames. Format canvas C++ with `gcanvas/.clang-format` (Microsoft style, 100 columns). Follow the same-line brace style in `layout/`.

## Testing

Extend the standalone test executables, following names such as `layered_test.cpp`. Cover deterministic geometry and invalid inputs for layout. Run contract and pixel checks on OpenGL and Vulkan for shared rendering changes.

## Commits and Pull Requests

Follow the short, imperative subjects in the NanoGUI history, such as `fix(graphlayout): retain small root discriminants` and `feat(gcanvas): connect native Cocoa marked-text sessions to Window`. In pull requests, identify affected modules, link related issues, and include test commands and results. Attach screenshots for visible rendering changes.
