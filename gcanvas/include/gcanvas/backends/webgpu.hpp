#ifndef GCANVAS_BACKENDS_WEBGPU_HPP
#define GCANVAS_BACKENDS_WEBGPU_HPP

#include "gcanvas/context.hpp"

#include <webgpu/webgpu_cpp.h>

namespace gcanvas::webgpu
{
struct CreateInfo
{
    wgpu::Instance instance;
    wgpu::Adapter adapter;
    wgpu::Device device;
    const char *canvas_selector = "#canvas";
    CanvasMetrics metrics;
    ResourceLimits resource_limits;
    TargetAlphaMode target_alpha = TargetAlphaMode::PremultipliedSourceOver;
};

// Browser-only. Supply an adapter and device after their asynchronous requests complete.
// The canvas backing size establishes the physical extent. resize_context() changes it.
// draw_frame() submits to the canvas and present_frame() closes the frame. The browser
// presents on its own schedule. Synchronous read_pixels() is unavailable.
GCANVAS_API std::unique_ptr<Context> create_context(const CreateInfo &create_info);

struct PixelReadback
{
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels; // tightly packed premultiplied RGBA8, top row first
    std::string error;
};

// Call between draw_frame() and present_frame() in the same browser callback.
// One readback may be in flight per context. The completion owns its result and does
// not need the context to stay alive; an asynchronous failure is reported in error.
GCANVAS_API void read_pixels_async(Context &context, std::function<void(PixelReadback)> completion);
} // namespace gcanvas::webgpu

#endif
