# P4i.2 — ordered multi-stage native layer effects

Advances #412 M1 / #17 / #414 on #449 exact all-green HEAD
`1813f2e5dda927db67276ac7386c5971e949f5dc`.

Context::begin_effect_layer(opacity, stages, count) admits 1..4 ordered
separable stages (8 fragment passes), followed by the existing end_layer.
LayerEffectStage selects the existing Gaussian5 or Gaussian17 semantic ABI,
a verified ShaderAsset, and for Gaussian17 physical radius/sigma. Fixed
Gaussian5 requires placeholder radius 0 and sigma 1. Stage memory is borrowed
only through the call. One immutable identity per ABI remains pinned by
Context ownership; validate the entire chain and candidate identities before
publishing a command or pinning an asset. Existing single-stage APIs lower
to the same path. Unsupported contexts report max_effect_stages=0 and reject.

Capture once, execute H/V for each stage in listed order, and composite once
with the requested opacity and original parent clip. Each ordered pass uses
its own immutable parameter slot, correct 16/48-byte CMeta block, and
disjoint read/replacement write attachment. GL/GLES snapshot packed blocks
at enqueue; Vulkan copies each stage's normalized weights at enqueue and
packs actual physical texel steps into aligned dynamic UBO blocks in the
completed frame slot before command recording. No per-pass fence or CPU
readback. Reuse one scratch, two bounded ABI program slots, existing
render-pass dependencies, and frame-slot completion/retirement. No new
shader registry, arbitrary DAG, compute, blend/profile fallback or asset ABI.

The existing full-target budget counts one composite plus all pass work.
Two Gaussian17 stages cost 73 units, Gaussian5 followed by Gaussian17
costs 39, and a four-stage chain is limited by the same full-target work and
retained-pixel budgets. No discounts for zero weights and no production
budget increase. Halo metadata remains conservative and does not yet change
the full-target allocation, clipping or damage.

Existing compiler-free GLES and desktop GL/Vulkan capture fixtures use a
depth-one, two-target, 73-unit context; reject malformed chains and budget
overruns; mutate caller stage memory after enqueue; compare every pixel
against an independent per-axis quantized RGBA reference with once-only
opacity, including distinct variable stages in both orders and maximum
pass count. Verify exact retained layer/scratch counts. Managed Vulkan
cycles mixed chains without intermediate readback and checks slot reuse
and resize. Existing Android lifecycle adds mixed-chain RGB comparison on
initial/replacement Surface using the existing explicit test work budget.
No new executable/workflow, no full native or GPU run claimed locally.
Require exact-head CI. FlexUI multi-effect authoring, local extents/halo,
backdrop, DAG/generalized pass profiles and damage remain open.

P4i.3a adds the CPU spatial lowering and shared checked full-frame budget
arithmetic; see [LOCAL_LAYER_REGION_PLAN.md](LOCAL_LAYER_REGION_PLAN.md).
It does not yet change native target allocation or expose local rendering.
