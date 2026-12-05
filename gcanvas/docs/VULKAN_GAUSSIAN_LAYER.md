# Vulkan associated Gaussian layer — P4f.4 candidate

Extends the existing begin_gaussian_layer API to managed linear
RGBA8/BGRA8 and premultiplied external Vulkan targets, using the same
trusted offline Gaussian5 asset and validated associated-alpha ABI as
GL/GLES. One immutable asset identity per Context. Ordinary Image shader
registry remains straight-alpha and rejects filter assets.

The existing layer boundary records filter intent. On close, transition
completed child color to sampled-read, render horizontal into the current
frame slot's private scratch with blend/stencil disabled, transition
scratch to sampled-read, render vertical back into the now-unneeded child,
then transition child to sampled-read for the original parent composite.
CLEAR render passes and read/write dependencies explicitly order
attachment reuse. Parent color STORE/LOAD and immediate-parent clip replay
stay unchanged; group opacity is applied only at composite. No attachment
is sampled by the pass writing it, no CPU readback or per-pass submission.

The existing renderer quad instance, index buffer, shader vertex ABI,
pipeline layout, and aligned material buffer are reused. Two immutable
axis blocks and a private material descriptor set are prepared before
submission. The associated filter pipeline disables blending, is not
registered as an ordinary Image, and is retired with render-pass resources.
Each completed frame slot owns a scratch target/descriptor, conservatively
reserving one scratch per managed slot plus retained depth targets.
Count two extra full-target work units per filtered layer. Existing frame
fences/host completion and swapchain recreation protect lifetime.

Existing native Vulkan fixture adds a complete 32x32 external RGBA8
independent quantized H/V oracle, half-alpha overlap, boundary extension,
parent scissor and sibling, nested and empty scratch reuse, and negative
profile/pixel/work admission. Existing managed window fixture checks
physical impulse pixels, multiple submissions without intermediate
readback, and repeats after swapchain resize. Require actual exact-head
Vulkan CI and validation, no local native build or GPU run claimed.

Fixed radius-two/sigma-one physical-pixel filter only. General pass graph,
variable radius, bounded subextents, FlexUI native blur property, damage,
backdrop, device loss and physical GPU timing remain open. No additional
CI workflow or executable.
