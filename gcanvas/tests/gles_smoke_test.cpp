#include "gcanvas/backends/opengles.hpp"
#include "material_pixel_cases.hpp"
#include "coverage_pixel_cases.hpp"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include "capture_pixel_cases.hpp"

#include <cstdint>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <vector>
#include "tinytest.hpp"

namespace
{
    constexpr int width = 32;
    constexpr int height = 32;

    struct HostState
    {
        EGLDisplay display = EGL_NO_DISPLAY;
        EGLSurface surface = EGL_NO_SURFACE;
        EGLContext context = EGL_NO_CONTEXT;
    };

    void make_current(void* user_data)
    {
        auto& host = *static_cast<HostState*>(user_data);
        if (eglMakeCurrent(host.display, host.surface, host.surface, host.context) != EGL_TRUE)
            check(false, "%s", (std::string("eglMakeCurrent failed")).c_str());
    }

    void swap_buffers(void* user_data)
    {
        auto& host = *static_cast<HostState*>(user_data);
        if (eglSwapBuffers(host.display, host.surface) != EGL_TRUE)
            check(false, "%s", (std::string("eglSwapBuffers failed")).c_str());
    }

    void set_swap_interval(void* user_data, int interval)
    {
        auto& host = *static_cast<HostState*>(user_data);
        if (eglSwapInterval(host.display, interval) != EGL_TRUE)
            check(false, "%s", (std::string("eglSwapInterval failed")).c_str());
    }

    void framebuffer_size(void*, int* out_width, int* out_height)
    {
        *out_width = width;
        *out_height = height;
    }

