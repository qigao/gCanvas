# Vulkan Layer P4d.4: managed window and external targets

Extends P4d.3 to ordinary managed Vulkan windows with linear RGBA8/BGRA8
swapchain format. Explicit premultiplied external targets remain supported
with their existing single-slot host completion contract. Shader/Material
must be enabled. Additive external and sRGB formats still reject Layer.

* The existing draw sequence records bounded ordered begin/end boundaries
  and immediate parent clips. CLEAR isolates a child; LOAD resumes the parent.
  Every live depth has a private color/stencil image, framebuffer and
  immutable texture descriptor in the current frame slot.
* Managed windows use the existing two slots and their render fences.
  Prepare after the slot fence, before acquiring a swapchain image. The
  aggregate retained pixel budget conservatively reserves depth * extent *
  slot count; work/count are per frame. Pool growth does not touch the
  other in-flight slot. Existing swapchain recreation completes device use,
  retires both pools and pipeline variants, then recreates compatible passes.
  Resize with a recorded layer frame explicitly rejects.
* All internal targets use source-over alpha; managed root preserves legacy
  additive alpha. The same primitive/path pipeline builder produces two
  destination policies, and the Material pipeline cache includes target
  alpha mode. Associated composite uses ONE/ONE_MINUS_SRC_ALPHA for RGB.
  The default-image fragment applies group opacity to RGBA once.
* Compatible CLEAR/LOAD passes keep the root in color-attachment layout until
  the final explicit transition to PRESENT. Child color writes become sampled
  reads; same-depth reuse is ordered before the next CLEAR. No new per-pass
  submission, per-layer CPU wait, readback or public Image.
* Existing native Vulkan GPU test runs actual managed window nested group
  pixels, path/Material and root/child alpha semantics, same-frame siblings,
  five submitted frames without intermediate readback, then tests again after
  actual resize. Existing external capture fixtures remain. No new workflow,
  executable, fallback or consumer test.

Require exact-head GPU validation. Remaining: bounded subextents, asynchronous
swapchain retirement beyond existing device-idle contract, device loss,
device-wide budget, FlexUI admission, multipass filters, backdrop and damage.
Driver allocation bytes and GPU time remain unmeasured.
