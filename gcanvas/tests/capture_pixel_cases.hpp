#ifndef GCANVAS_TEST_CAPTURE_PIXEL_CASES_HPP
#define GCANVAS_TEST_CAPTURE_PIXEL_CASES_HPP

#include "tinytest.hpp"

// Include after the actual GL or GLES declarations.
#include "gcanvas/context.hpp"
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
#include <gcanvas/shader_assets.hpp>
#include "variable_gaussian_cases.hpp"
#endif

namespace gcanvas::test
{
inline constexpr int capture_extent = 32;
struct CaptureExtent
{
    int width = capture_extent, height = capture_extent;
};

inline void capture_framebuffer_size(void* state, int* width, int* height)
{
    const auto& extent = *static_cast<CaptureExtent*>(state);
    *width = extent.width;
    *height = extent.height;
}

struct CaptureFramebuffer
{
    GLint previous_draw = 0, previous_read = 0;
    GLint viewport[4]{};
    GLuint framebuffer = 0, texture = 0, stencil = 0;

    CaptureFramebuffer()
    {
        glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &previous_draw);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_read);
        glGetIntegerv(GL_VIEWPORT, viewport);
    }
    CaptureFramebuffer(const CaptureFramebuffer&) = delete;
    ~CaptureFramebuffer()
    {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, previous_draw);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, previous_read);
        glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
        glDeleteFramebuffers(1, &framebuffer);
        glDeleteRenderbuffers(1, &stencil);
        glDeleteTextures(1, &texture);
    }
    void initialize(int width = capture_extent, int height = capture_extent)
    {
        glGenFramebuffers(1, &framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height,
                     0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        glGenRenderbuffers(1, &stencil);
        glBindRenderbuffer(GL_RENDERBUFFER, stencil);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                                  GL_RENDERBUFFER, stencil);
        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
            check(false, "%s", (std::string("test capture FBO incomplete")).c_str());
    }
};

inline void expect_capture_pixel(const std::vector<std::uint8_t>& pixels, int x, int y,
                                 std::array<int, 4> expected,
                                 int width = capture_extent, int height = capture_extent)
{
    if (pixels.size() != static_cast<std::size_t>(width) * height * 4U ||
        x < 0 || x >= width || y < 0 || y >= height)
        check(false, "%s", (std::string("capture pixel readback extent mismatch")).c_str());
    const auto offset = static_cast<std::size_t>((height - 1 - y) * width + x) * 4U;
    for (std::size_t channel = 0; channel < expected.size(); ++channel)
        if (std::abs(static_cast<int>(pixels[offset + channel]) - expected[channel]) > 2)
            check(false, "%s", (std::string("capture pixel mismatch at " + std::to_string(x) + "," +
                                     std::to_string(y) + " channel " + std::to_string(channel) +
                                     ": " + std::to_string(pixels[offset + channel]) + " != " +
                                     std::to_string(expected[channel]))).c_str());
}

