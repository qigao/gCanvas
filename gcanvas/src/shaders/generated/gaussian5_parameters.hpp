#pragma once

// Generated from the asset schema; edit the schema, not this file.
#include <gcanvas/shader_model.hpp>

namespace gcanvas::generated
{

struct Gaussian5Params
{
    ::gcanvas::shader::Float2 texel_step = {0.00000000e+00f, 0.00000000e+00f};
};

cmeta_reflect_data(Gaussian5Params, "gcanvas.layer.gaussian5.parameters.v1",
    cmeta_data_field_id(::gcanvas::shader::Float2, texel_step, "gcanvas.layer.gaussian5.texel_step", &::gcanvas::shader::Float2_cmeta_data, &::gcanvas::shader::Float2_cmeta_type)
);

static inline const ::cmeta_data_desc* Gaussian5Params_data() noexcept
{
    return cmeta_reflected_data(Gaussian5Params);
}

} // namespace gcanvas::generated
