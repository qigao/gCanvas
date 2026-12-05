#pragma once

#include <gcanvas/layer_effect.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

namespace gcanvas::detail
{

// The private ordered fragment-pass IR for one captured associated-color
// layer. Capture and final parent composition remain the enclosing Layer
// commands. This is not a second ShaderAsset registry or public graph ABI.
using ::gcanvas::LayerFilterAbi;
enum class LayerAttachment : std::uint8_t { Layer, Scratch };
enum class LayerAxis : std::uint8_t { Horizontal, Vertical };

constexpr bool known_layer_filter(LayerFilterAbi abi) noexcept
{
    return abi == LayerFilterAbi::Gaussian5 || abi == LayerFilterAbi::Gaussian17;
}

constexpr std::size_t layer_program_slot(LayerFilterAbi abi) noexcept
{
    return static_cast<std::size_t>(abi);
}

constexpr std::size_t layer_filter_support(LayerFilterAbi abi) noexcept
{
    // Gaussian17 samples the full support even when some weights are zero.
    return abi == LayerFilterAbi::Gaussian5 ? 2U : 8U;
}

constexpr std::size_t layer_filter_pass_work(LayerFilterAbi abi) noexcept
{
    // Preserve the qualified historical Gaussian5 write-only charge and
    // the conservative Gaussian17 17-sample + one-write charge.
    return abi == LayerFilterAbi::Gaussian5 ? 1U : 18U;
}

constexpr std::size_t layer_filter_block_bytes(LayerFilterAbi abi) noexcept
{
    return abi == LayerFilterAbi::Gaussian5 ? 16U : 48U;
}

inline constexpr std::size_t kMaxLayerFragmentPasses = 2U * kMaxLayerEffectStages;

struct LayerFragmentPass
{
    LayerFilterAbi abi = LayerFilterAbi::Gaussian5;
    LayerAttachment input = LayerAttachment::Layer;
    LayerAttachment output = LayerAttachment::Scratch;
    LayerAxis axis = LayerAxis::Horizontal;
    std::size_t parameter_slot = 0;
};

struct LayerEffectPlan
{
    std::array<LayerFragmentPass, kMaxLayerFragmentPasses> passes{};
    std::size_t pass_count = 0;
};

struct LayerEffectCost
{
    std::size_t work_units = 1; // existing layer charge (final composite)
    std::size_t scratch_targets = 0;
    std::size_t halo_x = 0, halo_y = 0; // conservative physical read support
};

// Validate the ordered two-attachment lowering. At entry Layer is initialized
// by capture; Scratch is not. Every pass consumes the immediately preceding
// value and writes a distinct attachment. H/V pairs use one admitted ABI and
// distinct immutable parameter blocks. The final value must return to Layer.
// No fan-out, arbitrary DAG, backdrop/parent read or feedback is admitted.
constexpr bool validate_layer_effect_plan(const LayerEffectPlan& plan,
                                          LayerEffectCost& output) noexcept
{
    if (plan.pass_count > plan.passes.size() || plan.pass_count % 2U != 0U)
        return false;
    LayerEffectCost candidate{};
    auto live = LayerAttachment::Layer;
    for (std::size_t i = 0; i < plan.pass_count; ++i)
    {
        const auto& pass = plan.passes[i];
        const bool horizontal = i % 2U == 0U;
        const auto axis = horizontal ? LayerAxis::Horizontal : LayerAxis::Vertical;
        const auto target = horizontal ? LayerAttachment::Scratch : LayerAttachment::Layer;
        if (!known_layer_filter(pass.abi) || pass.input != live || pass.output != target ||
            pass.input == pass.output || pass.axis != axis || pass.parameter_slot != i ||
            (!horizontal && pass.abi != plan.passes[i - 1U].abi))
            return false;
        const auto support = layer_filter_support(pass.abi);
        if (horizontal) candidate.halo_x += support;
        else candidate.halo_y += support;
        candidate.work_units += layer_filter_pass_work(pass.abi);
        candidate.scratch_targets = 1U;
        live = pass.output;
    }
    if (live != LayerAttachment::Layer)
        return false;
    output = candidate;
    return true;
}

// The planner lowers only ordered separable stages. A failed append does
// not modify the existing bounded plan.
constexpr bool append_layer_filter(LayerEffectPlan& plan, LayerFilterAbi abi) noexcept
{
    LayerEffectCost ignored{};
    if (!known_layer_filter(abi) || !validate_layer_effect_plan(plan, ignored) ||
        plan.pass_count > plan.passes.size() - 2U)
        return false;
    const auto i = plan.pass_count;
    plan.passes[i] = {abi, LayerAttachment::Layer, LayerAttachment::Scratch,
                      LayerAxis::Horizontal, i};
    plan.passes[i + 1U] = {abi, LayerAttachment::Scratch, LayerAttachment::Layer,
                           LayerAxis::Vertical, i + 1U};
    plan.pass_count += 2U;
    return true;
}

} // namespace gcanvas::detail