#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
inline void verify_gaussian_layer_pixels(Context& canvas)
{
    const auto& asset = shader::gaussian5_asset();
    bool wrong_profile = false;
    try { canvas.begin_gaussian_layer(1.0f, shader::color_matrix_asset()); }
    catch (const std::invalid_argument&) { wrong_profile = true; }
    if (!wrong_profile) check(false, "%s", (std::string("ordinary image shader accepted as Gaussian layer")).c_str());

    // The independent oracle explicitly quantizes each RGBA8 pass and
    // computes weights from sigma=1, rather than reusing shader constants.
    using Pixel = std::array<int, 4>;
    using Frame = std::array<Pixel, capture_extent * capture_extent>;
    Frame source{}, horizontal{}, vertical{};
    std::array<double, 5> weights{};
    double total = 0;
    for (int k = -2; k <= 2; ++k)
        total += weights[k + 2] = std::exp(-0.5 * k * k);
    for (auto& weight : weights) weight /= total;
    for (int y = 0; y < capture_extent; ++y)
        for (int x = 0; x < capture_extent; ++x)
        {
            const bool red = x < 18 && y >= 4 && y < 20;
            const bool blue = x >= 10 && x < 26 && y >= 4 && y < 20;
            source[y * capture_extent + x] = blue
                ? (red ? Pixel{64, 0, 128, 192} : Pixel{0, 0, 128, 128})
                : (red ? Pixel{128, 0, 0, 128} : Pixel{});
        }
    const auto filter = [&](const Frame& input, Frame& output, bool x_axis) {
        for (int y = 0; y < capture_extent; ++y)
            for (int x = 0; x < capture_extent; ++x)
                for (int c = 0; c < 4; ++c)
                {
                    double value = 0.0;
                    for (int k = -2; k <= 2; ++k)
                    {
                        const int sx = x + (x_axis ? k : 0), sy = y + (x_axis ? 0 : k);
                        if (sx >= 0 && sx < capture_extent && sy >= 0 && sy < capture_extent)
                            value += weights[k + 2] * input[sy * capture_extent + sx][c];
                    }
                    output[y * capture_extent + x][c] = static_cast<int>(std::lround(value));
                }
    };
    filter(source, horizontal, true);
    filter(horizontal, vertical, false);

    canvas.set_clear_color(color(0, 0, 0, 0));
    canvas.set_rect_mask(0, 0, 25, 24);
    canvas.begin_gaussian_layer(0.5f, asset);
    canvas.set_fill_color(color(255, 0, 0, 128));
    canvas.fill_rect(0, 4, 18, 16);
    canvas.set_fill_color(color(0, 0, 255, 128));
    canvas.fill_rect(10, 4, 16, 16);
    canvas.end_layer();
    canvas.set_fill_color(color(0, 255, 0, 255));
    canvas.fill_rect(10, 10, 2, 2);
    canvas.remove_rect_mask();
    canvas.draw_frame();
    auto pixels = canvas.read_pixels();
    canvas.present_frame();
    for (int y = 0; y < capture_extent; ++y)
        for (int x = 0; x < capture_extent; ++x)
        {
            Pixel expected{};
            if (x < 25 && y < 24)
                for (int c = 0; c < 4; ++c)
                    expected[c] = static_cast<int>(std::lround(vertical[y * capture_extent + x][c] * 0.5));
            if (x >= 10 && x < 12 && y >= 10 && y < 12)
                expected = {0, 255, 0, 255};
            expect_capture_pixel(pixels, x, y, expected);
        }

    // Reuse within a nested ordinary group, then an empty filtered sibling:
    // old color cannot leak through a scratch texture or a stale clip.
    canvas.begin_layer(0.5f);
    canvas.begin_gaussian_layer(1.0f, asset);
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(4, 4, 12, 12);
    canvas.end_layer();
    canvas.end_layer();
    canvas.begin_gaussian_layer(1.0f, asset);
    canvas.end_layer();
    canvas.draw_frame();
    pixels = canvas.read_pixels();
    canvas.present_frame();
    expect_capture_pixel(pixels, 10, 10, {128, 128, 128, 128});
    expect_capture_pixel(pixels, 25, 25, {0, 0, 0, 0});
}

template<class Factory>
void verify_variable_gaussian_pixels(Factory create)
{
    const auto& asset = shader::gaussian17_asset();
    CaptureExtent extent;
    ResourceLimits limits;
    limits.max_layer_work_pixels = 74U * capture_extent * capture_extent;
    auto canvas = create(TargetAlphaMode::PremultipliedSourceOver, extent, limits);
    const auto render = [&] {
        canvas->draw_frame();
        auto pixels = canvas->read_pixels();
        canvas->present_frame();
        return pixels;
    };
    const auto expect = [](const auto& pixels, int x, int y, std::array<int, 4> expected) {
        expect_capture_pixel(pixels, x, y, expected);
    };
    verify_variable_gaussian_frames(*canvas, asset, render, expect);
    canvas.reset();
    limits.max_layer_depth = 1U;
    limits.max_layer_pixels = 2U * capture_extent * capture_extent;
    limits.max_layer_work_pixels = 73U * capture_extent * capture_extent;
    canvas = create(TargetAlphaMode::PremultipliedSourceOver, extent, limits);
    verify_effect_chain_frames(*canvas, render, expect);
}

