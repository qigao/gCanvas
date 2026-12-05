# P4i.3a — physical local layer region planning

Advances #412 M0/M1 / #407 / #17 on #451 HEAD
`6b3f34ef6f0e16f5317b183e6601c9a69fc332cc`. Five native workflows
passed; Android runtime #355 was blocked before APK/native execution by
Maven Central HTTP 429. Retried failed job without changing source or CI.

The existing Effect Pass IR defines ordered fragment dependencies and
conservative physical support (2 for Gaussian5, 8 for Gaussian17). This
increment introduces one CPU spatial lowering for that IR. All rectangles
are top-left-origin half-open physical-pixel surface coordinates, clipped
to the true surface. Inputs are a conservative post-transform source
support bound (including any raster coverage, text/image/shadow/nested
effect support) and a requested output bound, e.g. final parent clip or
damage tile. The source bound must never be inferred from layout bounds
alone. Arbitrary clip coverage remains part of the actual paint/composite.

Forward: support[0] = source intersect surface. Each H/V pass expands only
its corresponding axis by its full admitted sample support, clamped to
surface. Backward: intersect requested output with terminal support;
each input = directional expansion of required output intersect previous
support. Store required input, entire physical sample footprint, output,
and the common allocation bounding union of all required regions. The
capture and composite rectangles are independent. A parent clip cannot
truncate a source that contributes blur outside its own bound. Empty
contribution needs no target. The local executor must zero-initialize
the entire reused tile for every replacement pass, write only its required
output region, sample transparent zero outside the tile and preserve the
global surface boundary. Source capture, stencil/clip, physical-to-local
viewport/UV mapping and final composite need separate native qualification.

Checked half-open arithmetic and pixel/work multiplication reject overflow
without publishing a candidate. Estimate one common tile, optional scratch,
and conservative full-tile work charge (no discounts for sparse writes).
Scope pixels are nominal and NOT total live/candidate/cache/in-flight peak.
Both real native begin-layer paths now use the same checked full-surface
budget arithmetic for retained depth, scratch, frame slots and accumulated
work; the production full-surface charges and error classes are unchanged.

Extend existing gcanvas_contract with exact bounds, edge/empty/invalid
and overflow cases, exact full-frame admission, and independent CPU
quantized RGBA full-surface versus independently allocated local tiles for
all 31 bounded stage sequences and four clipped source bounds. No new
workflow or executable. No native local GPU allocation, source-bound
extraction, coordinate conversion from logical/DPI, backdrop, actual
partial rendering, or speedup claimed. The next slice must execute this
plan on a real GL/GLES target, then Vulkan, compare native full/local pixels,
and account retained/candidate/in-flight allocations before enabling it
in FlexUI. Do not expose a local capability or reduce actual GPU budget
based on a CPU-only region estimate.

P4i.3b implements the first explicit GL/GLES local profile. The conservative
local work estimate now adds one full-tile clear for each replacement pass
in addition to the existing IR charge. Full-frame work remains unchanged.
See [LOCAL_LAYER_GL.md](LOCAL_LAYER_GL.md).
