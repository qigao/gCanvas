#pragma once

#include "tinytest.hpp"

#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)

#include <gcanvas/context.hpp>
#include <gcanvas/shader_assets.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace gcanvas::test
{

// Shared by the existing desktop, EGL and Android GPU tests. The reference
// computes the documented color operation and straight-alpha composition;
// it does not inspect backend buffers, packing offsets or generated shader text.
class MaterialPixelCases final
{
public:
    explicit MaterialPixelCases(Context& canvas) : canvas_(canvas)
    {
        if (canvas.metrics().width < 32 || canvas.metrics().height < 32)
            check(false, "%s", (std::string("material pixel cases require a 32x32 logical canvas")).c_str());
        shader_ = &canvas_.create_shader(shader::color_matrix_asset());
        material_ = &canvas_.create_material(*shader_);
        image_ = &canvas_.create_image(2, 2, 4, source_.data(), source_.size(),
                                       ImageConfig{false, NEAREST});
    }

    void run()
    {
        begin(background_);
        canvas_.draw_image(2, 2, 12, 12, *image_);
        finish({{11, 11, source_pixel(3)}}, "ordinary default image material");
        const ShaderRuntimeStats before = canvas_.shader_runtime_stats();
        canvas_.create_shader(shader::color_matrix_asset());
        const ShaderRuntimeStats reused = canvas_.shader_runtime_stats();
        require(reused.programs_created == before.programs_created &&
                    reused.pipelines_created == before.pipelines_created &&
                    reused.cache_hits > before.cache_hits,
                "repeated Shader creation did not reuse the native cache");

        verify_snapshots();
        verify_crop_transform_and_tint();
        verify_native_quad_bounds();
        verify_clip_and_order();
        verify_distinct_images();

        const ShaderRuntimeStats after = canvas_.shader_runtime_stats();
        require(after.programs_created == reused.programs_created &&
                    after.pipelines_created == reused.pipelines_created &&
                    after.cache_hits >= reused.cache_hits,
                "parameter changes or ordinary image draws rebuilt native programs/pipelines");
    }

    void verify_after_resize()
    {
        const Params parameters = nonsymmetric();
        set(parameters);
        begin(background_);
        canvas_.draw_image(2.0f, 2.0f, 24.0f, 24.0f, *image_, *material_);
        finish({{8, 8, transformed(source_pixel(0), parameters, background_)},
                {20, 20, transformed(source_pixel(3), parameters, background_)}},
               "material after resize/surface replacement");
    }

    void verify_foreign_context(Context& foreign)
    {
        Shader& foreign_shader = foreign.create_shader(shader::color_matrix_asset());
        Material& foreign_material = foreign.create_material(foreign_shader);
        Image& foreign_image = foreign.create_image(
            2, 2, 4, source_.data(), source_.size(), ImageConfig{false, NEAREST});
        const auto before = canvas_.shader_runtime_stats();
        reject<std::invalid_argument>([&] { canvas_.create_material(foreign_shader); },
                                      "foreign Shader");
        reject<std::invalid_argument>([&] {
            canvas_.draw_image(2, 2, 12, 12, *image_, foreign_material);
        }, "foreign Material");
        reject<std::invalid_argument>([&] {
            canvas_.draw_image(2, 2, 12, 12, foreign_image, *material_);
        }, "foreign Image");
        const auto after = canvas_.shader_runtime_stats();
        require(after.shaders == before.shaders && after.materials == before.materials,
                "foreign resource rejection changed registry ownership");
    }

    void verify_limits(const ResourceLimits& limits)
    {
        while (canvas_.shader_runtime_stats().shaders < limits.max_shaders)
            canvas_.create_shader(shader::color_matrix_asset());
        reject<std::length_error>([&] {
            canvas_.create_shader(shader::color_matrix_asset());
        }, "Shader resource limit");

        while (canvas_.shader_runtime_stats().materials < limits.max_materials)
            canvas_.create_material(*shader_);
        reject<std::length_error>([&] { canvas_.create_material(*shader_); },
                                  "Material resource limit");

        set(Params{});
        for (std::size_t index = 0; index < limits.max_material_draws; ++index)
            canvas_.draw_image(2, 2, 4, 4, *image_, *material_);
        reject<std::length_error>([&] {
            canvas_.draw_image(2, 2, 4, 4, *image_, *material_);
        }, "queued material draw limit");

        // Use the production empty-framebuffer discard path so the boundary
        // check does not submit thousands of intentionally overlapping draws.
        const int width = canvas_.get_width();
        const int height = canvas_.get_height();
        canvas_.resize_context(0, 0);
        canvas_.draw_frame();
        canvas_.present_frame();
        canvas_.resize_context(width, height);
        verify_after_resize();
    }

private:
    using Params = generated::ColorMatrixParams;
    using Pixel = std::array<std::uint8_t, 4>;
    struct Sample
    {
        int x;
        int y;
        Pixel expected;
    };

    Context& canvas_;
    Shader* shader_ = nullptr;
    Material* material_ = nullptr;
    Image* image_ = nullptr;
    const Pixel background_{17, 29, 43, 255};
    const std::array<std::uint8_t, 16> source_{
        40, 100, 180, 128, 180, 60, 20, 192,
        15, 200, 80, 0, 220, 120, 60, 255};

    static void require(bool condition, const std::string& message)
    {
        if (!condition)
            check(false, "%s", (std::string("material GPU contract: " + message)).c_str());
    }

    template <typename Exception, typename Operation>
    static void reject(Operation&& operation, const char* label)
    {
        try
        {
            operation();
        }
        catch (const Exception&)
        {
            return;
        }
        check(false, "%s", (std::string(std::string("material GPU contract accepted ") + label)).c_str());
    }

    static color as_color(const Pixel& pixel)
    {
        return color(pixel[0], pixel[1], pixel[2], pixel[3]);
    }

    Pixel source_pixel(std::size_t index) const
    {
        const std::size_t offset = index * 4U;
        return {source_[offset], source_[offset + 1U], source_[offset + 2U],
                source_[offset + 3U]};
    }

    static Params nonsymmetric()
    {
        Params result{};
        const std::array<float, 16> matrix{
            0.10f, 0.70f, 0.20f, 0.00f,
            0.55f, 0.15f, 0.25f, 0.00f,
            0.35f, 0.10f, 0.45f, 0.00f,
            0.00f, 0.00f, 0.00f, 0.60f};
        std::copy(matrix.begin(), matrix.end(), result.matrix);
        result.bias[0] = 0.04f;
        result.bias[1] = 0.07f;
        result.bias[2] = 0.02f;
        result.bias[3] = 0.05f;
        return result;
    }

    static Params cycle_channels()
    {
        Params result{};
        std::fill(std::begin(result.matrix), std::end(result.matrix), 0.0f);
        result.matrix[2] = 1.0f;
        result.matrix[4] = 1.0f;
        result.matrix[9] = 1.0f;
        result.matrix[15] = 1.0f;
        result.bias[0] = 0.01f;
        result.bias[1] = 0.02f;
        result.bias[2] = 0.03f;
        return result;
    }

    static Params constant(const Pixel& value)
    {
        Params result{};
        std::fill(std::begin(result.matrix), std::end(result.matrix), 0.0f);
        for (std::size_t channel = 0; channel < 4U; ++channel)
            result.bias[channel] = static_cast<float>(value[channel]) / 255.0f;
        return result;
    }

    static Pixel transformed(const Pixel& input, const Params& parameters,
                             const Pixel& background)
    {
        std::array<double, 4> output{};
        for (std::size_t row = 0; row < 4U; ++row)
        {
            double value = parameters.bias[row];
            for (std::size_t column = 0; column < 4U; ++column)
                value += parameters.matrix[row * 4U + column] *
                         (static_cast<double>(input[column]) / 255.0);
            output[row] = std::clamp(value, 0.0, 1.0);
        }
        Pixel result{};
        for (std::size_t channel = 0; channel < 3U; ++channel)
            result[channel] = static_cast<std::uint8_t>(std::lround(
                output[channel] * output[3] * 255.0 +
                background[channel] * (1.0 - output[3])));
        result[3] = 255;
        return result;
    }

    void set(const Params& value)
    {
        material_->set_parameters(*generated::ColorMatrixParams_data(), &value, sizeof(value));
    }

    void begin(const Pixel& clear)
    {
        canvas_.remove_rect_mask();
        canvas_.set_clear_color(as_color(clear));
    }

    void finish(std::initializer_list<Sample> samples, const char* label,
                std::initializer_list<LayerPixelRect> coverage = {})
    {
        finish(std::vector<Sample>(samples), label, coverage);
    }

    void finish(const std::vector<Sample>& samples, const char* label,
                std::initializer_list<LayerPixelRect> coverage = {})
    {
        canvas_.remove_rect_mask();
        canvas_.draw_frame();
        const auto pixels = canvas_.read_pixels();
        canvas_.present_frame();
        const int width = canvas_.get_width();
        const int height = canvas_.get_height();
        require(pixels.size() == static_cast<std::size_t>(width) * height * 4U,
                std::string(label) + " readback size");
        if (coverage.size()!=0)
        {
            std::size_t visible=0;
            for (int y=0;y<height;++y)
                for (int x=0;x<width;++x)
                {
                    const int row=canvas_.backend()==Backend::Vulkan ? y : height-1-y;
                    const auto offset=(static_cast<std::size_t>(row)*width+x)*4U;
                    bool changed=false;
                    for (std::size_t c=0;c<4U;++c)
                        changed |= std::abs(static_cast<int>(pixels[offset+c])-background_[c])>8;
                    if (!changed) continue;
                    ++visible;
                    require(std::any_of(coverage.begin(),coverage.end(),[&](const LayerPixelRect& r) {
                        return x>=r.x0 && x<r.x1 && y>=r.y0 && y<r.y1;
                    }),std::string(label)+" escaped native quad bounds");
                }
            require(visible>0,std::string(label)+" has no visible coverage");
        }
        const auto& metrics = canvas_.metrics();
        for (const Sample& sample : samples)
        {
            const int x = static_cast<int>(std::lround(
                (sample.x + metrics.offset_x) * metrics.scale_x * metrics.dpi_scale));
            const int logical_y = static_cast<int>(std::lround(
                (sample.y + metrics.offset_y) * metrics.scale_y * metrics.dpi_scale));
            const int y = canvas_.backend() == Backend::Vulkan
                ? logical_y : height - 1 - logical_y;
            require(x >= 0 && x < width && y >= 0 && y < height,
                    std::string(label) + " sample bounds");
            const std::size_t offset =
                (static_cast<std::size_t>(y) * width + x) * 4U;
            constexpr int tolerance = 8;
            for (std::size_t channel = 0; channel < 4U; ++channel)
            {
                const int actual = pixels[offset + channel];
                const int expected = sample.expected[channel];
                require(std::abs(actual - expected) <= tolerance,
                    std::string(label) + " at (" + std::to_string(sample.x) + "," +
                    std::to_string(sample.y) + ") channel " + std::to_string(channel) +
                    ": actual=" + std::to_string(actual) +
                    " expected=" + std::to_string(expected));
            }
        }
    }

    void verify_snapshots()
    {
        const Params first = nonsymmetric();
        const Params second = cycle_channels();
        begin(background_);
        set(first);
        canvas_.draw_image(2, 2, 12, 12, *image_, *material_);
        set(second);
        canvas_.draw_image(18, 2, 12, 12, *image_, *material_);
        set(constant({255, 0, 255, 255}));
        finish({{5, 5, transformed(source_pixel(0), first, background_)},
                {11, 5, transformed(source_pixel(1), first, background_)},
                {5, 11, transformed(source_pixel(2), first, background_)},
                {11, 11, transformed(source_pixel(3), first, background_)},
                {21, 5, transformed(source_pixel(0), second, background_)},
                {27, 5, transformed(source_pixel(1), second, background_)},
                {21, 11, background_},
                {27, 11, transformed(source_pixel(3), second, background_)}},
               "matrix/alpha and enqueue snapshots");
    }

    void verify_crop_transform_and_tint()
    {
        const Params parameters = nonsymmetric();
        set(parameters);
        begin(background_);
        constexpr float quarter_turn = 1.5707963267948966f;
        const Transform transform =
            Transform::translation(21.0f, 6.0f) * Transform::rotation(quarter_turn);
        canvas_.draw_image(0, 0, 8, 8, *image_, *material_, 1, 0, 1, 1, transform);
        const Pixel tint{128, 64, 192, 128};
        canvas_.set_fill_color(as_color(tint));
        canvas_.draw_image(2, 18, 12, 12, *image_, 1, 1, 1, 1, true);
        Params tint_parameters{};
        for (std::size_t channel = 0; channel < 4U; ++channel)
            tint_parameters.matrix[channel * 4U + channel] =
                static_cast<float>(tint[channel]) / 255.0f;
        finish({{17, 10, transformed(source_pixel(1), parameters, background_)},
                {25, 10, background_},
                {8, 24, transformed(source_pixel(3), tint_parameters, background_)}},
               "cropped affine image and default tint material");
    }

    void verify_native_quad_bounds()
    {
        const Transform transform=Transform::translation(24,4) *
                                  Transform::rotation(1.5707963267948966f);
        const auto image=canvas_.image_quad_bounds(0,0,12,8,transform);
        const auto rect=canvas_.rect_quad_bounds(2,18,12,10);
        require(image.valid() && !image.empty() && rect.valid() && !rect.empty(),
                "native quad proof is empty");
        begin(background_);
        Params tint{};
        tint.matrix[0]=.5f;
        tint.matrix[5]=.75f;
        tint.matrix[10]=1.0f;
        tint.matrix[15]=.8f;
        set(tint);
        canvas_.draw_image(0,0,12,8,*image_,*material_,transform);
        const Pixel green{20,190,50,255}, yellow{230,200,20,255};
        canvas_.set_fill_color(as_color(green));
        canvas_.fill_rounded_rect(2,18,12,10,2);
        canvas_.set_stroke_color(as_color(yellow));
        canvas_.set_line_width(3);
        canvas_.stroke_rounded_rect(2,18,12,10,2);
        Path path;
        path.rect(18,18,12,10);
        const Pixel red{230,20,30,255}, blue{20,30,230,255};
        const auto gradient=Paint::linear_gradient(18,18,30,18,
            {{0,as_color(red)},{.33f,as_color(red)},
             {.67f,as_color(blue)},{1,as_color(blue)}});
        auto budget=canvas_.prepared_path_quad_budget();
        const auto filled=canvas_.prepare_path(path,gradient,0,{},budget);
        const auto outlined=canvas_.prepare_path(path,Paint::solid(as_color(yellow)),3,{},budget);
        require(!filled.bounds().empty() && !outlined.bounds().empty(),
                "prepared gradient/stroke coverage");
        canvas_.submit_prepared_path(filled);
        canvas_.submit_prepared_path(outlined);
        finish({{18,13,transformed(source_pixel(3),tint,background_)},
                {8,23,green},{4,23,yellow},{20,23,red},{27,23,blue},
                {18,23,yellow},{2,2,background_}},
               "native tinted affine image, gradient and analytic/path stroke coverage",
               {image,rect,filled.bounds(),outlined.bounds()});

        begin(background_);
        // Leave a genuine interior and a stroke plateau outside the
        // derivative-based inner/outer antialias bands, even at 1x DPI.
        const auto circle=canvas_.ellipse_quad_bounds(8,8,7,7);
        const auto ellipse=canvas_.ellipse_quad_bounds(23,8,7,6);
        canvas_.set_fill_color(as_color(green));
        canvas_.set_stroke_color(as_color(yellow));
        canvas_.set_line_width(3);
        canvas_.fill_circle(8,8,7);
        canvas_.stroke_circle(8,8,7);
        canvas_.fill_ellipse(23,8,7,6);
        canvas_.stroke_ellipse(23,8,7,6);
        Path line;
        line.move_to(6,24).line_to(13,24);
        Path round;
        round.ellipse(0,0,5,3);
        auto remaining=canvas_.prepared_path_quad_budget();
        const auto segment=canvas_.prepare_path(line,Paint::solid(as_color(blue)),4,{},remaining);
        const auto affine=canvas_.prepare_path(round,Paint::solid(as_color(red)),0,
            Transform::translation(23,24)*Transform::rotation(.4f),remaining);
        require(!segment.bounds().empty() && !affine.bounds().empty(),
                "prepared round shape and capped segment coverage");
        canvas_.submit_prepared_path(segment);
        canvas_.submit_prepared_path(affine);
        finish({{8,8,green},{13,8,yellow},{23,8,green},{28,8,yellow},
                {9,24,blue},{5,24,blue},{23,24,red},{1,1,background_}},
               "native circle, ellipse, affine round mesh and capped segment coverage",
               {circle,ellipse,segment.bounds(),affine.bounds()});

        // The base quad is entirely outside the root, but its outer
        // shadow enters the framebuffer. Also exercise an independent
        // sampled blur and an inset mask in a different region.
        begin(background_);
        const auto offscreen=Transform::translation(-12,0);
        const Context::SampledQuadShadow outer{15,0,0,0,1,false};
        const auto shadow_bounds=canvas_.sampled_quad_bounds(offscreen,0,1,outer,
            [&](const Transform& t){return canvas_.image_quad_bounds(0,3,8,8,t);});
        require(!shadow_bounds.empty() && shadow_bounds.x1>8,
                "offscreen image shadow enters root");
        canvas_.set_fill_color(as_color(red));
        canvas_.draw_image_shadow(0,3,8,8,*image_,0,0,Transform::translation(3,0));
        const auto blurred=Transform::translation(18,19);
        const Context::SampledQuadShadow inset{2,1,1,0,.8f,true};
        const auto blur_bounds=canvas_.sampled_quad_bounds(blurred,2,1,inset,
            [&](const Transform& t){return canvas_.image_quad_bounds(0,0,10,8,t);});
        canvas_.set_fill_color(color(255,255,255,255));
        canvas_.draw_image_blur(0,0,10,8,*image_,2,blurred);
        canvas_.set_fill_color(color(0,0,0,204));
        canvas_.draw_image_inset_shadow(0,0,10,8,*image_,2,1,1,0,blurred);
        finish({{9,9,red},{1,1,background_}},
               "native sampled image shadow, blur and inset coverage",
               {shadow_bounds,blur_bounds});
    }

    void verify_clip_and_order()
    {
        const Pixel red{180, 30, 20, 255};
        const Pixel blue{20, 50, 210, 255};
        const Pixel green{30, 190, 70, 255};
        const Pixel yellow{230, 170, 20, 160};
        const Params yellow_parameters = constant(yellow);
        begin(background_);
        canvas_.set_fill_color(as_color(red));
        canvas_.fill_rect(2, 2, 28, 28);
        canvas_.set_rect_mask(8, 2, 8, 12);
        set(yellow_parameters);
        canvas_.draw_image(2, 2, 28, 12, *image_, *material_);
        canvas_.remove_rect_mask();
        canvas_.set_fill_color(as_color(blue));
        canvas_.fill_rect(12, 4, 4, 4);
        set(constant(green));
        canvas_.draw_image(22, 4, 6, 6, *image_, *material_);
        finish({{4, 6, red}, {10, 6, transformed(source_pixel(0), yellow_parameters, red)},
                {14, 6, blue}, {25, 7, green}}, "scissor and legacy/material order");

        begin(background_);
        canvas_.set_fill_color(as_color(red));
        canvas_.fill_rect(2, 2, 28, 28);
        canvas_.set_convex_mask({vec2(16, 2), vec2(30, 16), vec2(16, 30), vec2(2, 16)});
        set(constant(green));
        canvas_.draw_image(2, 2, 28, 28, *image_, *material_);
        Path square;
        square.rect(12, 12, 10, 10);
        canvas_.fill_path(square, Paint::solid(as_color(blue)));
        set(constant({230, 170, 20, 255}));
        canvas_.draw_image(20, 12, 10, 10, *image_, *material_);
        canvas_.remove_rect_mask();
        canvas_.draw_image(8, 26, 4, 4, *image_, *material_);
        finish({{4, 4, red}, {16, 7, green}, {16, 16, blue},
                {23, 16, {230, 170, 20, 255}}, {28, 20, red},
                {10, 28, {230, 170, 20, 255}}},
               "convex stencil, legacy path and material order");
    }

    void verify_distinct_images()
    {
        begin(background_);
        set(Params{});
        std::vector<Sample> samples;
        Image* last = nullptr;
        for (int index = 0; index < 12; ++index)
        {
            const Pixel value{static_cast<std::uint8_t>(25 + index * 17),
                              static_cast<std::uint8_t>(215 - index * 13),
                              static_cast<std::uint8_t>(45 + index * 11), 255};
            Image& image = canvas_.create_image(1, 1, 4, value.data(), value.size(),
                                                ImageConfig{false, NEAREST});
            const float x = static_cast<float>(2 + index * 2);
            if ((index & 1) == 0)
                canvas_.draw_image(x, 2, 2, 6, image);
            else
                canvas_.draw_image(x, 2, 2, 6, image, *material_);
            samples.push_back({3 + index * 2, 5, value});
            last = &image;
        }
        canvas_.set_fill_color(color(255, 255, 255, 255));
        canvas_.draw_rounded_image(2, 12, 12, 12, *image_, 2.0f);
        samples.push_back({11, 21, source_pixel(3)});
        finish(samples, "twelve captured images and legacy sampler restoration");

        const Pixel updated{71, 153, 227, 255};
        last->update_data(updated.data(), updated.size());
        begin(background_);
        canvas_.draw_image(2, 2, 12, 12, *last, Transform::translation(14, 0));
        finish({{22, 8, updated}}, "unassigned-slot image upload and ordinary affine material");
    }
};

} // namespace gcanvas::test

#endif // GCANVAS_ENABLE_SHADER_RUNTIME