template<class Factory>
void verify_local_effect_pixels(Factory create)
{
    CaptureExtent extent;
    std::unique_ptr<Context> canvas;
    verify_local_effect_frames(
        [&](ResourceLimits limits) -> Context& {
            canvas = create(TargetAlphaMode::PremultipliedSourceOver, extent, limits);
            return *canvas;
        },
        [&] { canvas.reset(); },
        [](Context& context) {
            context.draw_frame();
            auto pixels = context.read_pixels();
            context.present_frame();
            GLint viewport[4]{};
            glGetIntegerv(GL_VIEWPORT, viewport);
            if (viewport[0] != 0 || viewport[1] != 0 ||
                viewport[2] != capture_extent || viewport[3] != capture_extent)
                check(false, "%s", (std::string("Local effect did not restore root viewport")).c_str());
            return pixels;
        }, true);
    std::cout << "GL/GLES local effect-chain full-frame RGBA / halo / clip / budget PASS\n";
}

template<class Factory>
void verify_gaussian_budgets(Factory create)
{
    const auto& asset = shader::gaussian5_asset();
    for (int kind = 0; kind < 2; ++kind)
    {
        CaptureExtent extent;
        ResourceLimits limits;
        limits.max_layer_pixels = (kind == 0 ? 1U : 3U) * capture_extent * capture_extent;
        limits.max_layer_work_pixels = (kind == 1 ? 2U : 4U) * capture_extent * capture_extent;
        auto canvas = create(TargetAlphaMode::PremultipliedSourceOver, extent, limits);
        bool rejected = false;
        try { canvas->begin_gaussian_layer(1.0f, asset); }
        catch (const std::length_error&) { rejected = true; }
        if (!rejected) check(false, "%s", (std::string("Gaussian scratch/work budget not enforced")).c_str());
        // Rejection must not publish a partial scope.
        canvas->set_clear_color(color(0,0,0,0));
        canvas->begin_layer(1.0f);
        canvas->set_fill_color(color(255,0,0,255));
        canvas->fill_rect(2,2,8,8);
        canvas->end_layer();
        canvas->draw_frame();
        const auto pixels = canvas->read_pixels();
        canvas->present_frame();
        expect_capture_pixel(pixels,5,5,{255,0,0,255});
    }
}
#endif

