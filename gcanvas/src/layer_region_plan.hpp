#pragma once

#include "layer_effect_plan.hpp"

#include <limits>

namespace gcanvas::detail
{

using ::gcanvas::LayerPixelRect;

constexpr int min_edge(int a, int b) noexcept { return a < b ? a : b; }
constexpr int max_edge(int a, int b) noexcept { return a > b ? a : b; }

constexpr LayerPixelRect intersect_layer_rect(LayerPixelRect a, LayerPixelRect b) noexcept
{
    const LayerPixelRect r{max_edge(a.x0, b.x0), max_edge(a.y0, b.y0),
                           min_edge(a.x1, b.x1), min_edge(a.y1, b.y1)};
    return r.valid() && !r.empty() ? r : LayerPixelRect{};
}

constexpr LayerPixelRect unite_layer_rect(LayerPixelRect a, LayerPixelRect b) noexcept
{
    if (a.empty()) return b;
    if (b.empty()) return a;
    return {min_edge(a.x0, b.x0), min_edge(a.y0, b.y0),
            max_edge(a.x1, b.x1), max_edge(a.y1, b.y1)};
}

// Inputs to expansion have already been clipped to the actual surface.
// Use subtraction from the surface edges, never overflowing x+halo.
constexpr LayerPixelRect expand_layer_axis(LayerPixelRect r, LayerPixelRect surface,
                                           LayerAxis axis, int halo) noexcept
{
    if (r.empty()) return {};
    if (axis == LayerAxis::Horizontal)
    {
        r.x0 = r.x0 - surface.x0 < halo ? surface.x0 : r.x0 - halo;
        r.x1 = surface.x1 - r.x1 < halo ? surface.x1 : r.x1 + halo;
    }
    else
    {
        r.y0 = r.y0 - surface.y0 < halo ? surface.y0 : r.y0 - halo;
        r.y1 = surface.y1 - r.y1 < halo ? surface.y1 : r.y1 + halo;
    }
    return r;
}

constexpr bool checked_layer_product(std::size_t a, std::size_t b, std::size_t& out) noexcept
{
    if (b != 0U && a > (std::numeric_limits<std::size_t>::max)() / b)
        return false;
    out = a * b;
    return true;
}

constexpr bool checked_layer_sum(std::size_t a, std::size_t b, std::size_t& out) noexcept
{
    if (a > (std::numeric_limits<std::size_t>::max)() - b)
        return false;
    out = a + b;
    return true;
}

constexpr bool layer_rect_pixels(LayerPixelRect r, std::size_t& out) noexcept
{
    if (!r.valid()) return false;
    const auto w = static_cast<std::uint64_t>(static_cast<std::int64_t>(r.x1) - r.x0);
    const auto h = static_cast<std::uint64_t>(static_cast<std::int64_t>(r.y1) - r.y0);
    if (w > (std::numeric_limits<std::size_t>::max)() ||
        h > (std::numeric_limits<std::size_t>::max)())
        return false;
    return checked_layer_product(static_cast<std::size_t>(w), static_cast<std::size_t>(h), out);
}

struct LayerPassRegion
{
    LayerPixelRect input;   // required potentially nonzero input
    LayerPixelRect sample;  // full clipped read footprint, including known zero
    LayerPixelRect output;  // required replacement-write region
};

struct LayerRegionPlan
{
    LayerPixelRect surface;
    LayerPixelRect source_support; // clipped conservative source coverage
    LayerPixelRect capture;        // source pixels required for this output
    LayerPixelRect output;         // requested visible contribution
    LayerPixelRect allocation;     // one common physical-origin bounding tile
    std::array<LayerPassRegion, kMaxLayerFragmentPasses> passes{};
    std::size_t pass_count = 0;
    std::size_t target_pixels = 0; // one tile
    std::size_t scratch_targets = 0;
    std::size_t scope_pixels = 0;  // nominal Layer + Scratch, not frame peak
    std::size_t work_pixels = 0;   // all passes + replacement clears at tile size
};

// Exact for the admitted transparent-zero separable profile, assuming the
// caller's source-support bound contains ALL nonzero associated pixels.
// Forward propagation bounds nonzero support. Backward propagation computes
// the subset needed by the requested final output, without clipping source
// by the final composite clip. Values outside a required region must be zero
// on each reused attachment. The eventual executor must clear both targets,
// use the common origin/extent, and constrain writes to pass.output.
// No native allocation or command is published here.
constexpr bool plan_layer_regions(const LayerEffectPlan& effect, int width, int height,
                                  LayerPixelRect source, LayerPixelRect requested,
                                  LayerRegionPlan& output) noexcept
{
    LayerEffectCost cost{};
    if (width <= 0 || height <= 0 || !source.valid() || !requested.valid() ||
        !validate_layer_effect_plan(effect, cost))
        return false;

    LayerRegionPlan result{};
    result.surface = {0, 0, width, height};
    result.source_support = intersect_layer_rect(source, result.surface);
    result.pass_count = effect.pass_count;
    std::array<LayerPixelRect, kMaxLayerFragmentPasses + 1U> support{}, needed{};
    support[0] = result.source_support;
    for (std::size_t i = 0; i < effect.pass_count; ++i)
    {
        const auto& pass = effect.passes[i];
        support[i + 1U] = expand_layer_axis(support[i], result.surface, pass.axis,
                                          static_cast<int>(layer_filter_support(pass.abi)));
    }
    needed[effect.pass_count] = intersect_layer_rect(support[effect.pass_count], requested);
    result.output = needed[effect.pass_count];
    result.allocation = result.output;
    for (std::size_t i = effect.pass_count; i != 0U; --i)
    {
        const auto& pass = effect.passes[i - 1U];
        const auto sample = expand_layer_axis(needed[i], result.surface, pass.axis,
                                              static_cast<int>(layer_filter_support(pass.abi)));
        needed[i - 1U] = intersect_layer_rect(sample, support[i - 1U]);
        result.passes[i - 1U] = {needed[i - 1U], sample, needed[i]};
        result.allocation = unite_layer_rect(result.allocation, needed[i - 1U]);
    }
    result.capture = needed[0];
    if (!result.output.empty())
    {
        result.scratch_targets = cost.scratch_targets;
        // A translated viewport preserves pixel centers but an odd viewport
        // translation can change the rasterizer's 2x2 derivative groups.
        // Align the allocation's X and both backend Y origins with the root
        // lattice: Vulkan top-left uses y0; GL/GLES bottom-left uses
        // height-y1. Only allocation expands, not capture/pass/output.
        // All additional storage/clear work is charged below. These edges
        // are already clipped to the surface; y1 can only increase when
        // height-y1 is positive, so the operation cannot overflow.
        result.allocation.x0 -= result.allocation.x0 % 2;
        result.allocation.y0 -= result.allocation.y0 % 2;
        result.allocation.y1 += (height - result.allocation.y1) % 2;
    }
    if (!layer_rect_pixels(result.allocation, result.target_pixels) ||
        !checked_layer_product(result.target_pixels, 1U + result.scratch_targets,
                               result.scope_pixels) ||
        !checked_layer_product(result.target_pixels, cost.work_units + effect.pass_count,
                               result.work_pixels))
        return false;

    output = result;
    return true;
}

// Selection precedes admission: a local tile must reduce both nominal
// target pixels and work (including clears). A selected plan that cannot
// be admitted fails; a budget failure never causes a second selection.
constexpr bool local_region_reduces_work(const LayerRegionPlan& local,
                                         std::size_t full_work_units) noexcept
{
    if (local.output.empty() || local.capture.empty()) return false;
    std::size_t full_pixels = 0, full_work = 0;
    if (!layer_rect_pixels(local.surface, full_pixels)) return false;
    if (local.target_pixels >= full_pixels) return false;
    return !checked_layer_product(full_pixels, full_work_units, full_work) ||
        local.work_pixels < full_work;
}

// The full-frame executor still allocates the whole target at each retained
// depth and frame slot. Both native backends use this same checked physical
// region arithmetic; no local estimate may discount the real retained pool.
enum class LayerFrameBudget : std::uint8_t { Ok, Target, Retained, Work };

constexpr LayerFrameBudget check_full_layer_budget(int width, int height,
                                                   std::size_t depth, bool scratch,
                                                   std::size_t slots,
                                                   std::size_t queued_work_units,
                                                   std::size_t added_work_units,
                                                   std::size_t pixel_limit,
                                                   std::size_t work_limit) noexcept
{
    std::size_t pixels = 0;
    if (width <= 0 || height <= 0 ||
        !layer_rect_pixels({0, 0, width, height}, pixels) || pixels > pixel_limit)
        return LayerFrameBudget::Target;

    // Division-based admission avoids overflow on both 32- and 64-bit hosts.
    std::size_t targets = 0;
    if (slots == 0U || !checked_layer_sum(depth, scratch ? 1U : 0U, targets) ||
        targets > pixel_limit / pixels / slots)
        return LayerFrameBudget::Retained;
    const auto units = work_limit / pixels;
    if (added_work_units > units || queued_work_units > units - added_work_units)
        return LayerFrameBudget::Work;
    return LayerFrameBudget::Ok;
}

} // namespace gcanvas::detail
