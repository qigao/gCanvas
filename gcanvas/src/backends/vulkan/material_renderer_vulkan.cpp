#include "context_impl_vulkan.hpp"

#ifdef GCANVAS_ENABLE_SHADER_RUNTIME

#include "../../shader_builtins.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace gcanvas
{
namespace
{

using Pipeline = ContextImplVulkan::image_pipeline_resources;

template <class T>
void reserve_command(std::vector<T>& values, std::size_t limit)
{
    if (values.size() < values.capacity()) return;
    const auto growth = (std::max)(values.capacity() / 2U, std::size_t{1});
    const auto capacity = values.capacity() > limit - (std::min)(limit, growth)
        ? limit : values.capacity() + growth;
    values.reserve((std::min)(limit, (std::max)(values.size() + 1U, capacity)));
}

void destroy_pipeline(VkDevice device, Pipeline& value) noexcept
{
    if (value.clipped != VK_NULL_HANDLE) vkDestroyPipeline(device, value.clipped, nullptr);
    if (value.regular != VK_NULL_HANDLE) vkDestroyPipeline(device, value.regular, nullptr);
    if (value.fragment != VK_NULL_HANDLE) vkDestroyShaderModule(device, value.fragment, nullptr);
    value.clipped = value.regular = VK_NULL_HANDLE;
    value.fragment = VK_NULL_HANDLE;
}

bool same_schema(const shader::Schema& a, const shader::Schema& b)
{
    if (a.id != b.id || a.cpp_name != b.cpp_name || a.field_count != b.field_count) return false;
    for (std::size_t i = 0; i < a.field_count; ++i)
        if (a.fields[i].id != b.fields[i].id || a.fields[i].name != b.fields[i].name ||
            a.fields[i].type != b.fields[i].type || a.fields[i].defaults != b.fields[i].defaults)
            return false;
    return true;
}

bool same_plan(const shader::BindingPlan& a, const shader::BindingPlan& b)
{
    if (a.asset_abi != b.asset_abi || a.profile != b.profile || a.target != b.target ||
        a.entry != b.entry || a.block.name != b.block.name || a.block.size != b.block.size ||
        a.block.set != b.block.set || a.block.binding != b.block.binding ||
        a.block.field_count != b.block.field_count) return false;
    for (std::size_t i = 0; i < a.block.field_count; ++i)
    {
        const auto& x = a.block.fields[i];
        const auto& y = b.block.fields[i];
        if (std::tie(x.id, x.offset, x.matrix_stride, x.matrix_major, x.matrix_transposed) !=
            std::tie(y.id, y.offset, y.matrix_stride, y.matrix_major, y.matrix_transposed)) return false;
    }
    const auto& x = a.texture;
    const auto& y = b.texture;
    return std::tie(x.image_id, x.sampler_id, x.image_name, x.sampler_name, x.combined_name,
                    x.image_set, x.image_binding, x.sampler_set, x.sampler_binding, x.texture_unit) ==
           std::tie(y.image_id, y.sampler_id, y.image_name, y.sampler_name, y.combined_name,
                    y.image_set, y.image_binding, y.sampler_set, y.sampler_binding, y.texture_unit);
}

VkShaderModule shader_module(VkDevice device, const std::uint32_t* words, std::size_t count)
{
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = count * sizeof(std::uint32_t);
    info.pCode = words;
    VkShaderModule module = VK_NULL_HANDLE;
    vku::err_check(vkCreateShaderModule(device, &info, nullptr, &module));
    return module;
}

VkPipeline create_image_pipeline(VkDevice device, VkRenderPass render_pass,
                                 VkPipelineLayout layout, VkShaderModule vertex,
                                 VkShaderModule fragment, bool clipped,
                                 TargetAlphaMode target_alpha, bool associated_source = false)
{
    std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
    for (auto& stage : stages)
    {
        stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stage.pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment;
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkViewport viewport{};
    viewport.width = viewport.height = viewport.maxDepth = 1.0f;
    VkRect2D scissor{{0, 0}, {1, 1}};
    VkPipelineViewportStateCreateInfo view{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    view.viewportCount = view.scissorCount = 1;
    view.pViewports = &viewport;
    view.pScissors = &scissor;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.blendEnable = VK_TRUE;
    attachment.srcColorBlendFactor = associated_source
        ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_SRC_ALPHA;
    attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    attachment.colorBlendOp = VK_BLEND_OP_ADD;
    // The fixed Context target mode participates in every pipeline creation.
    // Shader/Material results still use straight RGBA; the capture attachment
    // stores associated RGB with source-over alpha, not accumulated alpha.
    attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    attachment.dstAlphaBlendFactor = target_alpha == TargetAlphaMode::PremultipliedSourceOver
        ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
    attachment.alphaBlendOp = VK_BLEND_OP_ADD;
    attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &attachment;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthCompareOp = VK_COMPARE_OP_ALWAYS;
    depth.stencilTestEnable = clipped ? VK_TRUE : VK_FALSE;
    depth.front.compareOp = VK_COMPARE_OP_EQUAL;
    depth.front.failOp = depth.front.depthFailOp = depth.front.passOp = VK_STENCIL_OP_KEEP;
    depth.front.compareMask = depth.front.reference = 0x02;
    depth.back = depth.front;
    const VkDynamicState states[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = states;
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount = static_cast<std::uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &view;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = layout;
    info.renderPass = render_pass;
    VkPipeline pipeline = VK_NULL_HANDLE;
    vku::err_check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline));
    return pipeline;
}

} // namespace

void ContextImplVulkan::initialize_material_runtime()
{
    auto registry = std::make_unique<shader::RuntimeResources>(*this, shader::Target::Vulkan,
                                                               _resource_limits);
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(VulkanSharedInfo::getInstance()->bestPhysicalDevice, &properties);
    material_alignment_ = (std::max)(VkDeviceSize{1}, properties.limits.minUniformBufferOffsetAlignment);
    if (material_alignment_ > (std::numeric_limits<std::uint32_t>::max)() ||
        properties.limits.maxUniformBufferRange < kMaxMaterialParameterBytes)
        throw std::runtime_error("Vulkan material uniform limits do not support the shader profile");
    const VkDevice device = VulkanSharedInfo::getInstance()->device;
    std::array<VkDescriptorSetLayout, 3> layouts{};
    const auto create = [&](std::size_t index, const VkDescriptorSetLayoutBinding* bindings,
                            std::uint32_t count)
    {
        VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        info.bindingCount = count;
        info.pBindings = bindings;
        vku::err_check(vkCreateDescriptorSetLayout(device, &info, nullptr, &layouts[index]));
    };
    try
    {
        VkDescriptorSetLayoutBinding renderer{};
        renderer.binding = 0;
        renderer.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        renderer.descriptorCount = 1;
        renderer.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
        create(0, &renderer, 1);
        VkDescriptorSetLayoutBinding material{};
        material.binding = 0;
        material.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        material.descriptorCount = 1;
        material.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        create(1, &material, 1);
        std::array<VkDescriptorSetLayoutBinding, 2> texture{};
        texture[0].binding = 0;
        texture[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        texture[1].binding = 1;
        texture[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        for (auto& binding : texture)
        {
            binding.descriptorCount = 1;
            binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        }
        create(2, texture.data(), static_cast<std::uint32_t>(texture.size()));
    }
    catch (...)
    {
        for (auto layout : layouts)
            if (layout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, layout, nullptr);
        throw;
    }
    image_renderer_layout_ = layouts[0];
    image_material_layout_ = layouts[1];
    image_texture_layout_ = layouts[2];
    shader_runtime_ = std::move(registry);
}

ContextImplVulkan::image_pipeline_resources& ContextImplVulkan::image_pipeline(
    const Shader& shader, TargetAlphaMode mode)
{
    // Context-local pipeline variants include the actual destination alpha
    // mode; a straight-output shader is shared semantically, not its blend state.
    const auto key = std::make_tuple(std::string(shader.asset().identity()),
                                     shader.layout_fingerprint(), mode);
    const auto found = image_pipelines_.find(key);
    if (found != image_pipelines_.end())
    {
        if (found->second.payload != shader.payload() ||
            !same_schema(found->second.schema, shader.asset().model().schema) ||
            !same_plan(found->second.plan, shader.plan()))
            throw std::invalid_argument("Vulkan shader cache identity has different code or layout metadata");
        ++image_cache_hits_;
        return found->second;
    }
    const VkDevice device = VulkanSharedInfo::getInstance()->device;
    if (image_pipeline_layout_ == VK_NULL_HANDLE)
    {
        const VkDescriptorSetLayout layouts[] = {image_renderer_layout_, image_material_layout_,
                                                 image_texture_layout_};
        VkPipelineLayoutCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        info.setLayoutCount = 3;
        info.pSetLayouts = layouts;
        vku::err_check(vkCreatePipelineLayout(device, &info, nullptr, &image_pipeline_layout_));
    }
    if (image_vertex_module_ == VK_NULL_HANDLE)
    {
        const auto& words = shader::renderer_image_vertex_spirv();
        image_vertex_module_ = shader_module(device, words.data(), words.size());
    }
    Pipeline candidate;
    candidate.payload = shader.payload();
    candidate.schema = shader.asset().model().schema;
    candidate.plan = shader.plan();
    std::vector<std::uint32_t> words(candidate.payload.size() / sizeof(std::uint32_t));
    if (words.empty() || words.size() * sizeof(std::uint32_t) != candidate.payload.size())
        throw std::invalid_argument("Vulkan shader payload is not aligned SPIR-V");
    std::memcpy(words.data(), candidate.payload.data(), candidate.payload.size());
    try
    {
        candidate.fragment = shader_module(device, words.data(), words.size());
        candidate.regular = create_image_pipeline(device, renderPass, image_pipeline_layout_,
                                                   image_vertex_module_, candidate.fragment,
                                                   false, mode);
        candidate.clipped = create_image_pipeline(device, renderPass, image_pipeline_layout_,
                                                   image_vertex_module_, candidate.fragment,
                                                   true, mode);
        const auto inserted = image_pipelines_.emplace(key, std::move(candidate));
        ++image_programs_created_;
        image_pipelines_created_ += 2;
        return inserted.first->second;
    }
    catch (...)
    {
        destroy_pipeline(device, candidate);
        throw;
    }
}

Shader& ContextImplVulkan::create_shader(const ShaderAsset& asset)
{
    return shader_runtime_->create_shader(asset, [this](const Shader& shader) { image_pipeline(shader); });
}

Material& ContextImplVulkan::create_material(Shader& shader)
{
    return shader_runtime_->create_material(shader);
}

ShaderRuntimeStats ContextImplVulkan::shader_runtime_stats() const
{
    auto stats = shader_runtime_->stats();
    stats.programs_created = image_programs_created_;
    stats.pipelines_created = image_pipelines_created_;
    stats.cache_hits = image_cache_hits_;
    return stats;
}

void ContextImplVulkan::draw_image(float x, float y, float width, float height, Image& image,
                                  Material& material, const Transform& transform)
{
    draw_image(x, y, width, height, image, material, 0.0f, 0.0f,
                static_cast<float>(image.get_width()), static_cast<float>(image.get_height()), transform);
}

void ContextImplVulkan::draw_image(float x, float y, float width, float height, Image& image,
                                  Material& material, float src_x, float src_y,
                                  float src_width, float src_height, const Transform& transform)
{
    const auto snapshot = shader_runtime_->snapshot(material);
    enqueue_material_image(x, y, width, height, image, snapshot, src_x, src_y,
                            src_width, src_height, transform);
}

void ContextImplVulkan::enqueue_default_image(float x, float y, float width, float height,
                                              Image& image, bool tint, float src_x, float src_y,
                                              float src_width, float src_height,
                                              const Transform& transform)
{
    shader_runtime_->require_owner_thread();
    validate_resource(image);
    if (default_image_material_ == nullptr)
    {
        if (default_image_shader_ == nullptr)
            default_image_shader_ = &create_shader(shader::default_image_asset());
        default_image_material_ = &create_material(*default_image_shader_);
    }
    shader::set_default_image_tint(*default_image_material_,
                                   tint ? _fill_color : color(255, 255, 255, 255));
    const auto snapshot = shader_runtime_->snapshot(*default_image_material_);
    enqueue_material_image(x, y, width, height, image, snapshot, src_x, src_y,
                            src_width, src_height, transform);
}

void ContextImplVulkan::enqueue_material_image(float x, float y, float width, float height,
                                               Image& image, const MaterialSnapshot& snapshot,
                                               float src_x, float src_y, float src_width,
                                               float src_height, const Transform& transform)
{
    shader_runtime_->require_owner_thread();
    validate_resource(image);
    const auto quad = make_image_quad(x, y, width, height, transform);
    if (!std::isfinite(src_x) || !std::isfinite(src_y) || !std::isfinite(src_width) ||
        !std::isfinite(src_height) || !std::isfinite(src_x + src_width) || !std::isfinite(src_y + src_height))
        throw std::invalid_argument("Vulkan image crop bounds must be finite");
    if (width == 0.0f || height == 0.0f) return;
    if (material_image_draws_.size() >= _resource_limits.max_material_draws ||
        storage.size() >= uniform_rect_capacity)
        throw std::length_error("Vulkan material image draw limit reached");
    if (!snapshot.shader || snapshot.parameter_size == 0 ||
        snapshot.parameter_size > snapshot.parameters.size() ||
        snapshot.parameter_size != snapshot.shader->plan().block.size)
        throw std::logic_error("Vulkan material snapshot violates the shader binding plan");
    const VkDeviceSize offset = (material_parameters_.size() + material_alignment_ - 1U) /
                                material_alignment_ * material_alignment_;
    const VkDeviceSize end = offset + snapshot.parameter_size;
    if (end > (std::numeric_limits<std::uint32_t>::max)() ||
        end > (std::numeric_limits<std::size_t>::max)())
        throw std::length_error("Vulkan material uniform arena exceeds dynamic offset limits");

    // Prepare all allocations before publishing the paired geometry/command.
    reserve_command(storage, uniform_rect_capacity);
    reserve_command(material_image_draws_, (std::min)(uniform_rect_capacity,
                                                     _resource_limits.max_material_draws));
    material_parameters_.resize(static_cast<std::size_t>(end), 0);
    std::memcpy(material_parameters_.data() + offset, snapshot.parameters.data(), snapshot.parameter_size);
    uniform_rect record{};
    record.vertices[0] = quad.top_left;
    record.vertices[1] = quad.top_right;
    record.vertices[2] = quad.bottom_left;
    record.vertices[3] = quad.bottom_right;
    record.resolution = quad.resolution;
    record.uvs[0] = vec2(src_x / image.get_width(), src_y / image.get_height());
    record.uvs[1] = vec2((src_x + src_width) / image.get_width(),
                          (src_y + src_height) / image.get_height());
    const auto index = static_cast<std::uint32_t>(storage.size());
    storage.push_back(record);
    material_image_draws_.push_back({index, static_cast<std::uint32_t>(offset), snapshot.shader,
                                     static_cast<ImageImplVulkan*>(&image)});
}

std::uint32_t ContextImplVulkan::enqueue_layer_composite(float opacity, std::size_t target)
{
    if (material_image_draws_.size() >= _resource_limits.max_material_draws ||
        storage.size() >= uniform_rect_capacity)
        throw std::length_error("Vulkan layer composite draw limit exceeded");

    // The existing default-image fragment multiplies all four channels by
    // tint. Here tint is group opacity, and a private associated-source
    // pipeline uses ONE rather than SRC_ALPHA. No ordinary Image is exposed.
    if (!default_image_material_)
    {
        if (!default_image_shader_)
            default_image_shader_ = &create_shader(shader::default_image_asset());
        default_image_material_ = &create_material(*default_image_shader_);
    }
    shader::set_default_image_tint(*default_image_material_,
        color(opacity, opacity, opacity, opacity));
    const auto snapshot = shader_runtime_->snapshot(*default_image_material_);
    if (snapshot.shader != default_image_shader_ || snapshot.parameter_size == 0 ||
        snapshot.parameter_size > snapshot.parameters.size() ||
        snapshot.parameter_size != snapshot.shader->plan().block.size)
        throw std::logic_error("Vulkan layer composite parameter ABI mismatch");

    const VkDeviceSize offset = (material_parameters_.size() + material_alignment_ - 1U) /
                                material_alignment_ * material_alignment_;
    const VkDeviceSize end = offset + snapshot.parameter_size;
    if (end > (std::numeric_limits<std::uint32_t>::max)() ||
        end > (std::numeric_limits<std::size_t>::max)())
        throw std::length_error("Vulkan layer composite uniform offset exceeded");
    reserve_command(storage, uniform_rect_capacity);
    reserve_command(material_image_draws_, (std::min)(uniform_rect_capacity,
                                                      _resource_limits.max_material_draws));
    material_parameters_.resize(static_cast<std::size_t>(end), 0);
    std::memcpy(material_parameters_.data() + offset, snapshot.parameters.data(),
                snapshot.parameter_size);
    // Physical full-target quad, independent of logical transform or DPI.
    uniform_rect record{};
    record.vertices[0] = vec2(-1, -1);
    record.vertices[1] = vec2(1, -1);
    record.vertices[2] = vec2(-1, 1);
    record.vertices[3] = vec2(1, 1);
    record.resolution = vec2(_width, _height);
    record.uvs[0] = vec2(0);
    record.uvs[1] = vec2(1);
    const auto instance = static_cast<std::uint32_t>(storage.size());
    storage.push_back(record);
    material_image_draws_.push_back({instance,
        static_cast<std::uint32_t>(offset), snapshot.shader, nullptr, true, target});
    return instance;
}

void ContextImplVulkan::destroy_layer_target(layer_target& target) noexcept
{
    auto* shared = VulkanSharedInfo::getInstance();
    const auto device = shared->device;
    if (target.descriptor_pool) vkDestroyDescriptorPool(device, target.descriptor_pool, nullptr);
    if (target.framebuffer) vkDestroyFramebuffer(device, target.framebuffer, nullptr);
    if (target.view) vkDestroyImageView(device, target.view, nullptr);
    if (target.stencil_view) vkDestroyImageView(device, target.stencil_view, nullptr);
    if (target.image) vmaDestroyImage(shared->allocator, target.image, target.image_allocation);
    if (target.stencil) vmaDestroyImage(shared->allocator, target.stencil, target.stencil_allocation);
    target = {};
}

void ContextImplVulkan::destroy_layer_resources() noexcept
{
    const auto device = VulkanSharedInfo::getInstance()->device;
    for (auto& frame : frameResources)
    {
        for (std::size_t i = 0; i < frame.layer_target_count; ++i)
            destroy_layer_target(frame.layer_targets[i]);
        frame.layer_target_count = 0;
    }
    for (auto* handle : {&layer_pipeline_, &layer_clipped_pipeline_,
                         &layer_child_pipeline_, &layer_child_clipped_pipeline_})
    {
        if (*handle) vkDestroyPipeline(device, *handle, nullptr);
        *handle = VK_NULL_HANDLE;
    }
    if (layer_sampler_) vkDestroySampler(device, layer_sampler_, nullptr);
    if (layer_clear_pass_) vkDestroyRenderPass(device, layer_clear_pass_, nullptr);
    if (layer_resume_pass_) vkDestroyRenderPass(device, layer_resume_pass_, nullptr);
    layer_sampler_ = VK_NULL_HANDLE;
    layer_clear_pass_ = layer_resume_pass_ = VK_NULL_HANDLE;
}

void ContextImplVulkan::prepare_layer_resources(frame_resources& frame)
{
    if (frame.layer_target_count >= layer_peak_depth_)
        return;
    auto* shared = VulkanSharedInfo::getInstance();
    const auto device = shared->device;
    VkFormatProperties properties{};
    vkGetPhysicalDeviceFormatProperties(shared->bestPhysicalDevice, selectedImageFormat, &properties);
    const VkFormatFeatureFlags required = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if ((properties.optimalTilingFeatures & required) != required)
        throw std::runtime_error("Vulkan layer format does not support blended sampled targets");
    const auto allocate_image = [&](VkFormat format, VkImageUsageFlags usage,
                                   VkImageAspectFlags aspect, VkImage& image,
                                   VmaAllocation& allocation, VkImageView& view)
    {
        VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = format;
        info.extent = {swapchainExtent.width, swapchainExtent.height, 1};
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = usage;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VmaAllocationCreateInfo alloc{};
        alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        alloc.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        vku::err_check(vmaCreateImage(shared->allocator, &info, &alloc, &image,
                                      &allocation, nullptr));
        VkImageViewCreateInfo view_info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        view_info.image = image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = format;
        view_info.subresourceRange = {aspect, 0, 1, 0, 1};
        vku::err_check(vkCreateImageView(device, &view_info, nullptr, &view));
    };
    const auto previous_count = frame.layer_target_count;
    const bool new_shared = layer_resume_pass_ == VK_NULL_HANDLE;
    try
    {
        if (new_shared)
        {
            layer_clear_pass_ = create_target_render_pass(false, true);
            layer_resume_pass_ = create_target_render_pass(true, true);
            VkSamplerCreateInfo sampler{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            sampler.magFilter = sampler.minFilter = VK_FILTER_NEAREST;
            sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            sampler.addressModeU = sampler.addressModeV = sampler.addressModeW =
                VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            vku::err_check(vkCreateSampler(device, &sampler, nullptr, &layer_sampler_));
            auto& program = image_pipeline(*default_image_shader_);
            layer_pipeline_ = create_image_pipeline(device, layer_resume_pass_, image_pipeline_layout_,
                image_vertex_module_, program.fragment, false, target_alpha_, true);
            layer_clipped_pipeline_ = create_image_pipeline(device, layer_resume_pass_, image_pipeline_layout_,
                image_vertex_module_, program.fragment, true, target_alpha_, true);
            if (target_alpha_ != TargetAlphaMode::PremultipliedSourceOver)
            {
                create_legacy_pipelines(child_pipelines_, TargetAlphaMode::PremultipliedSourceOver);
                layer_child_pipeline_ = create_image_pipeline(device, layer_resume_pass_,
                    image_pipeline_layout_, image_vertex_module_, program.fragment, false,
                    TargetAlphaMode::PremultipliedSourceOver, true);
                layer_child_clipped_pipeline_ = create_image_pipeline(device, layer_resume_pass_,
                    image_pipeline_layout_, image_vertex_module_, program.fragment, true,
                    TargetAlphaMode::PremultipliedSourceOver, true);
            }
        }

        // The host has completed the previous external frame. New slots are
        // published only after all attachments/descriptors have been prepared.
        for (std::size_t i = previous_count; i < layer_peak_depth_; ++i)
        {
            auto& target = frame.layer_targets[i];
            allocate_image(selectedImageFormat, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                            VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                            target.image, target.image_allocation, target.view);
            allocate_image(stencilFormat, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                            VK_IMAGE_ASPECT_STENCIL_BIT, target.stencil,
                            target.stencil_allocation, target.stencil_view);
            const VkImageView attachments[] = {target.view, target.stencil_view};
            VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fb.renderPass = layer_clear_pass_;
            fb.attachmentCount = 2;
            fb.pAttachments = attachments;
            fb.width = swapchainExtent.width;
            fb.height = swapchainExtent.height;
            fb.layers = 1;
            vku::err_check(vkCreateFramebuffer(device, &fb, nullptr, &target.framebuffer));

            const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1},
                                                   {VK_DESCRIPTOR_TYPE_SAMPLER, 1}};
            VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
            pool.maxSets = 1;
            pool.poolSizeCount = 2;
            pool.pPoolSizes = sizes;
            vku::err_check(vkCreateDescriptorPool(device, &pool, nullptr, &target.descriptor_pool));
            VkDescriptorSetAllocateInfo set{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            set.descriptorPool = target.descriptor_pool;
            set.descriptorSetCount = 1;
            set.pSetLayouts = &image_texture_layout_;
            vku::err_check(vkAllocateDescriptorSets(device, &set, &target.texture_set));
            const VkDescriptorImageInfo image{VK_NULL_HANDLE, target.view,
                                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            const VkDescriptorImageInfo sampler_info{layer_sampler_, VK_NULL_HANDLE,
                                                     VK_IMAGE_LAYOUT_UNDEFINED};
            std::array<VkWriteDescriptorSet, 2> writes{};
            for (std::uint32_t j = 0; j < writes.size(); ++j)
            {
                writes[j].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writes[j].dstSet = target.texture_set;
                writes[j].dstBinding = j;
                writes[j].descriptorCount = 1;
            }
            writes[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[0].pImageInfo = &image;
            writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            writes[1].pImageInfo = &sampler_info;
            vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()),
                                   writes.data(), 0, nullptr);
        }
        frame.layer_target_count = layer_peak_depth_;
    }
    catch (...)
    {
        for (std::size_t i = previous_count; i < layer_peak_depth_; ++i)
            destroy_layer_target(frame.layer_targets[i]);
        if (new_shared)
        {
            destroy_layer_resources();
            destroy_legacy_pipelines(child_pipelines_);
        }
        throw;
    }
}

void ContextImplVulkan::record_layer_frame(VkCommandBuffer command_buffer, VkFramebuffer framebuffer,
                                           VkDescriptorSet descriptor_set)
{
    auto& frame = frameResources[external_target_ ? 0U : currentFrame];
    const auto begin_pass = [&](VkRenderPass pass, VkFramebuffer target, VkClearValue clear)
    {
        VkRenderPassBeginInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        info.renderPass = pass;
        info.framebuffer = target;
        info.renderArea.extent = swapchainExtent;
        std::array<VkClearValue, 2> values{};
        values[0] = clear;
        values[1].depthStencil = {1.0f, 0};
        info.clearValueCount = static_cast<std::uint32_t>(values.size());
        info.pClearValues = values.data();
        vkCmdBeginRenderPass(command_buffer, &info, VK_SUBPASS_CONTENTS_INLINE);
    };
    constexpr VkPipelineStageFlags attachments = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr VkAccessFlags attachment_writes = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    constexpr VkAccessFlags attachment_access = attachment_writes |
        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    std::array<bool, layer_depth_limit> used{};
    std::size_t first_sequence = 0;
    auto active_alpha = target_alpha_;
    begin_pass(layer_clear_pass_, framebuffer, clearValue);
    for (const auto& boundary : layer_boundaries_)
    {
        // Boundaries are in paint order. Explicit terminal indices prevent
        // a restored ancestor's old convex-mask records becoming draws.
        record_draw_sequences(command_buffer, descriptor_set, first_sequence,
                              boundary.sequence, boundary.instance, active_alpha);
        vkCmdEndRenderPass(command_buffer);
        auto& target = frame.layer_targets[boundary.target];
        if (boundary.begin)
        {
            if (used[boundary.target])
            {
                // The previous sibling's composite sampled this same slot.
                // Order that read and prior stencil writes before the next
                // CLEAR / implicit attachment-layout transition. No CPU wait.
                VkMemoryBarrier reuse{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
                reuse.srcAccessMask = attachment_writes | VK_ACCESS_SHADER_READ_BIT;
                reuse.dstAccessMask = attachment_access;
                vkCmdPipelineBarrier(command_buffer, attachments | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    attachments, 0, 1, &reuse, 0, nullptr, 0, nullptr);
            }
            used[boundary.target] = true;
            active_alpha = TargetAlphaMode::PremultipliedSourceOver;
            begin_pass(layer_clear_pass_, target.framebuffer, VkClearValue{});
        }
        else
        {
            // Color is preserved by STORE/LOAD. Stencil is cleared and the
            // immediate parent's clip is reconstructed from the command stream.
            VkMemoryBarrier parent{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            parent.srcAccessMask = attachment_writes;
            parent.dstAccessMask = attachment_access;
            VkImageMemoryBarrier sample{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
            sample.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            sample.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            sample.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            sample.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            sample.srcQueueFamilyIndex = sample.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            sample.image = target.image;
            sample.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(command_buffer, attachments,
                attachments | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &parent,
                0, nullptr, 1, &sample);

            const VkFramebuffer parent_target = boundary.target == 0 ? framebuffer
                : frame.layer_targets[boundary.target - 1U].framebuffer;
            active_alpha = boundary.target == 0 ? target_alpha_
                : TargetAlphaMode::PremultipliedSourceOver;
            begin_pass(layer_resume_pass_, parent_target, clearValue);
        }
        first_sequence = boundary.sequence;
    }

    record_draw_sequences(command_buffer, descriptor_set, first_sequence,
                          draw_sequence_chain.size(), static_cast<std::uint32_t>(storage.size()),
                          active_alpha);
    vkCmdEndRenderPass(command_buffer);
    if (!external_target_)
    {
        // Segmented passes keep the root in color-attachment layout.
        // Publish the acquired image to presentation only after the final pass.
        VkImageMemoryBarrier present{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        present.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        present.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        present.srcQueueFamilyIndex = present.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        present.image = swapchainImages[imageIndex];
        present.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                             VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr,
                             0, nullptr, 1, &present);
    }
}

void ContextImplVulkan::update_material_storage(frame_resources& frame)
{
    const VkDevice device = VulkanSharedInfo::getInstance()->device;
    frame.material_sets.clear();
    frame.image_sets.clear();
    frame.image_renderer_set = VK_NULL_HANDLE;
    if (frame.material_pool != VK_NULL_HANDLE)
        vku::err_check(vkResetDescriptorPool(device, frame.material_pool, 0));
    if (material_image_draws_.empty()) return;
    for (const auto& draw : material_image_draws_)
    {
        frame.material_sets.emplace(draw.shader, VK_NULL_HANDLE);
        if (!draw.layer_composite)
            frame.image_sets.emplace(draw.image, VK_NULL_HANDLE);
        image_pipeline(*draw.shader);
        if (!layer_boundaries_.empty() &&
            target_alpha_ != TargetAlphaMode::PremultipliedSourceOver)
            image_pipeline(*draw.shader, TargetAlphaMode::PremultipliedSourceOver);
    }
    const auto shaders = static_cast<std::uint32_t>(frame.material_sets.size());
    const auto images = static_cast<std::uint32_t>(frame.image_sets.size());
    if (frame.material_pool == VK_NULL_HANDLE || shaders > frame.material_shader_capacity ||
        images > frame.material_image_capacity)
    {
        // A composite-only frame uses its persistent private texture set.
        // Vulkan pool entries must have nonzero descriptor counts.
        const auto texture_capacity = (std::max)(images, 1U);
        const VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, shaders},
            {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, texture_capacity},
            {VK_DESCRIPTOR_TYPE_SAMPLER, texture_capacity}};
        VkDescriptorPoolCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        info.maxSets = 1U + shaders + texture_capacity;
        info.poolSizeCount = 4;
        info.pPoolSizes = sizes;
        VkDescriptorPool pool = VK_NULL_HANDLE;
        vku::err_check(vkCreateDescriptorPool(device, &info, nullptr, &pool));
        if (frame.material_pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, frame.material_pool, nullptr);
        frame.material_pool = pool;
        frame.material_shader_capacity = shaders;
        frame.material_image_capacity = texture_capacity;
    }
    if (material_parameters_.size() > frame.material_capacity)
    {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        VmaAllocationInfo allocation_info{};
        vku::create_buffer(material_parameters_.size(), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, buffer,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            allocation, VMA_ALLOCATION_CREATE_MAPPED_BIT, &allocation_info);
        if (!allocation_info.pMappedData)
        {
            vmaDestroyBuffer(VulkanSharedInfo::getInstance()->allocator, buffer, allocation);
            throw std::runtime_error("Vulkan material buffer persistent mapping is unavailable");
        }
        if (frame.material_buffer != VK_NULL_HANDLE)
            vmaDestroyBuffer(VulkanSharedInfo::getInstance()->allocator, frame.material_buffer,
                              frame.material_allocation);
        frame.material_buffer = buffer;
        frame.material_allocation = allocation;
        frame.material_mapped_data = allocation_info.pMappedData;
        frame.material_capacity = material_parameters_.size();
    }
    std::memcpy(frame.material_mapped_data, material_parameters_.data(), material_parameters_.size());
    const auto allocate = [&](VkDescriptorSetLayout layout)
    {
        VkDescriptorSetAllocateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        info.descriptorPool = frame.material_pool;
        info.descriptorSetCount = 1;
        info.pSetLayouts = &layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        vku::err_check(vkAllocateDescriptorSets(device, &info, &set));
        return set;
    };
    const auto write_buffer = [&](VkDescriptorSet set, VkDescriptorType type,
                                  VkBuffer buffer, VkDeviceSize size)
    {
        VkDescriptorBufferInfo info{buffer, 0, size};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = set;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = type;
        write.pBufferInfo = &info;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    };
    frame.image_renderer_set = allocate(image_renderer_layout_);
    write_buffer(frame.image_renderer_set, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                  frame.storage_buffer, uniform_rect_buffer_size);
    for (auto& entry : frame.material_sets)
    {
        entry.second = allocate(image_material_layout_);
        write_buffer(entry.second, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                      frame.material_buffer, entry.first->plan().block.size);
    }
    for (auto& entry : frame.image_sets)
    {
        entry.second = allocate(image_texture_layout_);
        const VkDescriptorImageInfo image{VK_NULL_HANDLE, entry.first->_imageView,
                                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkDescriptorImageInfo sampler{entry.first->_sampler, VK_NULL_HANDLE,
                                            VK_IMAGE_LAYOUT_UNDEFINED};
        std::array<VkWriteDescriptorSet, 2> writes{};
        for (std::size_t i = 0; i < writes.size(); ++i)
        {
            writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet = entry.second;
            writes[i].dstBinding = static_cast<std::uint32_t>(i);
            writes[i].descriptorCount = 1;
        }
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[0].pImageInfo = &image;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[1].pImageInfo = &sampler;
        vkUpdateDescriptorSets(device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }
}

void ContextImplVulkan::record_plain_range(VkCommandBuffer command_buffer, VkDescriptorSet legacy_set,
                                          std::uint32_t first, std::uint32_t end, bool clipped,
                                          TargetAlphaMode mode)
{
    auto& frame = frameResources[external_target_ ? 0U : currentFrame];
    const auto& active = legacy_pipelines(mode);
    const auto legacy = [&](std::uint32_t begin, std::uint32_t limit)
    {
        if (begin == limit) return;
        vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelineLayout, 0, 1, &legacy_set, 0, nullptr);
        vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                           clipped ? active.clippedPipeline : active.pipeline);
        vkCmdDrawIndexed(command_buffer, static_cast<std::uint32_t>(rect_indices.size()),
                           limit - begin, 0, 0, begin);
    };
    auto draw = std::lower_bound(material_image_draws_.begin(), material_image_draws_.end(), first,
        [](const material_image_draw& value, std::uint32_t index) { return value.instance_index < index; });
    auto cursor = first;
    for (; draw != material_image_draws_.end() && draw->instance_index < end; ++draw)
    {
        legacy(cursor, draw->instance_index);
        auto& program = image_pipeline(*draw->shader, mode);
        const VkPipeline composite = mode == target_alpha_
            ? (clipped ? layer_clipped_pipeline_ : layer_pipeline_)
            : (clipped ? layer_child_clipped_pipeline_ : layer_child_pipeline_);
        const VkPipeline selected = draw->layer_composite
            ? composite : (clipped ? program.clipped : program.regular);
        vkCmdBindPipeline(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, selected);
        const VkDescriptorSet sets[] = {frame.image_renderer_set,
            frame.material_sets.at(draw->shader),
            draw->layer_composite ? frame.layer_targets[draw->layer_target_index].texture_set
                                  : frame.image_sets.at(draw->image)};
        vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            image_pipeline_layout_, 0, 3, sets, 1, &draw->parameter_offset);
        vkCmdDrawIndexed(command_buffer, static_cast<std::uint32_t>(rect_indices.size()),
                           1, 0, 0, draw->instance_index);
        cursor = draw->instance_index + 1U;
    }
    legacy(cursor, end);
    // Path-mask rendering following this range uses the existing legacy layout.
    vkCmdBindDescriptorSets(command_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                             pipelineLayout, 0, 1, &legacy_set, 0, nullptr);
}

void ContextImplVulkan::destroy_image_pipelines() noexcept
{
    const VkDevice device = VulkanSharedInfo::getInstance()->device;
    for (auto& entry : image_pipelines_) destroy_pipeline(device, entry.second);
    image_pipelines_.clear();
    if (image_vertex_module_ != VK_NULL_HANDLE) vkDestroyShaderModule(device, image_vertex_module_, nullptr);
    if (image_pipeline_layout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, image_pipeline_layout_, nullptr);
    image_vertex_module_ = VK_NULL_HANDLE;
    image_pipeline_layout_ = VK_NULL_HANDLE;
}

void ContextImplVulkan::destroy_material_runtime() noexcept
{
    const auto* shared = VulkanSharedInfo::getInstance();
    destroy_layer_resources();
    destroy_image_pipelines();
    for (auto& frame : frameResources)
    {
        if (frame.material_pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(shared->device, frame.material_pool, nullptr);
        if (frame.material_buffer != VK_NULL_HANDLE)
            vmaDestroyBuffer(shared->allocator, frame.material_buffer, frame.material_allocation);
        frame.material_pool = VK_NULL_HANDLE;
        frame.material_buffer = VK_NULL_HANDLE;
        frame.material_allocation = nullptr;
        frame.material_mapped_data = nullptr;
        frame.material_capacity = 0;
        frame.material_sets.clear();
        frame.image_sets.clear();
    }
    for (const auto layout : {image_renderer_layout_, image_material_layout_, image_texture_layout_})
        if (layout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(shared->device, layout, nullptr);
    image_renderer_layout_ = image_material_layout_ = image_texture_layout_ = VK_NULL_HANDLE;
    material_image_draws_.clear();
    material_parameters_.clear();
    default_image_material_ = nullptr;
    default_image_shader_ = nullptr;
    if (shader_runtime_) shader_runtime_->clear();
    shader_runtime_.reset();
}

} // namespace gcanvas

#endif // GCANVAS_ENABLE_SHADER_RUNTIME
