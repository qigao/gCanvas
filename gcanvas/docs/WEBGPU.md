# gCanvas in the browser

The WebGPU backend builds gCanvas as WebAssembly with Emscripten and its
Emdawnwebgpu port. Build with Emscripten 4.0.23, Python 3, and Ninja on the
PATH. Activate the SDK so that `EMSDK` points to its root.

```sh
slate exec build-webgpu
```

Open `build/webgpu/webgpu_demo.html` directly in a WebGPU-enabled browser.
The default HTML embeds its JavaScript and WebAssembly. For separate assets,
build with `slate exec build-webgpu -- --split` and serve the output directory.

```sh
python -m http.server 8000 --bind 127.0.0.1 --directory build/webgpu
```

Open `http://127.0.0.1:8000/webgpu_demo.html` and use HTTPS when hosting
outside localhost. The build uses the FreeType port and looks for the stb
headers in `build/vcpkg_installed/*/include`. To use headers from another
installation, run
`slate exec build-webgpu -- --stb-include PATH`. The build also accepts
`--emsdk PATH` and `--build-dir PATH`.

For an application build, include `gcanvas/include` and compile with
`--use-port=emdawnwebgpu -fwasm-exceptions`. Link
`build/webgpu/libgcanvas_webgpu.a` with those flags and `-sUSE_FREETYPE=1`.

Request a WebGPU adapter and device asynchronously, then call
[`gcanvas::webgpu::create_context`](../include/gcanvas/backends/webgpu.hpp)
with those handles and the HTML canvas selector. Record ordinary gCanvas
drawing calls, call `draw_frame()`, and close the frame with `present_frame()`
in a browser animation callback. The canvas backing size is the physical
render extent. Use `resize_context()` to change that size and `set_metrics()`
to map logical coordinates to device pixels. The [demo](../examples/webgpu_demo.cpp)
shows the full setup.

The browser backend supports shape fills and strokes, prepared and immediate
paths, gradients, image patterns, text, images, clipping, and basic shadows
and blur. Use `begin_layer(opacity)` and `end_layer()` for nested isolated
opacity groups. Each group starts transparent with its own clip. The parent
clip applies at composition and resumes afterward. The layer budgets in
`ResourceLimits` control depth, retained pixels, and per-frame work.

Browser presentation uses premultiplied source-over alpha by default.
For pixel readback, call `gcanvas::webgpu::read_pixels_async(context, completion)`
between `draw_frame()` and `present_frame()` in the same browser callback.
The completion receives tightly packed, premultiplied RGBA8 in top-to-bottom
row order. One transfer can be pending per context.

Build the browser pixel tests with `slate exec build-webgpu -- --test`, then
open `build/webgpu/webgpu_layer_test.html`. The page reports its test result
below the canvas.

Layer filters, the custom shader runtime, synchronous readback, and eroded or
inset shadows for paths, text, and images are outside this backend's current
coverage.
