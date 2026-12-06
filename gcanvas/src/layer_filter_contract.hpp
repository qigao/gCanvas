#pragma once

#include "layer_effect_plan.hpp"
#include "gaussian_kernel.hpp"
#include <gcanvas/shader_assets.hpp>
#include <algorithm>
#include <stdexcept>

namespace gcanvas::detail
{

// Use the existing verified ShaderAsset and its target BindingPlan. Only
// the two already-qualified associated-filter semantic ABIs are admitted.
inline void require_layer_filter_abi(const ShaderAsset& asset, shader::Target target,
                                     LayerFilterAbi abi)
{
    const auto& schema = asset.model().schema;
    const auto& plan = asset.plan(target);
    if (!known_layer_filter(abi) || plan.profile != shader::kPortableLayerFilterProfile ||
        plan.block.size != layer_filter_block_bytes(abi))
        throw std::invalid_argument("Layer filter requires an admitted associated asset ABI");

    if (abi == LayerFilterAbi::Gaussian5)
    {
        if (schema.id != "gcanvas.layer.gaussian5.parameters.v1" ||
            schema.field_count != 1U || plan.block.field_count != 1U ||
            schema.fields[0].id != "gcanvas.layer.gaussian5.texel_step" ||
            schema.fields[0].type != shader::ValueType::Float2 ||
            plan.block.fields[0].id != schema.fields[0].id || plan.block.fields[0].offset != 0U)
            throw std::invalid_argument("Gaussian layer requires the associated gaussian5 asset ABI");
        return;
    }

    const std::array<const char*, 4> ids{
        "gcanvas.layer.gaussian17.texel_step", "gcanvas.layer.gaussian17.center_weight",
        "gcanvas.layer.gaussian17.weights_1_4", "gcanvas.layer.gaussian17.weights_5_8"};
    const std::array<shader::ValueType, 4> types{shader::ValueType::Float2,
        shader::ValueType::Float, shader::ValueType::Float4, shader::ValueType::Float4};
    const std::array<std::uint32_t, 4> offsets{0, 8, 16, 32};
    if (schema.id != "gcanvas.layer.gaussian17.parameters.v1" ||
        schema.field_count != ids.size() || plan.block.field_count != ids.size())
        throw std::invalid_argument("Variable Gaussian layer requires the associated gaussian17 asset ABI");
    for (std::size_t i = 0; i < ids.size(); ++i)
        if (schema.fields[i].id != ids[i] || schema.fields[i].type != types[i] ||
            plan.block.fields[i].id != ids[i] || plan.block.fields[i].offset != offsets[i])
            throw std::invalid_argument("Variable Gaussian parameter ABI mismatch");
}

struct AdmittedLayerEffect
{
    LayerEffectPlan plan;
    LayerEffectCost cost;
    // Borrowed only during enqueue; published Context slots pin the assets.
    std::array<const ShaderAsset*, 2> assets{};
    std::array<Gaussian17Weights, kMaxLayerEffectStages> weights{};
};

inline AdmittedLayerEffect admit_layer_effect(const LayerEffectStage* stages, std::size_t count,
                                               shader::Target target,
                                               const std::array<const ShaderAsset*, 2>& pinned,
                                               bool local = false)
{
    if (!stages || count == 0U)
        throw std::invalid_argument("Layer effect requires a nonempty stage sequence");
    if (count > kMaxLayerEffectStages)
        throw std::length_error("Layer effect stage capacity exceeded");
    AdmittedLayerEffect result{};
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto& stage = stages[i];
        if (!stage.asset || !known_layer_filter(stage.abi))
            throw std::invalid_argument("Invalid layer effect stage asset or ABI");
        require_layer_filter_abi(*stage.asset, target, stage.abi);
        if (local)
        {
            // Tile coverage relies on the known sampling footprint of the embedded kernel.
            const auto& builtin = stage.abi == LayerFilterAbi::Gaussian5
                ? shader::gaussian5_asset() : shader::gaussian17_asset();
            if (stage.asset->identity() != builtin.identity())
                throw std::invalid_argument("Local layer effects require built-in Gaussian filter assets");
        }
        if (stage.abi == LayerFilterAbi::Gaussian5)
        {
            if (stage.radius != 0 || stage.sigma != 1.0)
                throw std::invalid_argument("Fixed Gaussian5 does not accept variable parameters");
        }
        else if (!make_gaussian17_weights(stage.radius, stage.sigma, result.weights[i]))
            throw std::invalid_argument("Variable Gaussian radius or sigma outside admitted physical domain");
        const auto slot = layer_program_slot(stage.abi);
        if ((pinned[slot] && pinned[slot]->identity() != stage.asset->identity()) ||
            (result.assets[slot] && result.assets[slot]->identity() != stage.asset->identity()))
            throw std::invalid_argument("Gaussian layer asset identity is fixed per ABI");
        result.assets[slot] = stage.asset;
        if (!append_layer_filter(result.plan, stage.abi))
            throw std::logic_error("Internal layer effect plan exceeds admitted profile");
    }
    if (!validate_layer_effect_plan(result.plan, result.cost))
        throw std::logic_error("Internal layer effect plan violates admitted profile");
    return result;
}

using LayerPassBlock = std::array<std::uint8_t, 48>;

inline LayerPassBlock pack_layer_effect_pass(const LayerFragmentPass& pass,
                                             const Gaussian17Weights& weights,
                                             const ShaderAsset& asset, shader::Target target,
                                             int width, int height)
{
    if (width <= 0 || height <= 0)
        throw std::logic_error("Layer requires an idle nonempty target");
    const bool horizontal = pass.axis == LayerAxis::Horizontal;
    const bool variable = pass.abi == LayerFilterAbi::Gaussian17;
    std::array<float, 11> native{};
    native[horizontal ? 0U : 1U] = 1.0f / static_cast<float>(horizontal ? width : height);
    if (variable)
        std::copy(weights.begin(), weights.end(), native.begin() + 2);
    const auto native_bytes = (variable ? 11U : 2U) * sizeof(float);
    LayerPassBlock block{};
    const auto result = shader::pack_parameters(asset.model().schema, asset.plan(target),
        asset.parameter_schema(), native.data(), native_bytes, block.data(), block.size());
    if (!result) throw std::invalid_argument(result.message);
    return block;
}

} // namespace gcanvas::detail