// Actual same-context layer draws: the two half-alpha children are captured
// first, then the group is multiplied by 0.5 exactly once. No CPU copy is
// involved except the final test oracle readback.
inline void verify_group_pixels(Context& canvas, bool capture)
{
    canvas.remove_rect_mask();
    canvas.set_clear_color(color(0, 0, 0, 0));
    canvas.set_fill_color(color(0, 255, 0, 128));
    canvas.fill_rect(0, 0, 8, 20);

    canvas.set_rect_mask(0, 0, 27, 22);
    canvas.begin_layer(0.5f);
    canvas.set_rect_mask(0, 0, 30, 18);
    canvas.set_fill_color(color(255, 0, 0, 128));
    canvas.fill_rect(2, 2, 18, 18);
    const unsigned char blue[] = {0, 0, 255, 128};
    auto& image = canvas.create_image(1, 1, 4, blue, sizeof(blue));
    canvas.draw_image(12, 2, 18, 18, image);
    canvas.end_layer();

    // Parent clip still applies to following content.
    canvas.set_fill_color(color(255, 255, 0, 255));
    canvas.fill_rect(14, 10, 4, 4);
    canvas.fill_rect(28, 4, 3, 3);
    canvas.remove_rect_mask();

    // Reuse the same texture after its prior composite, with a new clear.
    canvas.begin_layer(0.25f);
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(2, 24, 6, 6);
    canvas.end_layer();
    canvas.begin_layer(1.0f);
    canvas.end_layer();

    canvas.draw_frame();
    auto pixels = canvas.read_pixels();
    canvas.present_frame();
    expect_capture_pixel(pixels, 5, 8, {64, 96, 0, capture ? 160 : 192});
    expect_capture_pixel(pixels, 10, 8, {64, 0, 0, 64});
    expect_capture_pixel(pixels, 15, 8, {32, 0, 64, 96});
    expect_capture_pixel(pixels, 25, 8, {0, 0, 64, 64});
    expect_capture_pixel(pixels, 28, 5, {0, 0, 0, 0});
    expect_capture_pixel(pixels, 15, 19, {0, 0, 0, 0});
    expect_capture_pixel(pixels, 15, 11, {255, 255, 0, 255});
    expect_capture_pixel(pixels, 5, 26, {64, 64, 64, 64});

    // Parent stencil clip and the layer's own stencil clip have separate
    // attachments. Restore the parent clip both for composition and siblings.
    canvas.set_clear_color(color(0, 0, 0, 0));
    canvas.set_convex_mask({vec2(2, 2), vec2(30, 2), vec2(2, 30)});
    canvas.begin_layer(0.5f);
    canvas.set_convex_mask({vec2(2, 2), vec2(30, 2), vec2(30, 30)});
    canvas.set_fill_color(color(255, 0, 255, 255));
    canvas.fill_rect(0, 0, 32, 32);
    canvas.end_layer();
    canvas.set_fill_color(color(0, 255, 0, 255));
    canvas.fill_rect(24, 24, 5, 5);
    canvas.remove_rect_mask();
    canvas.draw_frame();
    pixels = canvas.read_pixels();
    canvas.present_frame();
    expect_capture_pixel(pixels, 15, 5, {128, 0, 128, 128});
    expect_capture_pixel(pixels, 5, 20, {0, 0, 0, 0});
    expect_capture_pixel(pixels, 26, 26, {0, 0, 0, 0});

    bool bad_opacity = false;
    try { canvas.begin_layer(-0.1f); }
    catch (const std::invalid_argument&) { bad_opacity = true; }
    if (!bad_opacity)
        check(false, "%s", (std::string("invalid layer opacity accepted")).c_str());
    bool unmatched_end = false;
    try { canvas.end_layer(); }
    catch (const std::logic_error&) { unmatched_end = true; }
    if (!unmatched_end)
        check(false, "%s", (std::string("unmatched layer end accepted")).c_str());

    canvas.set_clear_color(color(0, 0, 0, 0));
    canvas.begin_layer(0.0f);
    bool unbalanced = false;
    try { canvas.draw_frame(); }
    catch (const std::logic_error&) { unbalanced = true; }
    if (!unbalanced)
        check(false, "%s", (std::string("unbalanced layer scope accepted")).c_str());
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(0, 0, 32, 32);
    canvas.end_layer();
    canvas.draw_frame();
    pixels = canvas.read_pixels();
    canvas.present_frame();
    expect_capture_pixel(pixels, 15, 15, {0, 0, 0, 0});
}

// Independently computed nested source-over: red at 0.5 under opaque blue
// in an inner 0.5 group, then outer 0.5 => (32,0,64,96) in overlap.
inline void verify_nested_pixels(Context& canvas)
{
    canvas.set_clear_color(color(0, 0, 0, 0));
    canvas.set_rect_mask(0, 0, 28, 28);
    canvas.begin_layer(0.5f);
    canvas.set_fill_color(color(255, 0, 0, 128));
    canvas.fill_rect(2, 2, 18, 18);
    canvas.set_rect_mask(0, 0, 24, 20);
    canvas.begin_layer(0.5f);
    bool depth_rejected = false;
    try { canvas.begin_layer(0.5f); }
    catch (const std::length_error&) { depth_rejected = true; }
    if (!depth_rejected)
        check(false, "%s", (std::string("layer depth limit not enforced")).c_str());
    canvas.set_rect_mask(0, 0, 30, 14);
    canvas.set_fill_color(color(0, 0, 255, 255));
    canvas.fill_rect(12, 2, 18, 18);
    canvas.end_layer();

    canvas.set_fill_color(color(0, 255, 0, 255));
    canvas.fill_rect(22, 15, 6, 4);
    canvas.remove_rect_mask();
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(29, 2, 2, 4);
    canvas.end_layer();
    canvas.remove_rect_mask();
    canvas.draw_frame();
    auto pixels = canvas.read_pixels();
    canvas.present_frame();
    expect_capture_pixel(pixels, 5, 8, {64, 0, 0, 64});
    expect_capture_pixel(pixels, 15, 8, {32, 0, 64, 96});
    expect_capture_pixel(pixels, 22, 8, {0, 0, 64, 64});
    expect_capture_pixel(pixels, 25, 8, {0, 0, 0, 0});
    expect_capture_pixel(pixels, 15, 16, {64, 0, 0, 64});
    expect_capture_pixel(pixels, 23, 16, {0, 128, 0, 128});
    expect_capture_pixel(pixels, 26, 16, {0, 0, 0, 0});
    expect_capture_pixel(pixels, 30, 3, {0, 0, 0, 0});

    // Distinct stencil attachments at every depth, including a convex outer
    // clip that must survive an inner convex clip and subsequent sibling.
    canvas.set_convex_mask({vec2(2,2), vec2(30,2), vec2(2,30)});
    canvas.begin_layer(1.0f);
    canvas.set_convex_mask({vec2(2,2), vec2(30,2), vec2(30,30)});
    canvas.begin_layer(0.5f);
    canvas.set_rect_mask(0, 0, 32, 16);
    canvas.set_fill_color(color(255, 0, 255, 255));
    canvas.fill_rect(0, 0, 32, 32);
    canvas.end_layer();
    canvas.set_fill_color(color(0, 255, 0, 255));
    canvas.fill_rect(4, 18, 4, 4);
    canvas.end_layer();
    canvas.remove_rect_mask();
    canvas.draw_frame();
    pixels = canvas.read_pixels();
    canvas.present_frame();
    expect_capture_pixel(pixels, 15, 5, {128, 0, 128, 128});
    expect_capture_pixel(pixels, 5, 20, {0, 0, 0, 0});
    expect_capture_pixel(pixels, 25, 20, {0, 0, 0, 0});
}

