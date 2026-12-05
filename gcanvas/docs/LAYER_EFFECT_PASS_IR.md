# P4i.1 — ordered typed layer fragment-pass IR

Advances #412 M1 / #17 effect dependencies on #448 qualified HEAD
`0d03a1d0455907619325696c076290b8acc867c6`.

The existing Context layer capture / final associated composite form the
envelope. Inside it, the private LayerEffectPlan describes a bounded ordered
chain of fragment passes: admitted semantic ABI, read attachment, replacement
write attachment, H/V axis, immutable parameter slot. Source is the captured
associated Layer; Scratch is initially undefined. Each read must consume the
current value, each write must be disjoint, pairs use the same ABI, the final
value returns to Layer. Transparent-zero sampling and linear-component
associated RGBA remain properties of the existing validated layer profile.
No new public shader/asset registry, format, arbitrary graph, fallback or
runtime compiler is added.

The same CPU validator calculates worst-case full-target work, scratch count
and conservative input support in physical X/Y pixels. A fixed pair retains
its historical charge of 3 total work units, a variable pair 37. A mixed
two-stage *plan* is 39 (one final composite, two fixed writes and 36 variable
read/write units), halo 10 on both axes, one scratch. Halo counts the full
sampling support even for zero variable weights. Plan capacity is eight
fragment passes; malformed/over-capacity plans are rejected without
publishing output cost. This is a linear two-attachment lowering, not an
arbitrary DAG compiler. Full-target execution still uses one stage per public
layer call; the planner's larger capacity is only CPU validated in this slice.

GL/GLES and Vulkan now record the same admitted plan, select existing pinned
ABI program slots rather than infer identity from UBO size, prepare programs
from pass references, and execute ordered read/write/parameter slot records.
Vulkan uses its existing slot-owned UBO offsets and sample-ready dependency
after every replacement pass; parent STORE/LOAD, stencil/clip and frame
completion remain unchanged. Both backend adapters use shared exact ABI
admission against the verified ShaderAsset and target CMeta layout.
The existing production GPU path still binds two blocks per filter; future
multi-stage submission must extend per-stage snapshots and storage before
exposing a chain API. No change to FlexUI budgets, quality or the full-frame
resource envelope. Halo metadata does not yet change extents or damage.

Extend the existing native gcanvas_contract test with empty, fixed, variable,
mixed, max-capacity and invalid pass/feedback/parameter/cost cases. Existing
real GL/GLES/Vulkan/Android/FlexUI screenshot gates now execute the shared IR.
No new executable/workflow; exact-head native CI required. No local full GPU
build/result claimed. P4i.2 will admit actual multi-stage chains and distinct
stage parameters; P4i.3 local extent/halo, P4j backdrop and P4k damage remain.
