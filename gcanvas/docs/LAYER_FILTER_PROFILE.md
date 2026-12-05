# Associated-alpha layer filter profile — P4f.1

The ordinary portable-fragment-v1 profile consumes and emits straight RGBA.
An already associated layer cannot use that ordinary Image blend pipeline.

The new portable-layer-filter-v1 uses the same pinned Slang compiler,
SPIR-V validation, GL410/ESSL300 lowering, flat CMeta block and sampled
image/sampler ABI. Its distinct binding fingerprint and contract declare
linear components, premultiplied input/output, transparent-zero sampling
and replacement writes. ShaderAsset validates the immutable artifacts;
the ordinary Image RuntimeResources registry explicitly rejects this
profile before realization. The contract is not proof of arbitrary shader
mathematics or resource footprint.

The first Slang source gaussian5 is one axis of a fixed discrete Gaussian,
sigma 1 physical pixel, radius 2, five normalized taps. Use pixel-center
UVs, nearest single-level sampling, texel_step=(1/W,0) or (0,1/H).
Transparent outside the full target; no boundary renormalization. Filter
all four associated channels. This is not the legacy primitive sampled
blur/shadow algorithm.

The existing gcanvas_shader_assets target builds the filter offline.
Compiler/model/runtime tests verify actual artifact hashes, relocation,
CMeta packing, profile distinction, contract rejection and ordinary Image
registry rejection. No fabricated generated binary is committed.

Next: qualify and embed actual compiler output, then privately execute
capture -> horizontal replacement into scratch -> vertical replacement into
the now-unneeded source -> associated composite once to parent. No pass
samples its own attachment; account for scratch and work before submission;
GPU ordering and existing completion protect lifetime. No per-pass CPU
fence, readback, runtime compilation or new effect registry. No actual
filter execution or FlexUI blur capability is claimed yet. General graph,
subextent halos, damage/backdrop and pixel/performance evidence remain open.
