#pragma once

#include <gcanvas/color.hpp>
#include <gcanvas/shader.hpp>

#include <cstdint>
#include <string_view>
#include <vector>

namespace gcanvas::shader
{

inline constexpr const char* kRendererImageBlockName = "gcanvasRenderer";
inline constexpr std::uint32_t kRendererImageBlockBytes = 128;
inline constexpr std::uint32_t kRendererImageBlockBinding = 1;

const std::vector<std::uint32_t>& renderer_image_vertex_spirv();
std::string_view renderer_image_vertex_glsl(Target target);
const ShaderAsset& default_image_asset();
void set_default_image_tint(Material& material, const color& tint);

} // namespace gcanvas::shader
