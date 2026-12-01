#pragma once

// Generated from the asset schema; edit the schema, not this file.
#include <gcanvas/shader_model.hpp>

namespace gcanvas::generated
{

struct DefaultImageParams
{
    ::gcanvas::shader::Float4 tint = {1.00000000e+00f, 1.00000000e+00f, 1.00000000e+00f, 1.00000000e+00f};
};

cmeta_reflect_data(DefaultImageParams, "gcanvas.image.default.parameters.v1",
    cmeta_data_field_id(::gcanvas::shader::Float4, tint, "gcanvas.image.default.tint", &::gcanvas::shader::Float4_cmeta_data, &::gcanvas::shader::Float4_cmeta_type)
);

static inline const ::cmeta_data_desc* DefaultImageParams_data() noexcept
{
    return cmeta_reflected_data(DefaultImageParams);
}

} // namespace gcanvas::generated
