# Repository Guidelines

## Project Structure

- `gcanvas/` implements OpenGL, OpenGL ES, and Vulkan, with MoltenVK on macOS. Public headers are in `include/gcanvas/`, implementations and shaders are in `src/` and `shaders/`, and tests and examples have their own directories.
- `layout/` provides renderer-independent graph placement, routing, and optimization. Its public headers are in `include/graphlayout/`, with implementations in `src/`, tests in `tests/`, and benchmarks in `benchmarks/`.
- `tools/gcanvas-shaderc/` contains the offline shader compiler and the `gcanvas_shader_assets` generation target. Slate registers it through `moduleFiles`.

## Build and Development

Manage both modules in a root `slate.json` with `"modules": ["gcanvas", "layout"]`. Define targets in each module's `module.json` and use module-local `include` entries for tests and examples. Use the `$slate` skill for manifest changes.

Use Slate and Ninja. For canvas builds, set the toolchain and vcpkg paths in `.env` using the example file. Restore the dependencies pinned in `vcpkg.json` with `slate exec restore-dependencies -- --triplet TRIPLET --host-triplet HOST_TRIPLET` using the target and host triplets. [Environment example](.env.example)

Run these from the root. Replace `PRESET` with a name from `slate.json`.

- `slate build --preset PRESET` builds the selected configuration with Ninja.
- `slate run --preset PRESET --target gcanvas_showcase -- opengl` runs the showcase with a preset that enables desktop OpenGL and window support.
- `slate test --preset PRESET --list` lists registered tests. Drop `--list` to run them.

Build the standalone layout libraries with `slate build --preset layout`. The native SDK workflow runs `slate install` to export the desktop libraries and tests the relocated SDK with Slate. Download the release archive for your platform and import each required `share/slate/<target>/pkg.json` in the consumer. [Native SDK workflow](.github/workflows/native-sdk.yml)

For the Android lifecycle app, set `ANDROID_NDK_TOOLCHAIN_DIR` and `ANDROID_NDK_HOME`, restore vcpkg dependencies for `x64-android` with the `shader` feature, and run `slate exec restore-shader-sdk -- --target android-x64`. Gradle uses the `android-lifecycle` Slate preset to install the JNI libraries before building the APK.

## Coding Style

Use C++17, four-space indentation, and snake_case for functions and filenames. Format canvas C++ with `gcanvas/.clang-format` (Microsoft style, 100 columns). Follow the same-line brace style in `layout/`.

## Testing

Extend the standalone test executables, following names such as `layered_test.cpp`. Cover deterministic geometry and invalid inputs for layout. Restore `--x-feature=vulkan` for renderer tests. Use `slate test --preset vulkan --label gcanvas` on Windows and Linux for the contract and both pixel suites. On macOS, install MoltenVK and run `slate test --preset vulkan --label vulkan`. Set `VK_DRIVER_FILES` to the MoltenVK driver manifest if needed.

## Commits and Pull Requests

Follow the short, imperative subjects in the NanoGUI history, such as `fix(graphlayout): retain small root discriminants` and `feat(gcanvas): connect native Cocoa marked-text sessions to Window`. In pull requests, identify affected modules, link related issues, and include test commands and results. Attach screenshots for visible rendering changes.
