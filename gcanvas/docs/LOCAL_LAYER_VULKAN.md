# P4i.3c — explicit Vulkan local effect targets

Advances #412 M0/M1 / #407 / #17 on #454 exact all-green HEAD
`a3d2c635279ad82647988aacc592b085cd56e60c`.

Use the same Context::begin_local_effect_layer API, physical source/output
contract and validated common allocation as GL/GLES. Vulkan advertises it
only for the existing admitted layer target profile. One nonempty top-level
local scope per frame; no nested/sibling local/full scope or custom image
Material in the capture. No fallback. Root draws retain the normal contract.

Capture uses the original root NDC/physical extent translated by the tile
origin in the viewport, with each source scissor intersected with the
required capture and converted to local coordinates. Convex and path stencil
operate in the local attachment; explicit stencil clear rectangles use its
actual extent. The parent clip is reconstructed only on root resume. The
private filter quad is excluded from ordinary capture and root draw sequence
ranges. It covers the local viewport with UV [0,1]; the separate root
composite quad covers only the requested output and interpolates its
corresponding tile UVs, independent of logical DPI.

Each fragment pass begins a local extent CLEAR pass, writes only its
planned region, and uses its own CMeta-packed texel step and normalized
weights. Existing shader-read image barriers and in-order replacement
writes remain. The final associated composite applies opacity once.
The existing root render pass, image layout/present transition and parent
clip/stencil restoration remain intact.

Each frame slot records actual retained extent, depth, scratch and whether
it is a local pool. Only after the existing managed fence or host completion
may the selected slot's old extent be destroyed; allocate the new extent
after retirement, without destroying resources held by other slots. Reserve
the projected pool for every slot, and for other slots at least their actual
retained pixels (whichever is larger). Full-frame admission retains prior
charges on same-extent pools; mixed extents can conservatively reject.
Local work includes replacement clears as in GL/GLES. Report nominal
retained local pixels across slots. Check physical device image/framebuffer
and translated viewport bounds before allocation. No per-pass wait,
additional resource registry or driver allocation measurement.

The existing external Vulkan capture fixture now runs the same independent
full/local whole-frame RGBA regression as GL/GLES: clip restoration,
halo-only output, shifted origins and true edges, exact 336 nominal retained
pixels/7224 work, one-below rejection, and empty/nested/sibling rejection.
Managed windows cycle differently sized/translated local targets across
both frame slots without intermediate readback, compare the final entire
frame with the full-target baseline, check aggregate retained pixels and
repeat after actual resize. No new CI/executable. Require exact-head GPU
validation; no local native GPU pass or performance claim.

Android local lifecycle, generalized multiple/nested local scopes,
FlexUI conservative source-bound extraction and local selection, arbitrary
coordinate-sensitive Materials, backdrop and damage remain open.
