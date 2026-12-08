#pragma once

#include "tinytest.hpp"

#include <gcanvas/context.hpp>
#include <gcanvas/shader_assets.hpp>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace gcanvas::test
{
template<class Render, class Expect>
void verify_variable_gaussian_frames(Context& canvas, const ShaderAsset& asset,
                                     Render render, Expect expect)
{
    if (!canvas.layer_limits().gaussian17)
        check(false, "%s", (std::string("Variable Gaussian capability missing")).c_str());
    const auto reject = [&](const ShaderAsset& candidate, int radius, double sigma) {
        bool denied = false;
        try { canvas.begin_gaussian_layer(1.0f, candidate, radius, sigma); }
        catch (const std::invalid_argument&) { denied = true; }
        if (!denied) check(false, "%s", (std::string("Invalid variable Gaussian accepted")).c_str());
    };
    reject(shader::gaussian5_asset(), 2, 1.0);
    reject(asset, -1, 1.0);
    reject(asset, 9, 1.0);
    reject(asset, 2, 0.0);
    reject(asset, 2, 9.0);
    struct Impulse { int x, y, radius; double sigma; };
    const std::array<Impulse, 2> impulses{{{0, 5, 2, 1.0}, {24, 23, 8, 3.0}}};
    canvas.set_clear_color(color(0, 0, 0, 0));
    for (const auto& impulse : impulses)
    {
        canvas.begin_gaussian_layer(1.0f, asset, impulse.radius, impulse.sigma);
        canvas.set_fill_color(color(255, 255, 255, 255));
        canvas.fill_rect(impulse.x, impulse.y, 1, 1);
        canvas.end_layer();
    }
    bool budget_rejected = false;
    try { canvas.begin_gaussian_layer(1.0f, asset, 0, 1.0); }
    catch (const std::length_error&) { budget_rejected = true; }
    if (!budget_rejected) check(false, "%s", (std::string("Variable Gaussian worst-case work not enforced")).c_str());
    const auto pixels = render();
    // Independent full-frame impulse oracle with RGBA8 rounding after each
    // axis. The disjoint footprints also detect stale or shared parameters.
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
        {
            int expected = 0;
            for (const auto& impulse : impulses)
            {
                const int dx = std::abs(x - impulse.x), dy = std::abs(y - impulse.y);
                if (dx > impulse.radius || dy > impulse.radius) continue;
                const auto weight = [&](int d) {
                    const double q = static_cast<double>(d) / impulse.sigma;
                    return std::exp(-0.5 * q * q);
                };
                double total = 0.0;
                for (int k = -impulse.radius; k <= impulse.radius; ++k) total += weight(k);
                const auto h = std::lround(255.0 * weight(dx) / total);
                expected += static_cast<int>(std::lround(h * weight(dy) / total));
            }
            expect(pixels, x, y, {expected, expected, expected, expected});
        }

    // A later frame may change radius without changing shader identity.
    // An empty filtered sibling must not leak stale scratch color.
    canvas.begin_gaussian_layer(1.0f, asset, 0, 1.0);
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(12, 12, 1, 1);
    canvas.end_layer();
    canvas.begin_gaussian_layer(1.0f, asset, 8, 3.0);
    canvas.end_layer();
    const auto identity = render();
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
        {
            const int value = x == 12 && y == 12 ? 255 : 0;
            expect(identity, x, y, {value, value, value, value});
        }

    // Mixed siblings: the fixed ABI is first introduced after the variable
    // pipeline already exists. The same scratch and exact two descriptor
    // ranges must work without replacing the first identity.
    const auto& fixed = shader::gaussian5_asset();
    canvas.begin_gaussian_layer(1.0f, fixed);
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(0, 5, 1, 1);
    canvas.end_layer();
    canvas.begin_gaussian_layer(1.0f, asset, 8, 3.0);
    canvas.fill_rect(24, 23, 1, 1);
    canvas.end_layer();
    const auto mixed = render();
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
        {
            int expected = 0;
            for (const auto& impulse : impulses)
            {
                const int dx = std::abs(x - impulse.x), dy = std::abs(y - impulse.y);
                if (dx > impulse.radius || dy > impulse.radius) continue;
                const auto weight = [&](int d) {
                    const double q = static_cast<double>(d) / impulse.sigma;
                    return std::exp(-0.5 * q * q);
                };
                double total = 0.0;
                for (int k = -impulse.radius; k <= impulse.radius; ++k) total += weight(k);
                expected += static_cast<int>(std::lround(
                    std::lround(255.0 * weight(dx) / total) * weight(dy) / total));
            }
            expect(mixed, x, y, {expected, expected, expected, expected});
        }

    // Nested variable identity outside a fixed convolution: both filters
    // execute but the outer radius-zero weights must preserve the result.
    canvas.begin_gaussian_layer(1.0f, asset, 0, 1.0);
    canvas.begin_gaussian_layer(1.0f, fixed);
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(12, 12, 1, 1);
    canvas.end_layer();
    canvas.end_layer();
    const auto nested = render();
    double total = 0.0;
    for (int k = -2; k <= 2; ++k) total += std::exp(-0.5 * k * k);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x)
        {
            const int dx = x - 12, dy = y - 12;
            const int value = std::abs(dx) <= 2 && std::abs(dy) <= 2
                ? static_cast<int>(std::lround(std::lround(255.0 * std::exp(-0.5 * dx * dx) / total) *
                                                std::exp(-0.5 * dy * dy) / total)) : 0;
            expect(nested, x, y, {value, value, value, value});
        }
}

