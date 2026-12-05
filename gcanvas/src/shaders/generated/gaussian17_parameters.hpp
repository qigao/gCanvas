#pragma once

// Generated from the asset schema; edit the schema, not this file.
#include <gcanvas/shader_model.hpp>

namespace gcanvas::generated
{

struct Gaussian17Params
{
    ::gcanvas::shader::Float2 texel_step = {0.00000000e+00f, 0.00000000e+00f};
    float center_weight = 1.00000000e+00f;
    ::gcanvas::shader::Float4 weights_1_4 = {0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f};
    ::gcanvas::shader::Float4 weights_5_8 = {0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f};
};

cmeta_reflect_data(Gaussian17Params, "gcanvas.layer.gaussian17.parameters.v1",
    cmeta_data_field_id(::gcanvas::shader::Float2, texel_step, "gcanvas.layer.gaussian17.texel_step", &::gcanvas::shader::Float2_cmeta_data, &::gcanvas::shader::Float2_cmeta_type)
    cmeta_data_field_id(float, center_weight, "gcanvas.layer.gaussian17.center_weight", &::cmeta_data_float, &::cmeta_type_float)
    cmeta_data_field_id(::gcanvas::shader::Float4, weights_1_4, "gcanvas.layer.gaussian17.weights_1_4", &::gcanvas::shader::Float4_cmeta_data, &::gcanvas::shader::Float4_cmeta_type)
    cmeta_data_field_id(::gcanvas::shader::Float4, weights_5_8, "gcanvas.layer.gaussian17.weights_5_8", &::gcanvas::shader::Float4_cmeta_data, &::gcanvas::shader::Float4_cmeta_type)
);

static inline const ::cmeta_data_desc* Gaussian17Params_data() noexcept
{
    return cmeta_reflected_data(Gaussian17Params);
}

} // namespace gcanvas::generated
