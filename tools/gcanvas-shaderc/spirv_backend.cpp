#include "spirv_backend.hpp"

#include <spirv-tools/libspirv.hpp>
#include <spirv_cross/spirv_glsl.hpp>

#include <array>
#include <stdexcept>
#include <string>

namespace gcanvas::shaderc
{
namespace
{

using spirv_cross::CompilerGLSL;
using spirv_cross::Resource;
using spirv_cross::SPIRType;

constexpr std::uint32_t kSpirv13 = 0x00010300U;
constexpr std::size_t kMaxSpirvWords = 1024U * 1024U;
constexpr const char* kEntry = "main";
constexpr const char* kInputName = "gcanvasUV";
constexpr const char* kOutputName = "gcanvasColor";
constexpr const char* kCombinedName = "gcanvasSourceTexture";

void require(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error(message);
}

std::string model_error(const shader::Result& result)
{
    std::string message = result.message;
    if (!result.field_id.empty())
        message += " (" + std::string(result.field_id) + ")";
    return message;
}

struct InstructionCheck
{
    std::uint32_t opcode = 0;
    const char* reason = nullptr;
};

spv_result_t check_instruction(void* data, const spv_parsed_instruction_t* instruction)
{
    auto& check = *static_cast<InstructionCheck*>(data);
    const auto opcode = static_cast<spv::Op>(instruction->opcode);
    switch (opcode)
    {
    case spv::OpKill:
    case spv::OpTerminateInvocation:
    case spv::OpDemoteToHelperInvocation:
        check.reason = "fragment coverage belongs to the renderer";
        break;
    case spv::OpImageSampleDrefImplicitLod:
    case spv::OpImageSampleDrefExplicitLod:
    case spv::OpImageSampleProjDrefImplicitLod:
    case spv::OpImageSampleProjDrefExplicitLod:
    case spv::OpImageDrefGather:
    case spv::OpImageSparseSampleDrefImplicitLod:
    case spv::OpImageSparseSampleDrefExplicitLod:
    case spv::OpImageSparseSampleProjDrefImplicitLod:
    case spv::OpImageSparseSampleProjDrefExplicitLod:
    case spv::OpImageSparseDrefGather:
        check.reason = "comparison/depth sampling is outside portable-fragment-v1";
        break;
    case spv::OpTypeFloat:
        if (instruction->num_operands != 2U ||
            instruction->words[instruction->operands[1].offset] != 32U)
            check.reason = "portable-fragment-v1 requires 32-bit floating point";
        break;
    case spv::OpDecorate:
    case spv::OpMemberDecorate:
    {
        const auto index = opcode == spv::OpDecorate ? 1U : 2U;
        if (instruction->num_operands > index &&
            instruction->words[instruction->operands[index].offset] ==
                spv::DecorationRelaxedPrecision)
            check.reason = "relaxed floating-point precision is outside portable-fragment-v1";
        break;
    }
    default:
        break;
    }
    if (!check.reason)
        return SPV_SUCCESS;
    check.opcode = instruction->opcode;
    return SPV_ERROR_INVALID_DATA;
}

void validate_spirv(const std::vector<std::uint32_t>& words)
{
    require(words.size() >= 5U && words.size() <= kMaxSpirvWords,
            "SPIR-V module is empty, truncated, or exceeds the 4 MiB profile limit");
    require(words[1] == kSpirv13, "shader asset profiles require SPIR-V version 1.3");

    spvtools::SpirvTools validator(SPV_ENV_VULKAN_1_1);
    std::string diagnostics;
    validator.SetMessageConsumer(
        [&diagnostics](spv_message_level_t, const char*, const spv_position_t& position,
                       const char* message)
        {
            diagnostics += "word " + std::to_string(position.index) + ": " + message + "\n";
        });
    const bool valid = validator.Validate(words);
    require(valid, "Vulkan 1.1 SPIR-V validation failed:\n" + diagnostics);

    // SPIRV-Tools supplies parsed instructions; no second binary parser or IR is
    // maintained here. Coverage and numeric restrictions are part of the profile.
    spvtools::Context context(SPV_ENV_VULKAN_1_1);
    InstructionCheck check;
    const auto parsed = spvBinaryParse(context.CContext(), &check, words.data(), words.size(),
                                       nullptr, check_instruction, nullptr);
    if (check.reason)
        throw std::runtime_error(std::string("Op") + spvOpcodeString(check.opcode) + ": " +
                                 check.reason);
    require(parsed == SPV_SUCCESS, "SPIRV-Tools could not inspect the validated module");
}

struct Resources
{
    Resource block;
    Resource image;
    Resource sampler;
    Resource input;
    Resource output;
};

bool float_shape(const SPIRType& type, std::uint32_t components, std::uint32_t columns = 1U)
{
    return type.basetype == SPIRType::Float && type.width == 32U &&
           type.vecsize == components && type.columns == columns && type.array.empty();
}

void require_binding(const CompilerGLSL& compiler, const Resource& resource,
                     const char* name, std::uint32_t set, std::uint32_t binding)
{
    require(compiler.get_name(resource.id) == name,
            "expected resource named " + std::string(name));
    require(compiler.has_decoration(resource.id, spv::DecorationDescriptorSet) &&
                compiler.has_decoration(resource.id, spv::DecorationBinding) &&
                compiler.get_decoration(resource.id, spv::DecorationDescriptorSet) == set &&
                compiler.get_decoration(resource.id, spv::DecorationBinding) == binding,
            std::string(name) + " has an unsupported descriptor set/binding");
    require(compiler.get_type(resource.type_id).array.empty(),
            std::string(name) + " must not be a resource array");
}

void require_interface(const CompilerGLSL& compiler, const Resource& resource,
                       std::uint32_t components, const char* description)
{
    require(float_shape(compiler.get_type(resource.type_id), components),
            std::string(description) + " has an unsupported type");
    require(compiler.has_decoration(resource.id, spv::DecorationLocation) &&
                compiler.get_decoration(resource.id, spv::DecorationLocation) == 0U,
            std::string(description) + " must use location 0");
    for (const auto decoration : {spv::DecorationComponent, spv::DecorationIndex,
                                 spv::DecorationFlat, spv::DecorationNoPerspective,
                                 spv::DecorationCentroid, spv::DecorationSample,
                                 spv::DecorationPatch})
        require(!compiler.has_decoration(resource.id, decoration),
                std::string(description) + " has an unsupported interface qualifier");
}

Resources inspect_resources(CompilerGLSL& compiler)
{
    const auto entries = compiler.get_entry_points_and_stages();
    require(entries.size() == 1U && entries.front().name == kEntry &&
                entries.front().execution_model == spv::ExecutionModelFragment,
            "expected one fragment entry named main");
    compiler.set_entry_point(kEntry, spv::ExecutionModelFragment);
    require(compiler.get_specialization_constants().empty(),
            "specialization constants are outside portable-fragment-v1");
    require(compiler.get_declared_extensions().empty(),
            "SPIR-V extensions are outside portable-fragment-v1");
    for (const auto capability : compiler.get_declared_capabilities())
        require(capability == spv::CapabilityShader,
                "SPIR-V capability " + std::to_string(capability) +
                    " is outside portable-fragment-v1");
    compiler.get_execution_mode_bitset().for_each_bit(
        [](std::uint32_t mode)
        {
            require(mode == spv::ExecutionModeOriginUpperLeft,
                    "fragment execution mode " + std::to_string(mode) +
                        " is outside portable-fragment-v1");
        });

    const auto resources = compiler.get_shader_resources();
    require(resources.uniform_buffers.size() == 1U && resources.separate_images.size() == 1U &&
                resources.separate_samplers.size() == 1U,
            "expected one material uniform block, one image, and one sampler");
    require(resources.stage_inputs.size() == 1U && resources.stage_outputs.size() == 1U,
            "expected one float2 fragment input and one float4 fragment output");
    require(resources.storage_buffers.empty() && resources.subpass_inputs.empty() &&
                resources.storage_images.empty() && resources.sampled_images.empty() &&
                resources.atomic_counters.empty() && resources.acceleration_structures.empty() &&
                resources.gl_plain_uniforms.empty() && resources.push_constant_buffers.empty() &&
                resources.shader_record_buffers.empty() && resources.builtin_inputs.empty() &&
                resources.builtin_outputs.empty(),
            "unsupported resource or builtin in portable-fragment-v1");

    Resources result{resources.uniform_buffers.front(), resources.separate_images.front(),
                     resources.separate_samplers.front(), resources.stage_inputs.front(),
                     resources.stage_outputs.front()};
    require_binding(compiler, result.block, "materialParams", 1U, 0U);
    require_binding(compiler, result.image, "sourceImage", 2U, 0U);
    require_binding(compiler, result.sampler, "sourceSampler", 2U, 1U);
    require_interface(compiler, result.input, 2U, "fragment input");
    require_interface(compiler, result.output, 4U, "fragment output");

    const auto active = compiler.get_active_interface_variables();
    for (const auto id : {result.block.id, result.image.id, result.sampler.id,
                          result.input.id, result.output.id})
        require(active.count(id) == 1U,
                "all portable-fragment-v1 interface resources must be used");

    const auto& image = compiler.get_type(result.image.type_id);
    require(image.basetype == SPIRType::Image && image.image.dim == spv::Dim2D &&
                !image.image.depth && !image.image.arrayed && !image.image.ms &&
                image.image.sampled == 1U && image.image.format == spv::ImageFormatUnknown &&
                float_shape(compiler.get_type(image.image.type), 1U),
            "sourceImage must be a non-array, non-depth, sampled float32 Texture2D");
    require(compiler.get_type(result.sampler.type_id).basetype == SPIRType::Sampler,
            "sourceSampler must be a separate sampler");
    return result;
}

struct Std140Value
{
    std::uint32_t alignment;
    std::uint32_t size;
    std::uint32_t components;
    std::uint32_t columns;
};

Std140Value std140_value(shader::ValueType type)
{
    switch (type)
    {
    case shader::ValueType::Float: return {4U, 4U, 1U, 1U};
    case shader::ValueType::Float2: return {8U, 8U, 2U, 1U};
    case shader::ValueType::Float3: return {16U, 12U, 3U, 1U};
    case shader::ValueType::Float4: return {16U, 16U, 4U, 1U};
    case shader::ValueType::Float4x4: return {16U, 64U, 4U, 4U};
    }
    throw std::runtime_error("unsupported schema field type");
}

std::uint32_t align_up(std::uint32_t value, std::uint32_t alignment)
{
    return (value + alignment - 1U) & ~(alignment - 1U);
}

shader::BlockLayout inspect_block(const CompilerGLSL& compiler, const Resource& block,
                                 const shader::Schema& schema)
{
    const auto& type = compiler.get_type(block.base_type_id);
    require(type.basetype == SPIRType::Struct && type.array.empty() &&
                type.member_types.size() == schema.field_count &&
                compiler.has_decoration(type.self, spv::DecorationBlock),
            "material block does not match the flat schema");

    std::array<std::uint32_t, shader::kMaxFields> expected_offsets{};
    std::uint32_t end = 0;
    for (std::size_t i = 0; i < schema.field_count; ++i)
    {
        const auto value = std140_value(schema.fields[i].type);
        expected_offsets[i] = align_up(end, value.alignment);
        end = expected_offsets[i] + value.size;
    }

    shader::BlockLayout layout;
    layout.field_count = schema.field_count;
    std::array<bool, shader::kMaxFields> found{};
    for (std::uint32_t member = 0; member < type.member_types.size(); ++member)
    {
        const auto& name = compiler.get_member_name(type.self, member);
        std::size_t index = schema.field_count;
        for (std::size_t i = 0; i < schema.field_count; ++i)
            if (schema.fields[i].name == name)
                index = i;
        require(index != schema.field_count && !found[index],
                "unexpected or duplicate reflected material field: " + name);
        found[index] = true;

        const auto value = std140_value(schema.fields[index].type);
        const auto& member_type = compiler.get_type(type.member_types[member]);
        require(float_shape(member_type, value.components, value.columns) && !member_type.pointer,
                "reflected material type disagrees with schema: " + name);
        require(compiler.has_member_decoration(type.self, member, spv::DecorationOffset),
                "material field has no physical offset: " + name);
        const auto offset = compiler.type_struct_member_offset(type, member);
        require(offset == expected_offsets[index] &&
                    compiler.get_declared_struct_member_size(type, member) == value.size,
                "material field cannot be represented by portable std140: " + name);

        auto& field = layout.fields[index];
        field.id = schema.fields[index].id;
        field.offset = offset;
        if (value.columns != 1U)
        {
            require(compiler.has_member_decoration(type.self, member, spv::DecorationMatrixStride) &&
                        compiler.has_member_decoration(type.self, member, spv::DecorationColMajor) &&
                        !compiler.has_member_decoration(type.self, member, spv::DecorationRowMajor),
                    "material matrix must have Slang row-major / SPIR-V column-major layout: " + name);
            field.matrix_stride = compiler.type_struct_member_matrix_stride(type, member);
            require(field.matrix_stride == 16U, "unsupported material matrix stride: " + name);
            field.matrix_major = shader::MatrixMajor::Column;
            // Slang's logical axes are transposed in SPIR-V/GLSL. This is
            // independent of the physical ColMajor decoration above.
            field.matrix_transposed = true;
        }
        else
        {
            require(!compiler.has_member_decoration(type.self, member, spv::DecorationMatrixStride) &&
                        !compiler.has_member_decoration(type.self, member, spv::DecorationRowMajor) &&
                        !compiler.has_member_decoration(type.self, member, spv::DecorationColMajor),
                    "non-matrix material field has matrix layout decorations: " + name);
        }
    }

    const auto extent = compiler.get_declared_struct_size(type);
    require(extent == end && extent <= shader::kMaxBlockBytes,
            "material block extent disagrees with its reflected std140 fields");
    // SPIR-V has no block-size decoration. Cross reports the final member's
    // extent; std140 rounds the containing block allocation to its 16-byte
    // structure alignment. This includes tail padding for scalar/vector tails.
    layout.size = align_up(static_cast<std::uint32_t>(extent), 16U);
    require(layout.size <= shader::kMaxBlockBytes, "material block exceeds the profile limit");
    return layout;
}

void validate_plan(const shader::Schema& schema, const shader::BindingPlan& plan)
{
    const auto result = shader::validate_binding_plan(schema, plan);
    require(static_cast<bool>(result), "invalid reflected binding plan: " + model_error(result));
}

CompiledTarget compile_target(const std::vector<std::uint32_t>& words,
                              const shader::Schema& schema, std::string_view image_id,
                              std::string_view sampler_id, shader::Target target,
                              std::string_view profile)
{
    try
    {
        // Each target owns its compiler and is reflected independently after
        // that target's transformations. No Vulkan plan is copied into GL.
        CompilerGLSL compiler(words);
        const auto resources = inspect_resources(compiler);
        CompiledTarget output;
        auto& plan = output.plan;
        plan.target = target;
        plan.profile = profile;
        plan.entry = kEntry;
        plan.texture.image_id = image_id;
        plan.texture.sampler_id = sampler_id;
        plan.texture.image_name = compiler.get_name(resources.image.id);
        plan.texture.sampler_name = compiler.get_name(resources.sampler.id);

        if (target == shader::Target::Vulkan)
        {
            plan.block = inspect_block(compiler, resources.block, schema);
            plan.block.name = compiler.get_name(resources.block.base_type_id);
            plan.block.set = compiler.get_decoration(resources.block.id, spv::DecorationDescriptorSet);
            plan.block.binding = compiler.get_decoration(resources.block.id, spv::DecorationBinding);
            plan.texture.image_set = compiler.get_decoration(resources.image.id, spv::DecorationDescriptorSet);
            plan.texture.image_binding = compiler.get_decoration(resources.image.id, spv::DecorationBinding);
            plan.texture.sampler_set = compiler.get_decoration(resources.sampler.id, spv::DecorationDescriptorSet);
            plan.texture.sampler_binding = compiler.get_decoration(resources.sampler.id, spv::DecorationBinding);
        }
        else
        {
            // Prove the input layout independently, then repeat reflection
            // after remapping and final GLSL emission below.
            inspect_block(compiler, resources.block, schema);
            auto options = compiler.get_common_options();
            options.es = target == shader::Target::OpenGLES300;
            options.version = options.es ? 300U : 410U;
            options.enable_420pack_extension = false;
            options.emit_line_directives = false;
            options.fragment.default_float_precision = CompilerGLSL::Options::Highp;
            options.fragment.default_int_precision = CompilerGLSL::Options::Highp;
            compiler.set_common_options(options);
            compiler.set_name(resources.input.id, kInputName);
            compiler.set_name(resources.output.id, kOutputName);

            require(compiler.build_dummy_sampler_for_combined_images() == 0U,
                    "samplerless image operations are outside portable-fragment-v1");
            compiler.build_combined_image_samplers();
            const auto& combined = compiler.get_combined_image_samplers();
            require(combined.size() == 1U && combined.front().image_id == resources.image.id &&
                        combined.front().sampler_id == resources.sampler.id,
                    "expected exactly one image/sampler combination");
            const auto combined_id = combined.front().combined_id;
            compiler.set_name(combined_id, kCombinedName);
            for (const auto id : std::array<spirv_cross::ID, 4>{resources.block.id, resources.image.id,
                                                               resources.sampler.id, combined_id})
            {
                compiler.unset_decoration(id, spv::DecorationDescriptorSet);
                compiler.unset_decoration(id, spv::DecorationBinding);
            }

            output.source = compiler.compile();
            require(compiler.get_required_extensions().empty(),
                    "generated GLSL requires extensions outside the core target profile");
            require(!compiler.variable_is_depth_or_compare(combined_id),
                    "generated sampler unexpectedly requires comparison/depth sampling");
            require(compiler.get_name(resources.input.id) == kInputName &&
                        compiler.get_name(resources.output.id) == kOutputName &&
                        compiler.get_cleansed_entry_point_name(kEntry, spv::ExecutionModelFragment) == kEntry,
                    "generated GLSL changed the fixed fragment interface");

            const auto final_resources = compiler.get_shader_resources();
            require(final_resources.uniform_buffers.size() == 1U &&
                        final_resources.uniform_buffers.front().id == resources.block.id &&
                        final_resources.sampled_images.size() == 1U &&
                        final_resources.sampled_images.front().id == combined_id,
                    "generated GLSL resource interface disagrees with remapping");
            plan.block = inspect_block(compiler, final_resources.uniform_buffers.front(), schema);
            plan.block.name = compiler.get_remapped_declared_block_name(resources.block.id);
            plan.texture.combined_name = compiler.get_name(combined_id);
            require(!plan.block.name.empty() && !plan.texture.combined_name.empty(),
                    "generated GLSL has unnamed material resources");
            // GL profiles bind the block by its final name at uniform-block
            // slot 0, and the combined sampler by its final name at unit 0.
            // Original Vulkan descriptors remain solely in the Vulkan plan.
        }
        validate_plan(schema, plan);
        return output;
    }
    catch (const std::exception& error)
    {
        throw std::runtime_error(std::string(shader::target_name(target)) + ": " + error.what());
    }
}

Resource inspect_renderer_vertex(CompilerGLSL& compiler, bool storage)
{
    const auto entries = compiler.get_entry_points_and_stages();
    require(entries.size() == 1U && entries.front().name == kEntry &&
                entries.front().execution_model == spv::ExecutionModelVertex,
            "renderer-image-vertex-v1 requires one vertex entry named main");
    compiler.set_entry_point(kEntry, spv::ExecutionModelVertex);
    require(compiler.get_specialization_constants().empty() &&
                compiler.get_declared_extensions().empty(),
            "renderer vertex extensions/specializations are unsupported");
    for (const auto capability : compiler.get_declared_capabilities())
        require(capability == spv::CapabilityShader,
                "renderer vertex requires raw SV_VulkanVertexID/SV_VulkanInstanceID without extra capabilities");
    compiler.get_execution_mode_bitset().for_each_bit([](std::uint32_t) {
        throw std::runtime_error("renderer vertex execution modes are unsupported");
    });
    const auto resources = compiler.get_shader_resources();
    require(resources.uniform_buffers.size() == (storage ? 0U : 1U) &&
                resources.storage_buffers.size() == (storage ? 1U : 0U) &&
                resources.stage_inputs.empty() && resources.stage_outputs.size() == 1U &&
                resources.separate_images.empty() && resources.separate_samplers.empty() &&
                resources.subpass_inputs.empty() && resources.storage_images.empty() &&
                resources.sampled_images.empty() && resources.atomic_counters.empty() &&
                resources.acceleration_structures.empty() && resources.gl_plain_uniforms.empty() &&
                resources.push_constant_buffers.empty() && resources.shader_record_buffers.empty(),
            "renderer vertex has an unsupported resource interface");
    require_interface(compiler, resources.stage_outputs.front(), 2U, "renderer UV output");
    require(resources.builtin_inputs.size() == (storage ? 2U : 1U) &&
                resources.builtin_outputs.size() == 1U &&
                resources.builtin_outputs.front().builtin == spv::BuiltInPosition,
            "renderer vertex has unexpected builtins");
    bool vertex = false, instance = false;
    for (const auto& input : resources.builtin_inputs)
    {
        if (input.builtin == spv::BuiltInVertexIndex) vertex = true;
        else if (input.builtin == spv::BuiltInInstanceIndex && storage) instance = true;
        else throw std::runtime_error("renderer vertex must use raw vertex/instance indexes");
    }
    require(vertex && instance == storage, "renderer vertex raw index interface is incomplete");
    const auto block = storage ? resources.storage_buffers.front() : resources.uniform_buffers.front();
    require_binding(compiler, block, storage ? "rendererRecords" : "rendererRecord", 0U, 0U);
    const auto& block_type = compiler.get_type(block.base_type_id);
    const SPIRType* record = &block_type;
    if (storage)
    {
        require(block_type.member_types.size() == 1U &&
                    compiler.type_struct_member_offset(block_type, 0U) == 0U &&
                    compiler.type_struct_member_array_stride(block_type, 0U) == 128U,
                "renderer storage must be one tightly packed 128-byte record array");
        record = &compiler.get_type(block_type.member_types.front());
        require(record->array.size() == 1U && record->array.front() == 0U,
                "renderer storage must use a runtime record array");
    }
    constexpr std::array<const char*, 8> names = {
        "color", "vertices0", "vertices1", "radii", "draw", "uvs", "stroke", "effects"};
    require(record->basetype == SPIRType::Struct && record->member_types.size() == names.size() &&
                compiler.get_declared_struct_size(*record) == 128U,
            "renderer record must contain exactly eight float4 slots");
    for (std::uint32_t i = 0; i < names.size(); ++i)
        require(compiler.get_member_name(record->self, i) == names[i] &&
                    float_shape(compiler.get_type(record->member_types[i]), 4U) &&
                    compiler.type_struct_member_offset(*record, i) == i * 16U,
                "renderer record field layout differs from uniform_rect");
    return block;
}

std::string emit_renderer_glsl(const std::vector<std::uint32_t>& words, bool es)
{
    CompilerGLSL compiler(words);
    const auto block = inspect_renderer_vertex(compiler, false);
    auto options = compiler.get_common_options();
    options.version = es ? 300U : 410U;
    options.es = es;
    options.enable_420pack_extension = false;
    options.emit_line_directives = false;
    compiler.set_common_options(options);
    compiler.set_name(block.base_type_id, "gcanvasRenderer");
    compiler.set_name(compiler.get_shader_resources().stage_outputs.front().id, kInputName);
    compiler.unset_decoration(block.id, spv::DecorationDescriptorSet);
    compiler.unset_decoration(block.id, spv::DecorationBinding);
    const auto result = compiler.compile();
    require(compiler.get_required_extensions().empty() &&
                compiler.get_remapped_declared_block_name(block.id) == "gcanvasRenderer",
            "renderer GLSL changed its block name or requires an unsupported extension");
    return result;
}

} // namespace

CompiledModule compile_spirv(const std::vector<std::uint32_t>& words,
                             const shader::Schema& schema,
                             std::string_view image_id,
                             std::string_view sampler_id, std::string_view profile)
{
    require(shader::supported_fragment_profile(profile), "unsupported fragment profile");
    const auto valid_schema = shader::validate_schema(schema);
    require(static_cast<bool>(valid_schema), "invalid shader schema: " + model_error(valid_schema));
    validate_spirv(words);
    CompiledModule result;
    result.vulkan = compile_target(words, schema, image_id, sampler_id, shader::Target::Vulkan, profile);
    result.glsl410 = compile_target(words, schema, image_id, sampler_id, shader::Target::OpenGL410, profile);
    result.essl300 = compile_target(words, schema, image_id, sampler_id, shader::Target::OpenGLES300, profile);
    return result;
}

RendererVertex compile_renderer_vertex(const std::vector<std::uint32_t>& vulkan,
                                       const std::vector<std::uint32_t>& uniform)
{
    validate_spirv(vulkan);
    validate_spirv(uniform);
    CompilerGLSL compiler(vulkan);
    inspect_renderer_vertex(compiler, true);
    return {emit_renderer_glsl(uniform, false), emit_renderer_glsl(uniform, true)};
}

} // namespace gcanvas::shaderc