// Independent reference: no production kernel builder, pass planner,
// CMeta packing, or shader implementation. Quantize each replacement write.
using EffectPixel = std::array<int, 4>;
struct ReferenceGaussian { int radius; double sigma; };

inline void paint_effect_chain_source(Context& canvas)
{
    canvas.set_fill_color(color(255, 0, 0, 255));
    canvas.fill_rect(0, 4, 12, 10);
    canvas.set_fill_color(color(0, 0, 255, 255));
    canvas.fill_rect(6, 7, 9, 10);
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(25, 25, 1, 1);
}

inline std::vector<EffectPixel> effect_chain_reference(
    const ReferenceGaussian* stages, std::size_t count, double opacity)
{
    constexpr int extent = 32;
    const auto index = [](int x, int y) { return static_cast<std::size_t>(y * extent + x); };
    std::vector<EffectPixel> source(extent * extent);
    for (int y = 0; y < extent; ++y)
        for (int x = 0; x < extent; ++x)
        {
            if (x < 12 && y >= 4 && y < 14)
                source[index(x, y)] = {255, 0, 0, 255};
            if (x >= 6 && x < 15 && y >= 7 && y < 17)
                source[index(x, y)] = {0, 0, 255, 255};
            if (x == 25 && y == 25)
                source[index(x, y)] = {255, 255, 255, 255};
        }
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto radius = stages[i].radius;
        const auto sigma = stages[i].sigma;
        const auto weight = [sigma](int k) {
            const double q = static_cast<double>(k) / sigma;
            return std::exp(-0.5 * q * q);
        };
        double total = 0.0;
        for (int k = -radius; k <= radius; ++k) total += weight(k);
        for (int axis = 0; axis < 2; ++axis)
        {
            std::vector<EffectPixel> output(extent * extent);
            for (int y = 0; y < extent; ++y)
                for (int x = 0; x < extent; ++x)
                {
                    std::array<double, 4> sums{};
                    for (int k = -radius; k <= radius; ++k)
                    {
                        const int sx = x + (axis == 0 ? k : 0);
                        const int sy = y + (axis == 1 ? k : 0);
                        if (sx < 0 || sx >= extent || sy < 0 || sy >= extent) continue;
                        const auto w = weight(k) / total;
                        const auto& pixel = source[index(sx, sy)];
                        for (std::size_t ch = 0; ch < sums.size(); ++ch)
                            sums[ch] += w * pixel[ch];
                    }
                    for (std::size_t ch = 0; ch < sums.size(); ++ch)
                        output[index(x, y)][ch] = static_cast<int>(std::lround(sums[ch]));
                }
            source.swap(output);
        }
    }
    for (auto& pixel : source)
        for (auto& channel : pixel)
            channel = static_cast<int>(std::lround(opacity * channel));
    return source;
}

