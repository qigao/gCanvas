# Vulkan borrowed premultiplied capture (P4d.1 candidate)

The ordinary Vulkan canvas and Material pipeline preserve additive alpha.
A host-owned external target can now explicitly select the same
`TargetAlphaMode::PremultipliedSourceOver` as the GL/GLES borrowed capture.
The mode is immutable within a Context and applies to primitive, stencil
paint and regular/clipped Material pipelines. Incoming colors/images and
Slang fragment outputs remain straight RGBA; the target stores associated
RGB and source-over alpha. Clears associate RGB once, including empty frames.

The admitted profile is a host-guaranteed single-sample optimal-tiled
linear RGBA8/BGRA8 image with color-attachment usage. Explicit final
layout/stage/access must describe fragment sampling or transfer read.
Format features are checked; the host owns actual image creation,
usage, synchronization and lifetime. Existing one-slot external completion
rules and post-render image barrier remain in force. No present layout
or sRGB capture is silently substituted. No change to default callers.

The existing gcanvas_gpu_test Vulkan path creates a real borrowed image
on its native device and uses the production external renderer. It
compares exact pixels for solid+clipped ordinary image overlap, custom
Material, transparent and premultiplied empty clear, default additive
alpha, output layout and rejected sRGB/inconsistent output contract.
Final GPU-to-CPU copy is solely for the test oracle. Require actual
Vulkan validation/driver CI on exact source HEAD; no local run claimed.

This does not deliver Context::begin_layer/end_layer on Vulkan: those
remain explicitly unsupported. Next step is a bounded same-context
image pool and render-pass segmentation, LOAD/STORE preservation,
attachment-to-sampled-image barriers, separate associated composite
pipeline and per-frame descriptor/target lifetime. No FlexUI capability
or #412 M0 completion claimed.
