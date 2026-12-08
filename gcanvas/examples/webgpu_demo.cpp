#include "gcanvas/backends/webgpu.hpp"

#include <emscripten.h>
#include <emscripten/html5.h>

#include <exception>
#include <string>
#include <string_view>
#include <utility>

namespace
{
void set_status(const char *state, const char *message)
{
    EM_ASM(
        {
            const status = document.getElementById('status');
            status.dataset.state = UTF8ToString($0);
            status.textContent = UTF8ToString($1);
        },
        state, message);
}

void report_error(wgpu::StringView message)
{
    const std::string text{std::string_view(message)};
    set_status("error", text.c_str());
}

bool render(double, void *user_data)
{
    std::unique_ptr<gcanvas::Context> canvas(static_cast<gcanvas::Context *>(user_data));
    try
    {
        using gcanvas::color;
        canvas->set_clear_color(color(15, 23, 42));
        canvas->set_fill_color(color(30, 41, 59));
        canvas->fill_rounded_rect(20, 20, 600, 280, 20);
        canvas->set_fill_color(color(226, 232, 240));
        canvas->set_font_size(32);
        canvas->draw_text(46, 40, "gCanvas / WebGPU");

        gcanvas::Path ring;
        ring.ellipse(122, 178, 69, 69).ellipse(122, 178, 32, 32);
        canvas->fill_path(
            ring, gcanvas::Paint::linear_gradient(
                      53, 109, 191, 247, {{0, color(34, 211, 238)}, {1, color(99, 102, 241)}}));

        canvas->set_stroke_color(color(147, 197, 253));
        canvas->set_line_width(4);
        canvas->stroke_rounded_rect(224, 110, 132, 136, 18);
        canvas->set_rect_mask(238, 126, 104, 104);
        canvas->begin_layer(0.86f);
        canvas->set_fill_color(color(59, 130, 246));
        canvas->fill_circle(255, 168, 49);
        canvas->set_fill_color(color(45, 212, 191));
        canvas->fill_circle(317, 188, 49);
        canvas->end_layer();
        canvas->remove_rect_mask();

        constexpr unsigned char tiles[]{
            249, 115, 22,  255, 251, 191, 36,  255, 253, 224, 71,  255,
            190, 24,  93,  255, 236, 72,  153, 255, 244, 114, 182, 255,
            126, 34,  206, 255, 168, 85,  247, 255, 196, 181, 253, 255,
        };
        auto &image =
            canvas->create_image(3, 3, 4, tiles, sizeof(tiles), {false, gcanvas::NEAREST});
        canvas->set_fill_color(color(255, 255, 255));
        canvas->draw_rounded_image(392, 110, 190, 136, image, 18);
        canvas->draw_frame();
        canvas->present_frame();
        set_status("ready", "Rendered with WebGPU");
        // Keep the configured canvas alive after its one-shot animation callback.
        static std::unique_ptr<gcanvas::Context> rendered_canvas;
        rendered_canvas = std::move(canvas);
    }
    catch (const std::exception &error)
    {
        set_status("error", error.what());
    }
    return false;
}
} // namespace

int main()
{
    if (!EM_ASM_INT({ return Boolean(navigator.gpu); }))
    {
        if (EM_ASM_INT({ return window.isSecureContext; }))
            set_status("error", "WebGPU is unavailable in this browser session.");
        else
            set_status("error",
                       "WebGPU needs a secure context. Open this page on localhost or HTTPS.");
        return 0;
    }
    const auto instance = wgpu::CreateInstance();
    instance.RequestAdapter(
        nullptr, wgpu::CallbackMode::AllowSpontaneous,
        [instance](wgpu::RequestAdapterStatus status, wgpu::Adapter adapter,
                   wgpu::StringView message) {
            if (status != wgpu::RequestAdapterStatus::Success)
            {
                const std::string_view detail = message;
                if (detail.empty())
                    set_status("error", "The browser could not find a WebGPU adapter.");
                else
                    report_error(message);
                return;
            }
            wgpu::DeviceDescriptor descriptor{};
            descriptor.SetUncapturedErrorCallback(
                [](const wgpu::Device &, wgpu::ErrorType, wgpu::StringView error) {
                    report_error(error);
                });
            adapter.RequestDevice(
                &descriptor, wgpu::CallbackMode::AllowSpontaneous,
                [instance, adapter](wgpu::RequestDeviceStatus device_status, wgpu::Device device,
                                    wgpu::StringView error) {
                    if (device_status != wgpu::RequestDeviceStatus::Success)
                    {
                        const std::string_view detail = error;
                        if (detail.empty())
                            set_status("error", "The browser could not create a WebGPU device.");
                        else
                            report_error(error);
                        return;
                    }
                    try
                    {
                        auto canvas = gcanvas::webgpu::create_context(
                            {instance, adapter, device, "#canvas", {640, 320}});
                        if (emscripten_request_animation_frame(render, canvas.get()) > 0)
                            canvas.release();
                        else
                            set_status("error", "Could not schedule the WebGPU demo frame");
                    }
                    catch (const std::exception &exception)
                    {
                        set_status("error", exception.what());
                    }
                });
        });
}
