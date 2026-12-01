#pragma once

// Generated from the asset schema; edit the schema, not this file.
#include <gcanvas/shader_model.hpp>

namespace gcanvas::generated
{

struct ColorMatrixParams
{
    ::gcanvas::shader::Float4x4 matrix = {1.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 1.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 1.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 1.00000000e+00f};
    ::gcanvas::shader::Float4 bias = {0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f, 0.00000000e+00f};
};

cmeta_reflect_data(ColorMatrixParams, "gcanvas.image.color_matrix.parameters.v1",
    cmeta_data_field_id(::gcanvas::shader::Float4x4, matrix, "gcanvas.image.color_matrix.matrix", &::gcanvas::shader::Float4x4_cmeta_data, &::gcanvas::shader::Float4x4_cmeta_type)
    cmeta_data_field_id(::gcanvas::shader::Float4, bias, "gcanvas.image.color_matrix.bias", &::gcanvas::shader::Float4_cmeta_data, &::gcanvas::shader::Float4_cmeta_type)
);

static inline const ::cmeta_data_desc* ColorMatrixParams_data() noexcept
{
    return cmeta_reflected_data(ColorMatrixParams);
}

} // namespace gcanvas::generated