    void destroy_egl(HostState& host)
    {
        if (host.display == EGL_NO_DISPLAY)
            return;
        eglMakeCurrent(host.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (host.context != EGL_NO_CONTEXT)
            eglDestroyContext(host.display, host.context);
        if (host.surface != EGL_NO_SURFACE)
            eglDestroySurface(host.display, host.surface);
        eglTerminate(host.display);
        host = {};
    }
}

suite("gcanvas gles smoke") {
    it("renders through OpenGL ES") {

    HostState host{};
    host.display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (host.display == EGL_NO_DISPLAY)
    {
        std::cerr << "eglGetDisplay failed\n";
check(false, "unsatisfied scenario guard");
    }

    EGLint major = 0;
    EGLint minor = 0;
    if (eglInitialize(host.display, &major, &minor) != EGL_TRUE)
    {
        std::cerr << "eglInitialize failed\n";
        destroy_egl(host);
check(false, "unsatisfied scenario guard");
    }
    if (eglBindAPI(EGL_OPENGL_ES_API) != EGL_TRUE)
    {
        std::cerr << "eglBindAPI failed\n";
        destroy_egl(host);
check(false, "unsatisfied scenario guard");
    }

#if defined(EGL_OPENGL_ES3_BIT)
    constexpr EGLint es3_renderable_bit = EGL_OPENGL_ES3_BIT;
#else
    constexpr EGLint es3_renderable_bit = EGL_OPENGL_ES3_BIT_KHR;
#endif

    const EGLint config_attributes[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, es3_renderable_bit,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_STENCIL_SIZE, 8,
        EGL_SAMPLE_BUFFERS, 1,
        EGL_SAMPLES, 4,
        EGL_NONE,
    };

    EGLConfig config = nullptr;
    EGLint config_count = 0;
    if (eglChooseConfig(host.display, config_attributes, &config, 1, &config_count) != EGL_TRUE ||
        config_count != 1)
    {
        std::cerr << "no GLES3 RGBA8/stencil8 EGL config\n";
        destroy_egl(host);
check(false, "unsatisfied scenario guard");
    }

    const EGLint pbuffer_attributes[] = {
        EGL_WIDTH, width,
        EGL_HEIGHT, height,
        EGL_NONE,
    };
    host.surface = eglCreatePbufferSurface(host.display, config, pbuffer_attributes);
    if (host.surface == EGL_NO_SURFACE)
    {
        std::cerr << "eglCreatePbufferSurface failed\n";
        destroy_egl(host);
check(false, "unsatisfied scenario guard");
    }

    const EGLint context_attributes[] = {
        EGL_CONTEXT_CLIENT_VERSION, 3,
        EGL_NONE,
    };
    host.context =
        eglCreateContext(host.display, config, EGL_NO_CONTEXT, context_attributes);
    if (host.context == EGL_NO_CONTEXT)
    {
        std::cerr << "eglCreateContext GLES3 failed\n";
        destroy_egl(host);
check(false, "unsatisfied scenario guard");
    }

    try
    {
        make_current(&host);

        gcanvas::opengles::CreateInfo create_info{};
        create_info.metrics.width = width;
        create_info.metrics.height = height;
#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
        create_info.resource_limits.max_shaders = 5;
        create_info.resource_limits.max_materials = 6;
        create_info.resource_limits.max_material_draws = 32;
#endif
        create_info.host = {
            &host,
            make_current,
            swap_buffers,
            set_swap_interval,
            framebuffer_size,
        };

        std::unique_ptr<gcanvas::Context> canvas =
            gcanvas::opengles::create_context(create_info);
        if (!canvas || canvas->backend() != gcanvas::Backend::OpenGLES)
            check(false, "%s", (std::string("OpenGLES backend identity mismatch")).c_str());

        canvas->set_vsync(false);
        canvas->set_clear_color(gcanvas::color(0, 0, 0, 255));
        canvas->set_fill_color(gcanvas::color(255, 0, 0, 255));
        canvas->fill_rect(0.0f, 0.0f, static_cast<float>(width),
                          static_cast<float>(height));
        canvas->draw_frame();

        const std::vector<std::uint8_t> pixels = canvas->read_pixels();
        const std::size_t center =
            (static_cast<std::size_t>(height / 2) * width + width / 2) * 4U;
        if (pixels.size() != static_cast<std::size_t>(width * height * 4) ||
            pixels[center] < 200U || pixels[center + 1U] > 32U ||
            pixels[center + 2U] > 32U || pixels[center + 3U] < 200U)
            check(false, "%s", (std::string("OpenGLES pixel readback mismatch")).c_str());

        canvas->present_frame();
#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
        gcanvas::test::MaterialPixelCases material_cases(*canvas);
        material_cases.run();
        {
            auto foreign = gcanvas::opengles::create_context(create_info);
            material_cases.verify_foreign_context(*foreign);
        }
        material_cases.verify_after_resize();
        material_cases.verify_limits(create_info.resource_limits);
        std::cout << "GLES material pixel, ownership, cache and resource limits PASS\n";
#endif
        canvas.reset();
        {
            auto coverage = gcanvas::opengles::create_context(create_info);
            coverage->set_vsync(false);
            gcanvas::test::verify_r8_coverage_pixels(*coverage);
        }
        std::cout << "GLES R8 positioned coverage pixels PASS\n";
        gcanvas::test::verify_capture_pixels([&](gcanvas::TargetAlphaMode mode,
                                                 gcanvas::test::CaptureExtent& extent,
                                                 const gcanvas::ResourceLimits& limits) {
            auto info = create_info;
            info.metrics.width = extent.width;
            info.metrics.height = extent.height;
            info.resource_limits = limits;
            info.host = {&extent, nullptr, nullptr, nullptr,
                         gcanvas::test::capture_framebuffer_size};
            info.presentation = gcanvas::opengles::PresentationMode::External;
            info.target_alpha = mode;
            return gcanvas::opengles::create_context(info);
        });
        std::cout << "GLES borrowed FBO capture / legacy alpha pixels PASS\n";
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        destroy_egl(host);
check(false, "unsatisfied scenario guard");
    }

    destroy_egl(host);
    }
}
