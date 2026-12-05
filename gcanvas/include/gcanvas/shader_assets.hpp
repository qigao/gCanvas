#pragma once

#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)

#include <gcanvas/shader.hpp>
#include <gcanvas/generated/color_matrix_parameters.hpp>

namespace gcanvas::shader
{

// Portable example material: sampled RGBA -> saturate(matrix * RGBA + bias).
// The generated native record and CMeta descriptor accompany the same asset.
const ShaderAsset& color_matrix_asset();

// Renderer-owned associated filter; ordinary Image shader creation rejects it.
// Generated offline with the pinned compiler, available on compiler-free targets.
const ShaderAsset& gaussian5_asset();
const ShaderAsset& gaussian17_asset();

} // namespace gcanvas::shader

#endif
