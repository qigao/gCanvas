# P4h.1 — bounded variable Gaussian asset and host kernel

Follow #412 / #414 and #17; keep the same associated-alpha profile and
immutable ShaderAsset model. Gaussian5 remains byte-identical and continues
to be the only admitted runtime layer filter in this slice.

## First slice

- Gaussian17 is a distinct offline source/asset/schema. Radius is an integer
  0..8 physical pixels and sigma is a finite double in [0.25, 8] physical
  pixels. Radius 0 yields identity; invalid inputs leave the output unchanged.
  Host computes normalized symmetric weights in double, then narrows to float.
- Pass parameters are texel_step, center_weight, weights_1_4 and weights_5_8.
  Generated CMeta layout and final backend reflection must agree; only the
  ordinary existing packing function is used.
- Use the same nearest physical-center, linear associated RGBA and
  transparent-zero replacement semantics. No edge renormalization.
  The shader always issues 17 samples; charge the full worst-case work and
  radius-eight halo even when some weights are zero. Future specialization
  requires its own admission/evidence.
- No runtime compiler, generated binary fabrication, new executable,
  new workflow, implicit fallback, or change to primitive blur.
- The Slate compiler and shader model tests validate three emitted target payloads,
  identity, packing, normalization, bounded inputs, unchanged output on
  rejection and equivalence of the radius-2/sigma-1 weights to Gaussian5.
  Actual GPU pixels and runtime admission are not claimed here.

## Next increments

1. Embed verified offline artifacts only after exact-head compiler CI;
   generalize existing layer filter admission to explicit immutable typed
   parameters and account for fixed worst-case taps, H/V scratch and work.
2. Qualify GL/GLES and Vulkan on independent quantized RGBA8 oracles for
   different radii and sigmas, transparent edges, nested layers, budget
   rejection, retained generations and actual Android Surface replacement.
3. Expose a native typed subtree blur property in logical pixels with explicit
   DPI conversion, state admission and Toad mutation; preserve existing
   fail-fast behavior. Prove live editor on GL and Vulkan.
4. Reuse #17's pass graph and #407's damage/Surface model for bounded local
   extents, halos and lifetime aliasing. Backdrop is a separate paint-order
   input, not an alias for source blur. Full-frame/partial/tile oracles and
   #159 resource completion must precede capability claims.

No #412 M0–M3 closure; no claim of variable blur runtime support, physical
GPU speedup, or full effect-graph execution.

## P4h.2a candidate: explicit-asset GL/GLES execution

The existing Context overload admits the exact Gaussian17 semantic field
IDs/types/48-byte target ABI, validates physical radius/sigma, packs both
axes at enqueue with the canonical asset descriptor, and keeps immutable
per-group parameter snapshots. The existing GL/GLES H/V replacement passes
and associated parent composite are reused. Each group reserves 37
full-target pixel work units (two 17-sample reads plus writes and one
composite), one shared scratch and existing retained layer depth. Gaussian5
retains its original three-unit budget. This conservative accounting can
reject a full-HD default-budget group; no automatic downsampling.

The existing GL program uses the admitted reflected block size, one pinned
asset identity per Context, and the existing material UBO. Thus Gaussian5
and Gaussian17 cannot yet be mixed in one Context; no identity switch or
fallback is introduced. The Vulkan variable overload explicitly rejects.

Compiler-enabled existing capture fixture loads the actual offline output
via ShaderAsset, checks two disjoint physical impulses at different
radius/sigma in one frame (including transparent boundary), independent
RGBA8 H/V quantization, identity next frame, empty scratch reuse and strict
worst-case work rejection. The compiler-free GLES/Android builds still
exercise the original Gaussian5; new variable-effect pixels on those targets
and Vulkan need the verified embedded asset/runtime follow-up. No new CI
or executable; no local full build or GPU test claimed.

Reference qualified source: #440 `a8087a4a67ebef96254da8646188b46e1f72ed2b`;
GUI #143 artifact 15266236550, Gaussian17 build key
`d0a2858126fa4b3ebaae8de36b3fbafa06d349fa56c24a02934e197374e9eb13`.
All six artifact lengths/SHA256 and canonical provenance verified from the
actual ZIP; target layouts are 48 bytes, offsets 0/8/16/32. No generated
payload committed in this slice.

## P4h.2b candidate: Vulkan explicit-asset execution

