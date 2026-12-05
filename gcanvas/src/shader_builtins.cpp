#include "shader_builtins.hpp"

#include <gcanvas/shader_assets.hpp>
#include "shaders/generated/default_image_parameters.hpp"
#include "shaders/generated/image_assets.inc"
#include "shaders/generated/gaussian5_assets.inc"
#include "shaders/generated/gaussian17_assets.inc"

#include <stdexcept>

namespace gcanvas::shader
{
namespace
{

template<std::size_t N>
std::string_view bytes(const char (&value)[N])
{
    return {value, N - 1U};
}

} // namespace

const ShaderAsset& default_image_asset()
{
    static const auto asset = ShaderAsset::from_memory(bytes(embedded::default_image_manifest),
        {bytes(embedded::default_image_spirv), bytes(embedded::default_image_glsl410),
         bytes(embedded::default_image_essl300)});
    return asset;
}

const ShaderAsset& color_matrix_asset()
{
    static const auto asset = ShaderAsset::from_memory(bytes(embedded::color_matrix_manifest),
        {bytes(embedded::color_matrix_spirv), bytes(embedded::color_matrix_glsl410),
         bytes(embedded::color_matrix_essl300)});
    return asset;
}

const ShaderAsset& gaussian5_asset()
{
    static const auto asset = ShaderAsset::from_memory(bytes(embedded::gaussian5_manifest),
        {bytes(embedded::gaussian5_spirv), bytes(embedded::gaussian5_glsl410),
         bytes(embedded::gaussian5_essl300)});
    return asset;
}

const ShaderAsset& gaussian17_asset()
{
    static const auto asset = ShaderAsset::from_memory(bytes(embedded::gaussian17_manifest),
        {bytes(embedded::gaussian17_spirv), bytes(embedded::gaussian17_glsl410),
         bytes(embedded::gaussian17_essl300)});
    return asset;
}

void set_default_image_tint(Material& material, const color& tint)
{
    const generated::DefaultImageParams parameters{{tint.rf(), tint.gf(), tint.bf(), tint.af()}};
    material.set_parameters(*generated::DefaultImageParams_data(), &parameters, sizeof(parameters));
}

const std::vector<std::uint32_t>& renderer_image_vertex_spirv()
{
    static const auto words = [] {
        const auto source = bytes(embedded::renderer_image_spirv);
        std::vector<std::uint32_t> result(source.size() / sizeof(std::uint32_t));
        for (std::size_t i = 0; i < source.size(); ++i)
            result[i / 4U] |= std::uint32_t(static_cast<unsigned char>(source[i])) << ((i % 4U) * 8U);
        return result;
    }();
    return words;
}

std::string_view renderer_image_vertex_glsl(Target target)
{
    switch (target)
    {
    case Target::OpenGL410: return bytes(embedded::renderer_image_glsl410);
    case Target::OpenGLES300: return bytes(embedded::renderer_image_essl300);
    case Target::Vulkan: break;
    }
    throw std::invalid_argument("renderer image GLSL requires an OpenGL or OpenGLES target");
}

} // namespace gcanvas::shader
