#pragma once

#include <cmeta/data_reflect.h>
#include <cmeta/fixed_array.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace gcanvas::shader
{

inline constexpr std::uint32_t kAssetAbi = 1;
inline constexpr const char* kPortableFragmentProfile = "portable-fragment-v1";
// Associated-color intermediate pass, not an ordinary Image material.
inline constexpr const char* kPortableLayerFilterProfile = "portable-layer-filter-v1";

inline bool supported_fragment_profile(std::string_view profile) noexcept
{
    return profile == kPortableFragmentProfile || profile == kPortableLayerFilterProfile;
}
inline constexpr std::size_t kMaxFields = 16;
inline constexpr std::size_t kMaxComponents = 16;
inline constexpr std::size_t kMaxBlockBytes = 16384;
inline constexpr std::size_t kMaxIdentifierBytes = 128;
inline constexpr std::size_t kMaxManifestBytes = 1048576;

// This first profile admits a flat material block, 1..16 binary32 scalar,
// vector or 4x4 matrix fields, and one sampled 2D image/sampler pair. Its
// emitted fragment entry is main; std140 matrix storage is Column with
// transposed logical axes and stride 16. Other shapes/versions fail closed.

using Float2 = float[2];
using Float3 = float[3];
using Float4 = float[4];
// Element [row * 4 + column] is the semantic matrix element (row, column).
using Float4x4 = float[16];

CMETA_DEFINE_FIXED_ARRAY(Float2, Float2, float, 2, &cmeta_data_float,
                        "gcanvas.shader.float2", "shader float2");
CMETA_DEFINE_FIXED_ARRAY(Float3, Float3, float, 3, &cmeta_data_float,
                        "gcanvas.shader.float3", "shader float3");
CMETA_DEFINE_FIXED_ARRAY(Float4, Float4, float, 4, &cmeta_data_float,
                        "gcanvas.shader.float4", "shader float4");
CMETA_DEFINE_FIXED_ARRAY(Float4x4, Float4x4, float, 16, &cmeta_data_float,
                        "gcanvas.shader.float4x4.row_major", "row-major shader float4x4");

enum class ValueType : std::uint8_t
{
    Float,
    Float2,
    Float3,
    Float4,
    Float4x4,
};

enum class Target : std::uint8_t
{
    Vulkan,
    OpenGL410,
    OpenGLES300,
};

enum class MatrixMajor : std::uint8_t
{
    None,
    Row,
    Column,
};

enum class Status : std::uint8_t
{
    Ok,
    InvalidArgument,
    InvalidSchema,
    UnsupportedProfile,
    UnsupportedType,
    InvalidBindingPlan,
    TypeMismatch,
    BufferTooSmall,
    InvalidJson,
};

// Error text and field identity borrow literals or input strings until the
// failing operation's inputs change. Packing never allocates error strings.
struct Result
{
    Status status = Status::Ok;
    const char* message = "";
    std::string_view field_id{};

    explicit operator bool() const noexcept { return status == Status::Ok; }
};

struct Field
{
    std::string name;
    std::string id;
    ValueType type = ValueType::Float;
    std::array<float, kMaxComponents> defaults{};
};

struct Schema
{
    std::string id;
    // Generated into gcanvas::generated. C++/Slang keywords, std, CMeta
    // helper prefixes and the SDK's known conflicting macros are reserved.
    std::string cpp_name;
    std::array<Field, kMaxFields> fields{};
    std::size_t field_count = 0;
};

struct FieldLayout
{
    std::string id;
    std::uint32_t offset = 0;
    std::uint32_t matrix_stride = 0;
    MatrixMajor matrix_major = MatrixMajor::None;
    // Compiler lowering can transpose logical axes independently of storage
    // major order. Both facts are needed to pack a semantic host matrix.
    bool matrix_transposed = false;
};

struct BlockLayout
{
    std::string name;
    std::uint32_t size = 0;
    std::uint32_t set = 0;
    std::uint32_t binding = 0;
    std::array<FieldLayout, kMaxFields> fields{};
    std::size_t field_count = 0;
};

// Image/sampler identity remains independent of target resource slots. For GL
// profiles combined_name names the sampler in the final emitted source.
struct TextureBinding
{
    std::string image_id;
    std::string sampler_id;
    std::string image_name;
    std::string sampler_name;
    std::string combined_name;
    std::uint32_t image_set = 0;
    std::uint32_t image_binding = 0;
    std::uint32_t sampler_set = 0;
    std::uint32_t sampler_binding = 0;
    std::uint32_t texture_unit = 0;
};

struct BindingPlan
{
    std::uint32_t asset_abi = kAssetAbi;
    std::string profile = kPortableFragmentProfile;
    Target target = Target::Vulkan;
    std::string entry;
    BlockLayout block;
    TextureBinding texture;
};

struct AssetModel
{
    Schema schema;
    std::array<BindingPlan, 3> targets{};
    std::size_t target_count = 0;
};

std::size_t component_count(ValueType type) noexcept;
const char* value_type_name(ValueType type) noexcept;
const cmeta_data_desc* value_descriptor(ValueType type) noexcept;
const char* target_name(Target target) noexcept;

Result validate_schema(const Schema& schema) noexcept;
Result validate_binding_plan(const Schema& schema, const BindingPlan& plan) noexcept;

// Input is bounded to kMaxManifestBytes. Parsing owns strings in the output;
// failure leaves it unchanged. Only the model projection is consumed, leaving
// compiler provenance and code payloads to the asset/compiler layer.
Result parse_schema_json(std::string_view json, Schema& output);
Result parse_manifest_json(std::string_view json, AssetModel& output);

// Fingerprints use CMeta's canonical builder with a versioned shader-domain
// projection. Native offsets, addresses, names and padding are excluded.
// Full validated metadata remains authoritative; a hash alone is not proof.
Result schema_fingerprint(const Schema& schema, std::uint64_t& output) noexcept;
Result binding_fingerprint(const Schema& schema, const BindingPlan& plan,
                           std::uint64_t& output) noexcept;

// Native records/descriptors from cmeta_reflect_data/value and output are
// borrowed for this call; callers
// serialize mutation of the record. Supported fields use the canonical CMeta
// descriptors above. No allocation, host/GPU bulk memcpy, or partial writes on
// failure: validation and a bounded scalar snapshot precede output mutation.
// output_size may exceed block.size; trailing output bytes remain untouched.
// Native input and output may overlap. Output must not overlap schema, plan or
// descriptor metadata; callers keep those objects immutable for the call.
// Complexity is O(field_count^2 + scalar_count), bounded by 16/256 respectively.
Result pack_parameters(const Schema& schema, const BindingPlan& plan,
                       const cmeta_data_desc& native_schema,
                       const void* native_record, std::size_t native_size,
                       void* output, std::size_t output_size) noexcept;

} // namespace gcanvas::shader