template<class Render, class Expect>
void verify_effect_chain_frames(Context& canvas, Render render, Expect expect)
{
    if (canvas.layer_limits().max_effect_stages != kMaxLayerEffectStages)
        check(false, "%s", (std::string("Ordered effect chain capability missing")).c_str());
    const auto& fixed = shader::gaussian5_asset();
    const auto& variable = shader::gaussian17_asset();
    const LayerEffectStage fixed_stage{LayerFilterAbi::Gaussian5, &fixed};
    const LayerEffectStage narrow{LayerFilterAbi::Gaussian17, &variable, 2, .8};
    const LayerEffectStage wide{LayerFilterAbi::Gaussian17, &variable, 5, 2.0};
    const auto reject = [&](const LayerEffectStage* stages, std::size_t count) {
        bool denied = false;
        try { canvas.begin_effect_layer(1.0f, stages, count); }
        catch (const std::invalid_argument&) { denied = true; }
        if (!denied) check(false, "%s", (std::string("Invalid effect chain admitted")).c_str());
    };
    reject(nullptr, 1U);
    reject(&fixed_stage, 0U);
    const LayerEffectStage invalid[] = {fixed_stage, {LayerFilterAbi::Gaussian17, &variable, 9, 1}};
    reject(invalid, 2U);
    const LayerEffectStage wrong[] = {narrow, {LayerFilterAbi::Gaussian5, &variable}};
    reject(wrong, 2U);
    const LayerEffectStage missing[] = {fixed_stage, {LayerFilterAbi::Gaussian17, nullptr, 2, 1}};
    reject(missing, 2U);
    const LayerEffectStage wrong_fixed{LayerFilterAbi::Gaussian5, &fixed, 2, 1};
    reject(&wrong_fixed, 1U);
    const LayerEffectStage too_many[] = {fixed_stage, fixed_stage, fixed_stage, fixed_stage, fixed_stage};
    bool capacity_denied = false;
    try { canvas.begin_effect_layer(1.0f, too_many, 5U); }
    catch (const std::length_error&) { capacity_denied = true; }
    if (!capacity_denied) check(false, "%s", (std::string("Effect stage capacity not enforced")).c_str());
    const LayerEffectStage over_budget[] = {wide, narrow, wide};
    bool budget_denied = false;
    try { canvas.begin_effect_layer(1.0f, over_budget, 3U); }
    catch (const std::length_error&) { budget_denied = true; }
    if (!budget_denied) check(false, "%s", (std::string("Effect chain aggregate work not enforced")).c_str());

    const auto verify = [&](std::vector<LayerEffectStage> stages,
                            const std::vector<ReferenceGaussian>& reference, bool exhaust) {
        canvas.set_clear_color(color(0, 0, 0, 0));
        canvas.begin_effect_layer(.75f, stages.data(), stages.size());
        // Caller memory and parameter values are not retained by the command.
        for (auto& stage : stages) stage = {};
        paint_effect_chain_source(canvas);
        canvas.end_layer();
        if (exhaust)
        {
            bool denied = false;
            try { canvas.begin_layer(1.0f); }
            catch (const std::length_error&) { denied = true; }
            if (!denied) check(false, "%s", (std::string("Exact chain work budget not enforced")).c_str());
        }
        const auto pixels = render();
        const auto expected = effect_chain_reference(reference.data(), reference.size(), .75);
        for (int y = 0; y < 32; ++y)
            for (int x = 0; x < 32; ++x)
                expect(pixels, x, y, expected[static_cast<std::size_t>(y * 32 + x)]);
        const auto limits = canvas.layer_limits();
        if (limits.retained_depth != 1U || limits.retained_scratch != 1U)
            check(false, "%s", (std::string("Effect chain did not reuse exactly one layer and scratch")).c_str());
    };
    // Two variable stages at depth one fit exactly with one final composite.
    // Vulkan also charges the four attachment clears.
    verify({narrow, wide}, {{2, .8}, {5, 2.0}}, true);
    verify({wide, narrow}, {{5, 2.0}, {2, .8}}, true);
    verify({fixed_stage, wide}, {{2, 1.0}, {5, 2.0}}, false);
    verify({wide, fixed_stage, fixed_stage, fixed_stage},
           {{5, 2.0}, {2, 1.0}, {2, 1.0}, {2, 1.0}}, false);
}