inline void verify_layer_resize(Context& canvas, CaptureExtent& extent)
{
    // Submit old targets, deliberately without readback or a CPU completion wait.
    canvas.set_clear_color(color(0, 0, 0, 0));
    canvas.begin_layer(1.0f);
    canvas.begin_layer(1.0f);
    canvas.set_fill_color(color(255, 0, 0, 255));
    canvas.fill_rect(0, 0, 32, 32);
    canvas.end_layer();
    canvas.end_layer();
    canvas.draw_frame();
    canvas.present_frame();

    CaptureFramebuffer resized;
    extent = {48, 24};
    resized.initialize(extent.width, extent.height);
    canvas.resize_context(extent.width, extent.height);
    canvas.set_metrics(CanvasMetrics{extent.width, extent.height});
    canvas.begin_layer(0.5f);
    canvas.begin_layer(0.5f);
    canvas.set_fill_color(color(0, 0, 255, 255));
    canvas.fill_rect(34, 4, 12, 16);
    canvas.end_layer();
    canvas.end_layer();
    canvas.draw_frame();
    auto pixels = canvas.read_pixels();
    canvas.present_frame();
    expect_capture_pixel(pixels, 40, 10, {0, 0, 64, 64}, 48, 24);
    expect_capture_pixel(pixels, 5, 5, {0, 0, 0, 0}, 48, 24);

    // Restore the host's original extent before releasing this borrowed FBO.
    extent = {capture_extent, capture_extent};
}

template<class Factory>
void verify_layer_budgets(Factory create)
{
    CaptureExtent extent;
    ResourceLimits limits;
    limits.max_layer_depth = 4;
    limits.max_layer_pixels = 2U * capture_extent * capture_extent;
    limits.max_layer_work_pixels = 3U * capture_extent * capture_extent;
    limits.max_layers_per_frame = 8;
    auto canvas = create(TargetAlphaMode::CanvasAdditive, extent, limits);
    canvas->set_clear_color(color(0, 0, 0, 0));
    canvas->begin_layer(1.0f);
    canvas->begin_layer(1.0f);
    bool aggregate_rejected = false;
    try { canvas->begin_layer(1.0f); }
    catch (const std::length_error&) { aggregate_rejected = true; }
    if (!aggregate_rejected)
        check(false, "%s", (std::string("aggregate layer pixel budget not enforced")).c_str());
    canvas->set_fill_color(color(255, 0, 0, 255));
    canvas->fill_rect(2, 2, 8, 8);
    canvas->end_layer();
    canvas->end_layer();
    canvas->begin_layer(1.0f);
    canvas->end_layer();
    bool work_rejected = false;
    try { canvas->begin_layer(1.0f); }
    catch (const std::length_error&) { work_rejected = true; }
    if (!work_rejected)
        check(false, "%s", (std::string("layer work budget not enforced")).c_str());
    canvas->draw_frame();
    auto pixels = canvas->read_pixels();
    canvas->present_frame();
    expect_capture_pixel(pixels, 5, 5, {255, 0, 0, 255});
    expect_capture_pixel(pixels, 20, 20, {0, 0, 0, 0});
}

