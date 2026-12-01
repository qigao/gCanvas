#pragma once

#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)

#include <gcanvas/context.hpp>
#include <gcanvas/shader.hpp>

#include <functional>
#include <memory>
#include <thread>
#include <vector>

namespace gcanvas::shader
{

// Each backend Context owns this registry alongside its native object cache.
// Native objects are realized before resource publication; a pre-reserved
// registry makes publication non-allocating after a successful callback.
class RuntimeResources final
{
public:
    RuntimeResources(Context& owner, Target target, const ResourceLimits& limits);
    ~RuntimeResources();
    RuntimeResources(const RuntimeResources&) = delete;
    RuntimeResources& operator=(const RuntimeResources&) = delete;

    Shader& create_shader(const ShaderAsset& asset,
                          const std::function<void(const Shader&)>& realize);
    Material& create_material(Shader& shader);
    MaterialSnapshot snapshot(const Material& material) const;
    ShaderRuntimeStats stats() const;
    void require_owner_thread() const;
    void clear() noexcept;

private:
    Context* owner_;
    Target target_;
    std::size_t max_shaders_;
    std::size_t max_materials_;
    std::thread::id owner_thread_;
    std::vector<std::unique_ptr<Shader>> shaders_;
    std::vector<std::unique_ptr<Material>> materials_;
    bool realizing_ = false;
};

} // namespace gcanvas::shader

#endif // GCANVAS_ENABLE_SHADER_RUNTIME
