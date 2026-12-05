# GL/GLES associated Gaussian layer — P4f.2 candidate

Use the existing validated offline ShaderAsset from gaussian5 (P4f.1).
`begin_gaussian_layer(opacity, asset)` records an ordinary isolated group
plus its filter intent. End executes H (source -> scratch) and V (scratch
-> source), with replacement writes on associated RGBA8 at physical pixel
centers, before the ordinary associated composite to the immediate parent.
Only the declared Gaussian5 axis-step ABI is admitted; caller supplies
trusted offline compiler output. The Context owns a copy and admits one
immutable content identity for its lifetime. The ordinary Image resource
registry remains separate and cannot consume the filter profile.

A single additional full-extent scratch (conservatively the same
RGBA8+D24S8 format as the layer targets) is reused by all filter scopes;
a filter's temporary pass is finished before any later scope reuses it.
Peak retained depth + scratch are counted, including unused retained
depth at the current size. Work units are one per ordinary layer plus
two per filtered layer. Prepare the filter program, parameter packing and
scratch before the parent clear. Reuse GL context ordering and existing
bounded resize retirement. Disable blending and all clips for the
replacement writes; restore the parent clip only at final composition.
No CPU readback, per-pass fence, runtime compiler or public texture.

Existing GL/GLES capture tests, when the pinned offline compiler asset is
built, use that actual manifest and all three verified payloads, then
compare every 32x32 pixel against an independently evaluated sigma=1
separable kernel with RGBA8 quantization at each pass. Cover associated
half-alpha overlap, transparent target boundary, final parent clip,
later sibling, nested group, empty reused scratch and scratch/work
budget rejection. The existing desktop GUI compiler-enabled build
activates this test. GLES compiler-disabled CI compiles the production
path but does not execute the new filter fixture; actual GLES and
Android filter pixel qualification awaits the offline asset embedding
step. Vulkan explicitly rejects the new API.

No claim of a complete graph executor, CSS/FlexUI blur, arbitrary radius,
subextent halo, backdrop, physical GPU performance, or #412 M1 completion.
No generated payload is hand-authored and no new workflow is introduced.

## P4f.3: compiler-free target distribution and qualification

The committed Gaussian5 asset is generated from the actual #435 GUI CI
artifact (run 46141634888, build key
`2e26b367189476e4af4fba009dd2ddbcef71d2ca52d32e7a56627f7febf2e353`).
All compiler artifact hashes and canonical provenance were checked before
embedding. The existing regeneration script verifies every generated
payload and contract, including the separate Gaussian5 include. The
built-in loader verifies the same asset at runtime; no target compiler.
Compiler/model tests compare embedded identity, layouts and payload bytes
against fresh compiler output. The existing GL/GLES capture fixture always
executes the Gaussian oracle whenever ShaderRuntime is enabled, including
compiler-free GLES CI. The real Android lifecycle APK checks a physical
pixel impulse over the complete 9x9 surrounding region before and after
Surface replacement. The explicit asset argument remains available.

OpenGL 4.1 needs a location-zero vertex output to match the offline
fragment's explicitly located input; ESSL300 uses named varying linkage.
The native driver binding check is retained. Exact-head CI is required;
no claim of physical-device performance or complete Vulkan filter support.