// The actual backend draws a straight-alpha solid followed by an ordinary
// image (Material path when enabled). Expectations are independent RGBA8 values.
template<class Factory>
void verify_capture_pixels(Factory create)
{
    CaptureFramebuffer target;
    target.initialize();
    for (const auto mode : {TargetAlphaMode::PremultipliedSourceOver,
                            TargetAlphaMode::CanvasAdditive})
    {
        CaptureExtent extent;
        ResourceLimits limits;
        limits.max_layer_depth = 2;
        auto canvas = create(mode, extent, limits);
        const bool capture = mode == TargetAlphaMode::PremultipliedSourceOver;
        canvas->set_clear_color(capture ? color(23, 45, 67, 0) : color(0, 0, 0, 0));
        canvas->set_fill_color(color(255, 0, 0, 128));
        canvas->fill_rect(2, 2, 18, 18);
        const unsigned char blue[] = {0, 0, 255, 128};
        auto& image = canvas->create_image(1, 1, 4, blue, sizeof(blue));
        canvas->draw_image(12, 2, 18, 18, image);
        canvas->draw_frame();
        auto pixels = canvas->read_pixels();
        canvas->present_frame();
        expect_capture_pixel(pixels, 5, 8, {128, 0, 0, 128});
        expect_capture_pixel(pixels, 15, 8, {64, 0, 128, capture ? 192 : 255});
        expect_capture_pixel(pixels, 25, 8, {0, 0, 128, 128});
        expect_capture_pixel(pixels, 1, 25, {0, 0, 0, 0});
        verify_group_pixels(*canvas, capture);
        verify_nested_pixels(*canvas);
#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
        verify_gaussian_layer_pixels(*canvas);
#endif
        if (capture)
        {
            // Verify distinct images and reusing an earlier image across sampler batches.
            constexpr int image_count = 21;
            Image* first = nullptr;
            canvas->set_clear_color(color(0, 0, 0, 0));
            for (int i = 0; i < image_count; ++i)
            {
                const unsigned char rgba[] = {static_cast<unsigned char>(i * 11), 70, 150, 255};
                auto& tile = canvas->create_image(1, 1, 4, rgba, sizeof(rgba));
                if (i == 0)
                    first = &tile;
                canvas->draw_image((i % 7) * 4, (i / 7) * 4, 4, 4, tile);
            }
            canvas->draw_image(0, 12, 4, 4, *first);
            canvas->draw_frame();
            pixels = canvas->read_pixels();
            canvas->present_frame();
            for (int i = 0; i < image_count; ++i)
                expect_capture_pixel(pixels, (i % 7) * 4 + 2, (i / 7) * 4 + 2,
                                     {i * 11, 70, 150, 255});
            expect_capture_pixel(pixels, 2, 14, {0, 70, 150, 255});

            // A previous scissor must not restrict the next transparent clear.
            canvas->set_rect_mask(2, 2, 8, 8);
            canvas->fill_rect(2, 2, 8, 8);
            canvas->draw_frame();
            canvas->present_frame();
            canvas->set_clear_color(color(200, 100, 50, 128));
            canvas->draw_frame();
            pixels = canvas->read_pixels();
            canvas->present_frame();
            expect_capture_pixel(pixels, 5, 5, {100, 50, 25, 128});
            expect_capture_pixel(pixels, 25, 25, {100, 50, 25, 128});

            // The borrowed FBO cannot silently become the native surface.
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            bool rejected = false;
            try { canvas->draw_frame(); }
            catch (const std::logic_error&) { rejected = true; }
            glBindFramebuffer(GL_FRAMEBUFFER, target.framebuffer);
            if (!rejected)
                check(false, "%s", (std::string("capture accepted a changed framebuffer")).c_str());
        }
        else
            verify_layer_resize(*canvas, extent);
    }
    verify_layer_budgets(create);
#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
    verify_gaussian_budgets(create);
    verify_variable_gaussian_pixels(create);
    verify_local_effect_pixels(create);
#endif
}
} // namespace gcanvas::test

#endif
