#pragma once

#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)

#include <gcanvas/shader_model.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <thread>

namespace gcanvas
{

class Context;
namespace shader { class RuntimeResources; }

inline constexpr std::size_t kMaxMaterialParameterBytes =
    shader::kMaxFields * shader::kMaxComponents * sizeof(float);

struct ShaderPayloads
{
    std::string_view spirv;
    std::string_view glsl410;
    std::string_view essl300;
};

// Owns immutable copies of a validated manifest, its three code payloads and
// CMeta semantic projection. Copies share immutable storage; no filesystem or
// shader compiler is needed by a consumer (including Android asset loading).
class ShaderAsset final
{
public:
    static ShaderAsset from_memory(std::string_view manifest, ShaderPayloads payloads);
    ShaderAsset(const ShaderAsset&) = default;
    ShaderAsset& operator=(const ShaderAsset&) = default;

    const shader::AssetModel& model() const noexcept;
    const shader::BindingPlan& plan(shader::Target target) const;
    std::string_view payload(shader::Target target) const;
    // Digest of the verified payloads and their runtime contracts. Host/tool
    // provenance is excluded so native caches identify actual asset content.
    std::string_view identity() const noexcept;
    // Describes the asset's canonical CPU record. A caller's native offsets
    // still come from the descriptor supplied to Material::set_parameters.
    const cmeta_data_desc& parameter_schema() const noexcept;
    std::uint64_t layout_fingerprint(shader::Target target) const;

private:
    struct Impl;
    explicit ShaderAsset(std::shared_ptr<const Impl> impl);
    std::shared_ptr<const Impl> impl_;
    friend class Material;
};

// Context-owned, immutable resource. References remain valid until that
// Context is destroyed; applications do not delete Shader/Material objects.
class Shader final
{
public:
    ~Shader() = default;
    Shader(const Shader&) = delete;
    Shader& operator=(const Shader&) = delete;

    const ShaderAsset& asset() const noexcept { return asset_; }
    const shader::BindingPlan& plan() const noexcept { return *plan_; }
    std::string_view payload() const { return asset_.payload(plan_->target); }
    std::uint64_t layout_fingerprint() const noexcept { return fingerprint_; }

private:
    Shader(Context& owner, const ShaderAsset& asset, shader::Target target);
    Context* owner_;
    ShaderAsset asset_;
    const shader::BindingPlan* plan_;
    std::uint64_t fingerprint_;
    friend class shader::RuntimeResources;
};

// Value snapshot for one enqueue operation. Backends retain only the active
// bytes in their bounded command/frame storage. Shader is pinned by Context
// ownership; native GPU storage is retained until its frame fence completes.
struct MaterialSnapshot
{
    const Shader* shader = nullptr;
    std::array<std::uint8_t, kMaxMaterialParameterBytes> parameters{};
    std::size_t parameter_size = 0;
};

// Parameters only: the Image passed to Context::draw_image is the sole source
// image binding. Named/additional image resources remain outside this profile.
class Material final
{
public:
    ~Material() = default;
    Material(const Material&) = delete;
    Material& operator=(const Material&) = delete;

    void set_parameters(const cmeta_data_desc& native_schema,
                        const void* native_record, std::size_t native_size);
    const Shader& shader() const noexcept { return *shader_; }
    MaterialSnapshot snapshot() const;

private:
    Material(Context& owner, Shader& shader, std::thread::id owner_thread);
    void require_owner_thread() const;
    Context* owner_;
    Shader* shader_;
    std::thread::id owner_thread_;
    std::array<std::uint8_t, kMaxMaterialParameterBytes> parameters_{};
    friend class shader::RuntimeResources;
};

struct ShaderRuntimeStats
{
    std::size_t shaders = 0;
    std::size_t materials = 0;
    std::uint64_t programs_created = 0;
    std::uint64_t pipelines_created = 0;
    std::uint64_t cache_hits = 0;
};

} // namespace gcanvas

#endif // GCANVAS_ENABLE_SHADER_RUNTIME
