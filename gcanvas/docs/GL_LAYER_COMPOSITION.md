# GL/GLES full-target isolated Layer (P4c candidate)

Follow #412 and #414. #425 first implements begin/end in the existing GL/GLES
command stream; this increment adds bounded nesting and ordinary target resize.

* The parent is drawn in order; each group starts on an independently cleared
  RGBA8 + D24S8 target owned by the same Context. Child commands retain the
  normal straight-RGBA primitive/Material fragment ABI.
* Source alpha uses source-over and stores associated RGB. A fixed native
  composite samples the same physical texel, multiplies all four channels
  by group opacity exactly once and uses ONE / ONE_MINUS_SRC_ALPHA for RGB.
  Intermediate layer destinations always use source-over alpha; only the
  root uses its declared alpha mode. No scratch texture is exposed as Image.
* Save/restore scissor and convex stencil for the immediate parent at every
  depth. Each simultaneously live depth owns a distinct stencil attachment.
  Source clip is independent; composition respects the parent's clip.
* One full-extent target per maximum live depth, reused by sequential groups.
  Depth is bounded by both max_layer_depth (hard cap 16) and aggregate
  max_layer_pixels. Per-frame work/count limits remain independent.
  Retained nominal color/stencil payload is eight bytes per pixel across
  the pool. Driver storage and multi-Context aggregate are not claimed.
* Ordinary root extent changes are allowed only at a closed frame boundary.
  Before replacing a used pool at another extent, one GL completion fence
  is waited on with a one-second bound. On timeout/failure old targets and
  recorded commands are retained, parent pixels unchanged. After completion
  the old pool is released before new targets are allocated, avoiding
  simultaneous admitted generations. The composite program is retained.
  No per-pass or steady-state frame fence/wait. Borrowed premultiplied root
  FBO extent remains fixed by its separate host contract.
* All candidate targets are prepared before parent clear. Same-extent pool
  growth adopts only after all new targets and the program are ready.
  On allocation failure destroy candidates, preserve prior same-size pool
  and queued commands. No texture feedback or CPU pixel transfer in the
  production draw path.

Existing desktop GL / native GLES tests preserve prior single-group cases
and add nested translucent overlap, three clip domains, restored siblings,
nested stencil, depth/pixel/work budget rejection, and an ordinary borrowed
root resize after submission without prior test readback. Test readback
after new extent verifies no stale pixels and new geometry. Vulkan remains
explicitly unsupported. Require exact-head CI.

Remaining: subextent layer targets, asynchronous resize retirement policy,
device/context loss, Vulkan pipeline/target variants and leases, actual
FlexUI RenderPlan binding and transactional resource admission, multipass
filters, backdrop, damage, measured memory/time and physical GPU evidence.
No claim of completed M0 or FlexUI capability.
