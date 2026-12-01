#pragma once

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
            throw std::runtime_error("material pixel cases require a 32x32 logical canvas");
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
            throw std::runtime_error("material GPU contract: " + message);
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
        throw std::runtime_error(std::string("material GPU contract accepted ") + label);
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

    void finish(std::initializer_list<Sample> samples, const char* label)
    {
        finish(std::vector<Sample>(samples), label);
    }

    void finish(const std::vector<Sample>& samples, const char* label)
    {
        canvas_.remove_rect_mask();
        canvas_.draw_frame();
        const auto pixels = canvas_.read_pixels();
        canvas_.present_frame();
        const int width = canvas_.get_width();
        const int height = canvas_.get_height();
        require(pixels.size() == static_cast<std::size_t>(width) * height * 4U,
                std::string(label) + " readback size");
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