// Use an independent full-frame GPU baseline, not a CPU reimplementation
// of the rasterizer. The parent clip selects only the source's blur halo.
template<class Create, class Reset, class Submit>
void verify_local_effect_frames(Create create, Reset reset, Submit submit, bool bottom_up)
{
    constexpr int capture_extent = 32;
    const LayerEffectStage stages[] = {
        {LayerFilterAbi::Gaussian5, &shader::gaussian5_asset()},
        {LayerFilterAbi::Gaussian17, &shader::gaussian17_asset(), 4, 2.0}};
    struct Case
    {
        LayerPixelRect source, output;
        bool convex;
        std::size_t retained_pixels;
    };
    // Mixed ABI: conservative halo 10. Root-lattice padding changes
    // allocations to 15x12, 14x14, 14x10, 15x12 and 15x12 respectively.
    // Keep the three original cases plus an even translation of the first,
    // followed by the original, to exercise same-size pool relocation.
    // All original capture/output and independent cost checks remain.
    const Case cases[] = {
        {{5,8,14,16}, {14,10,19,14}, false, 360U},
        {{8,11,17,19}, {17,13,22,17}, true, 392U},
        {{0,0,9,8}, {9,2,14,6}, false, 280U},
        {{7,10,16,18}, {16,12,21,16}, true, 360U},
        {{5,8,14,16}, {14,10,19,14}, false, 360U}
    };
    const auto render = [&](Context& canvas, const Case& entry, bool local) {
        const auto s = entry.source, out = entry.output;
        const float sx = static_cast<float>(s.x0), sy = static_cast<float>(s.y0);
        const float ox = static_cast<float>(out.x0), oy = static_cast<float>(out.y0);
        const std::array<std::uint8_t, 4> rgba{255, 200, 120, 255};
        auto& image = canvas.create_image(1, 1, 4, rgba.data(), rgba.size(),
                                          ImageConfig{false, NEAREST});
        auto& tint = canvas.create_material(canvas.create_shader(shader::color_matrix_asset()));
        generated::ColorMatrixParams parameters{};
        parameters.matrix[0] = 0.5f;
        parameters.matrix[5] = 0.75f;
        parameters.matrix[10] = 1.0f;
        parameters.matrix[15] = 1.0f;
        tint.set_parameters(*generated::ColorMatrixParams_data(), &parameters, sizeof(parameters));
        canvas.set_clear_color(color(0, 0, 0, 0));
        canvas.set_fill_color(color(255, 255, 0, 128));
        canvas.fill_rect(28, 28, 3, 3);
        if (entry.convex)
            canvas.set_convex_mask({vec2(ox,oy), vec2(ox+5,oy), vec2(ox,oy+4)});
        else
            canvas.set_rect_mask(ox,oy,5,4);
        if (local)
        {
            canvas.begin_local_effect_layer(.75f, stages, 2U, s, out);
            bool nested_denied = false;
            try { canvas.begin_layer(1.0f); }
            catch (const std::logic_error&) { nested_denied = true; }
            if (!nested_denied) check(false, "%s", (std::string("Local profile admitted nested layer")).c_str());
        }
        else
            canvas.begin_effect_layer(.75f, stages, 2U);

        // Source content, independent rect/convex masks and mask removal;
        // all draw coordinates remain in the original global pixel space.
        canvas.set_fill_color(color(255, 0, 0, 255));
        canvas.fill_rect(sx+1,sy+1,8,6);
        canvas.set_rect_mask(sx+3,sy+2,6,4);
        canvas.set_fill_color(color(0, 0, 255, 192));
        canvas.fill_rect(sx+1,sy+1,8,6);
        canvas.remove_rect_mask();
        canvas.set_convex_mask({vec2(sx+2,sy+1),vec2(sx+8,sy+1),vec2(sx+8,sy+7)});
        canvas.set_fill_color(color(0,255,0,128));
        canvas.fill_rect(sx+1,sy+1,8,6);
        canvas.remove_rect_mask();
        canvas.set_fill_color(color(255,255,255,255));
        canvas.fill_rect(sx+8,sy+4,1,1);
        canvas.draw_image(sx+6, sy+2, 2, 2, image, tint);
        canvas.end_layer();

        if (local)
        {
            bool sibling_denied = false;
            try { canvas.begin_local_effect_layer(1.0f, stages, 2U, s, out); }
            catch (const std::logic_error&) { sibling_denied = true; }
            if (!sibling_denied) check(false, "%s", (std::string("Local profile admitted sibling layer")).c_str());
        }
        // Restored parent clip applies to this ordinary root draw.
        canvas.set_fill_color(color(255, 0, 255, 128));
        canvas.fill_rect(ox+4,oy+3,4,4);
        canvas.remove_rect_mask();
        canvas.set_fill_color(color(0, 255, 255, 255));
        canvas.fill_rect(29, 1, 2, 2);
        return submit(canvas);
    };

    ResourceLimits limits;
    limits.max_layer_depth = 1U;
    auto* canvas = &create(limits);
    std::array<std::vector<std::uint8_t>, sizeof(cases)/sizeof(cases[0])> baseline{};
    for (std::size_t i = 0; i < baseline.size(); ++i)
    {
        baseline[i] = render(*canvas, cases[i], false);
        const auto& out = cases[i].output;
        const auto offset = static_cast<std::size_t>(
            (bottom_up ? capture_extent - 1 - out.y0 : out.y0) * capture_extent + out.x0) * 4U;
        if (baseline[i][offset+3U] <= 3U)
            check(false, "%s", (std::string("Full reference has no halo contribution outside the source")).c_str());
    }
    reset();

    // Largest case requires 196 tile pixels and two actual attachments.
    // 39 IR work units plus four full replacement clears (43 total).
    // Check exact limits and one-below using the largest case.
    limits.max_layer_pixels = 392U;
    limits.max_layer_work_pixels = 43U * 196U;
    canvas = &create(limits);
    if (!canvas->layer_limits().local_effect_layers)
        check(false, "%s", (std::string("Local effect capability missing")).c_str());
    if (!canvas->select_local_effect_layer(.75f, stages, 2U, cases[1].source, cases[1].output) ||
        canvas->layer_limits().retained_local_pixels != 0U)
        check(false, "%s", (std::string("Read-only local selection did not admit exact budget")).c_str());
    if (canvas->select_local_effect_layer(1.0f, stages, 2U, {0,0,32,32}, {0,0,32,32}))
        check(false, "%s", (std::string("Local selection admitted equally sized full target")).c_str());
    bool full_denied = false;
    try { canvas->begin_effect_layer(1.0f, stages, 2U); }
    catch (const std::length_error&) { full_denied = true; }
    if (!full_denied) check(false, "%s", (std::string("Tight local budget admitted full target")).c_str());
    bool empty_denied = false;
    try { canvas->begin_local_effect_layer(1.0f, stages, 2U, {0,0,1,1}, {31,31,32,32}); }
    catch (const std::invalid_argument&) { empty_denied = true; }
    if (!empty_denied) check(false, "%s", (std::string("Empty local contribution admitted")).c_str());
    for (std::size_t i = 0; i < baseline.size(); ++i)
    {
        const auto actual = render(*canvas, cases[i], true);
        if (actual.size() != baseline[i].size())
            check(false, "%s", (std::string("Local/full readback size mismatch")).c_str());
        for (std::size_t j = 0; j < actual.size(); ++j)
            if (std::abs(static_cast<int>(actual[j])-baseline[i][j]) > 2)
                check(false, "%s", (std::string("Local/full RGBA mismatch at case " +
                    std::to_string(i) + " byte " + std::to_string(j))).c_str());
        if (canvas->layer_limits().retained_local_pixels != cases[i].retained_pixels)
            check(false, "%s", (std::string("Actual retained local layer/scratch pixel count mismatch")).c_str());
    }
    reset();
    // Reject a one-pixel-short allocation or a one-work-pixel-short
    // reservation. No command or asset identity is published on failure.
    for (int kind = 0; kind < 2; ++kind)
    {
        auto short_limits = limits;
        if (kind == 0) --short_limits.max_layer_pixels;
        else --short_limits.max_layer_work_pixels;
        canvas = &create(short_limits);
        bool preflight_denied = false;
        try { static_cast<void>(canvas->select_local_effect_layer(1.0f, stages, 2U, cases[1].source, cases[1].output)); }
        catch (const std::length_error&) { preflight_denied = true; }
        if (!preflight_denied) check(false, "%s", (std::string("Read-only local preflight ignored budget")).c_str());
        bool denied = false;
        try { canvas->begin_local_effect_layer(1.0f, stages, 2U, cases[1].source, cases[1].output); }
        catch (const std::length_error&) { denied = true; }
        if (!denied) check(false, "%s", (std::string("Local target/work budget not enforced")).c_str());
        canvas->set_clear_color(color(0,0,0,0));
        static_cast<void>(submit(*canvas));
        if (canvas->layer_limits().retained_local_pixels != 0U)
            check(false, "%s", (std::string("Rejected local plan retained targets")).c_str());
        reset();
    }
}

} // namespace gcanvas::test
