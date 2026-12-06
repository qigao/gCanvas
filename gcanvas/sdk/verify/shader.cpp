#include <gcanvas/context.hpp>
#include <gcanvas/shader_assets.hpp>

#if !defined(GCANVAS_ENABLE_SHADER_RUNTIME)
#error gCanvas SDK usage must enable the shader Context API
#endif

int main()
{
    using gcanvas::shader::Target;
    const auto& fixed = gcanvas::shader::gaussian5_asset();
    const auto& variable = gcanvas::shader::gaussian17_asset();
    if (fixed.identity().empty() || variable.identity().empty() ||
        fixed.identity() == variable.identity())
        return 1;
    for (const auto target : {Target::OpenGL410, Target::Vulkan})
        if (fixed.payload(target).empty() || variable.payload(target).empty())
            return 1;
    return 0;
}
