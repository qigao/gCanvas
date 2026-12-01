# Borrowed transparent capture target (P4a candidate)

Ordinary host-managed gCanvas preserves RGB blending with additive destination
alpha. Its framebuffer is not an isolated compositing layer. The GL/GLES
external context can now explicitly select `TargetAlphaMode::PremultipliedSourceOver`
on a borrowed fixed-size, single-sample, linear normalized RGBA8 FBO with stencil.
The host binds the same FBO for read and draw and owns its immutable attachments,
lifetime, extent, completion and GL state restoration. This is not a new
resource registry or a gCanvas-owned target pool.

Inputs (colors, textures and shader results) remain straight RGBA. Capture uses
RGB factors SRC_ALPHA / ONE_MINUS_SRC_ALPHA and alpha factors ONE /
ONE_MINUS_SRC_ALPHA. Clear color is associated once, so zero-alpha clears
produce zero RGB, including empty captures. The ordinary canvas retains its
existing additive alpha and does not implicitly select capture mode. Premultiplied
capture pixels must not be fed to the ordinary straight-alpha image path.

The existing GPU smoke exercises solid + ordinary image drawing (Material
when enabled), overlap alpha 192 vs legacy 255, zero-alpha RGB, empty capture
after clipping, and rejection of a different framebuffer. Actual GL/GLES
qualification is required on this exact HEAD. The tests use a host-owned FBO,
not a screenshot or CPU-only probe.

Not delivered: owning Layer, same-Context subtree recording, texture lease,
premultiplied sampling/composite, group opacity, Vulkan capture, filter graph,
backdrop, damage, budget and device loss. No FlexUI capability is advertised.
Follow #412 and #414; M0 remains open.
