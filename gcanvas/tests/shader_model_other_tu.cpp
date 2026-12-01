#include <gcanvas/shader_model.hpp>
#include <gcanvas/generated/color_matrix_parameters.hpp>

const cmeta_data_desc* shader_schema_from_other_tu()
{
    return gcanvas::generated::ColorMatrixParams_data();
}

const cmeta_data_desc* shader_matrix_from_other_tu()
{
    return &gcanvas::shader::Float4x4_cmeta_data;
}
