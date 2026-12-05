# P4i.3b — real GL/GLES local effect target

Advances #412 M0/M1 / #407 / #17, based on #452 qualified HEAD
`e8e63b1fc290a3867abbf8c9cadd0432f0b03185`.

The first explicitly selected local profile is
Context::begin_local_effect_layer(opacity, stages, count, source, requested).
Both rectangles are physical root-surface half-open top-left coordinates.
Source must conservatively enclose all nonzero source paint after transforms
and raster coverage; requested is the wanted output, independent of parent
clip. The source capture is bounded by the backward dependency region.
Empty contributions reject explicitly in this increment. One top-level local
effect layer per frame; no nested/sibling/ordinary layer in that frame.
Ordinary root draws before and after the scope remain available.
Vulkan and other contexts explicitly reject, and capability is false.
No implicit substitution of full-target rendering.

GL/GLES allocate RGBA8 + D24S8 at the common region allocation size, plus
one same-sized scratch. Retain the existing pool at equal dimensions;
changing dimensions retires the old generation with existing completion
before allocating the replacement. The capture viewport is the original
root physical extent translated by the local tile origin, preserving existing
draw NDC coordinates. Capture scissor is permanently intersected with
source rect/convex clip changes and mask removal. Normal path stencil and
ordinary UV-based image rendering remain in the same path; custom image
Materials reject within this local scope because arbitrary fragments may
depend on window gl_FragCoord. Full target root draws keep their behavior.

Each offline filter pass uses exact local texture texel steps, full tile
clear to transparent zero before restricted output writes, and existing
ordered non-feedback attachment reads/writes. Final composite uses only
the planned output viewport and integer local-origin texelFetch; restores
parent clip/stencil, root viewport and existing associated-alpha blend.
Parent clip is never applied to capture or filter sampling. No runtime
shader compiler beyond existing GL program linking, new asset ABI or
per-pass CPU fence.

Admission counts actual retained tile/scratch pixels and conservative
full-tile work, including one additional tile clear per pass. Existing
full-frame admission is unchanged. LayerLimits reports nominal actual
retained local target pixels, not driver allocation size. No production
budget increase. The existing GL/GLES capture fixture compares entire
32x32 RGBA readback against full-target rendering with independent source
and parent rect/convex masks, halo-only output, subsequent root draws,
translated same-size pool, actual surface edge and extent retirement.
Two attachments at 14x12 are 336 nominal pixels vs 2048 full-target
pixels. A two-stage 39-unit IR plus four clear writes charges 43x168
work-pixels. Exact budget succeeds, one below rejects; nested/sibling,
empty and full-frame under the local budget reject.

Require native CI on actual GL/GLES; no local native GPU pass claimed.
Android runs the existing regression, not a new local Surface acceptance
fixture in this increment. No general layout source-bound inference,
nested local targets, arbitrary Material coordinates, Vulkan local target,
FlexUI exposure, backdrop, damage or measured acceleration claimed.

P4i.3c extends this same explicit one-scope profile to Vulkan, with
per-completed-slot extent retirement and the shared native full/local fixture.
See [LOCAL_LAYER_VULKAN.md](LOCAL_LAYER_VULKAN.md).