Vulkan accepts the same exact Gaussian17 schema and physical domains as
GL/GLES. Enqueue snapshots normalized weights per filtered group; the
boundary indexes that snapshot. Before acquiring/recording the frame,
pack physical H/V axis steps and weights using the canonical CMeta record,
append two aligned 16- or 48-byte blocks per filter to the existing material
UBO arena, and bind each boundary's dynamic offsets. The completed frame
slot owns the bytes until its existing fence/host completion. Scratch,
render-pass dependencies, parent composite and one immutable filter asset
per Context are unchanged. Gaussian17 charges 37 work units; Gaussian5
keeps three. No per-pass wait, extra shader registry or fallback.

Existing compiler-enabled capture fixtures share the independent two-kernel
full-frame oracle (including boundary, work rejection, identity and empty
reuse). The managed Vulkan smoke also exercises five submissions without
intermediate readback, followed by a variable impulse, on a separate Context
and again after native resize. Exact-head CI with Vulkan validation is
required. No local full build or GPU success claimed. Compiler-free embedded
asset distribution, mixed filter identity support and FlexUI remain open.

## P4h.2c.1 candidate: bounded mixed filter identities

GL/GLES and Vulkan now keep exactly two private program slots for the two
validated semantic ABIs, each pinned to its first successfully admitted
immutable asset identity. No identity replacement, eviction, arbitrary
third profile, runtime compiler, new public registry, or parameter-keyed
pipeline variant is introduced. Recorded parameters select the program
slot; Vulkan prepares all referenced pipelines and exact 16/48-byte UBO
descriptor ranges before submission, accounting for both descriptor sets.
Existing scratch and parent ordering are shared; Vulkan render-pass resource
retirement destroys both pipelines and preserves asset identity across
resize. Work charges remain 3/37 per group, without discounts.

The existing compiler-enabled GL/Vulkan independent pixel oracle adds
mixed siblings and nested variable-identity/fixed convolution, including
late first use of a second pipeline in an already allocated context.
Managed Vulkan cycles both ABI slots across frames and repeats after
resize. No local GPU test claimed. Embedded distribution and actual
compiler-free variable-pixel validation remain a separate increment.

## P4h.2c.2 candidate: verified compiler-free distribution

Embed Gaussian17 from the successful #440 GUI #143 compiler artifact
(15266236550, exact source `a8087a4a67ebef96254da8646188b46e1f72ed2b`).
Generation `d0a2858126fa4b3ebaae8de36b3fbafa06d349fa56c24a02934e197374e9eb13`;
all six payload lengths and SHA-256 values plus canonical provenance
were independently verified. Generated include Git blob
`3b42c0b22f996cd9cdbb405dea53ec659ab7d0bf` matches the exact local bytes.
The existing regeneration/check path verifies both Gaussian assets;
the runtime model compares identity, all three target payloads and
binding fingerprints with actual fresh compiler output, and rejects both
filter profiles from the ordinary image registry.

GPU fixtures now execute the variable and mixed filter cases whenever
ShaderRuntime is enabled, even without the offline compiler. The existing
Android lifecycle app verifies the fixed impulse and a mixed two-kernel
32x32 pixel region before/after actual Surface replacement, with different
variable weights on the same Context. Its explicitly configured 128 Mi
work-pixel test limit permits the full-surface mixed frame; production
limits remain unchanged. No new CI/executable, no runtime shader compiler
or fallback. Require exact-head CI and parent mixed-identity qualification.
FlexUI native variable properties and local extent optimization remain open.

In the standalone repository, use the shader compiler preset for artifact
verification and the shader runtime presets for embedded assets. On Linux,
restore the shader SDK and the vcpkg `shader` feature. Run GLES pixel coverage
with `slate test --preset shader-gles --label opengles`. Add the vcpkg `vulkan`
feature for `slate test --preset shader-vulkan --label gcanvas`, which covers
desktop OpenGL and Vulkan. Runtime GPU tests do not depend on Slang.

Local effects require the embedded Gaussian asset identities because tile
planning depends on their sampling footprints. Vulkan charges one additional
destination clear per filter pass for both full-frame and local effects.
A full-frame Gaussian5 layer costs 5 work units per pixel and Gaussian17
costs 39. OpenGL and GLES full-frame layers cost 3 and 37, respectively.
