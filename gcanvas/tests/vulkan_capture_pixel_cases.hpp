#pragma once

#include "tinytest.hpp"

#include "gcanvas/backends/vulkan.hpp"
#include "backends/vulkan/vulkan_utils.hpp"
#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
#include <gcanvas/shader_assets.hpp>
#include <gcanvas/generated/color_matrix_parameters.hpp>
#include "variable_gaussian_cases.hpp"
#endif

#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace gcanvas::test
{
class VulkanCaptureFixture
{
public:
    static constexpr int extent = 32;
    static constexpr VkDeviceSize bytes = extent * extent * 4U;

    VulkanCaptureFixture() = default;
    VulkanCaptureFixture(const VulkanCaptureFixture&) = delete;
    VulkanCaptureFixture& operator=(const VulkanCaptureFixture&) = delete;

    ~VulkanCaptureFixture()
    {
        if (queue != VK_NULL_HANDLE)
            vkQueueWaitIdle(queue);
        canvas.reset();
        if (pool != VK_NULL_HANDLE)
            vkDestroyCommandPool(shared->device, pool, nullptr);
        if (staging != VK_NULL_HANDLE)
            vmaDestroyBuffer(shared->allocator, staging, staging_allocation);
        if (image != VK_NULL_HANDLE)
            vmaDestroyImage(shared->allocator, image, image_allocation);
    }

    void initialize()
    {
        // Reuse the actual existing native GPU test device and validation
        // messenger. This fixture is a host of the production external API.
        shared = VulkanSharedInfo::getInstance();
        vkGetDeviceQueue(shared->device, shared->queueFamilyIndex, 0, &queue);
        vku::err_check(vkQueueWaitIdle(queue));

        VkImageCreateInfo info{};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = VK_FORMAT_R8G8B8A8_UNORM;
        info.extent = {extent, extent, 1};
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                     VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        VmaAllocationCreateInfo allocation{};
        allocation.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        allocation.requiredFlags = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        vku::err_check(vmaCreateImage(shared->allocator, &info, &allocation,
                                      &image, &image_allocation, nullptr));
        vku::create_buffer(bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, staging,
                           VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                           VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, staging_allocation);
        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.queueFamilyIndex = shared->queueFamilyIndex;
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        vku::err_check(vkCreateCommandPool(shared->device, &pool_info, nullptr, &pool));
        VkCommandBufferAllocateInfo command_info{};
        command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        command_info.commandPool = pool;
        command_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        command_info.commandBufferCount = 1;
        vku::err_check(vkAllocateCommandBuffers(shared->device, &command_info, &command));

        target.instance = shared->instance;
        target.api_version = VK_API_VERSION_1_2;
        target.physical_device = shared->bestPhysicalDevice;
        target.device = shared->device;
        target.queue = queue;
        target.queue_family_index = shared->queueFamilyIndex;
        target.command_buffer = command;
        target.image = image;
        target.extent = {extent, extent};
        target.format = info.format;
        target.final_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        target.final_stage_mask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        target.final_access_mask = VK_ACCESS_TRANSFER_READ_BIT;
    }

    void create(TargetAlphaMode mode, ResourceLimits limits = {})
    {
        vulkan::ExternalCreateInfo info{};
        info.metrics.width = info.metrics.height = extent;
        limits.max_images = 8;
        limits.max_fonts = 2;
        info.resource_limits = limits;
        info.target = &target;
        info.target_alpha = mode;
        canvas = vulkan::create_external_context(info);
    }

    std::vector<std::uint8_t> render()
    {
        vku::err_check(vkResetCommandBuffer(command, 0));
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vku::err_check(vkBeginCommandBuffer(command, &begin));
        canvas->draw_frame();
        if (target.image_layout != target.final_layout)
            check(false, "%s", (std::string("Vulkan capture output layout not published")).c_str());
        canvas->present_frame();

        if (target.final_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            // Include the previous layout transition in the source scope.
            barrier.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            barrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image;
            barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                                 0, nullptr, 1, &barrier);
        }

        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {extent, extent, 1};
        vkCmdCopyImageToBuffer(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               staging, 1, &region);
        VkBufferMemoryBarrier host_barrier{};
        host_barrier.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER;
        host_barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        host_barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        host_barrier.srcQueueFamilyIndex = host_barrier.dstQueueFamilyIndex =
            VK_QUEUE_FAMILY_IGNORED;
        host_barrier.buffer = staging;
        host_barrier.size = bytes;
        vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1,
                             &host_barrier, 0, nullptr);
        vku::err_check(vkEndCommandBuffer(command));
        VkSubmitInfo submit{};
        submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command;
        vku::err_check(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
        // Host owns the single-slot completion rule; wait only for test
        // readback and before reusing the external frame resources.
        vku::err_check(vkQueueWaitIdle(queue));
        target.image_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(bytes));
        void* mapped = nullptr;
        vku::err_check(vmaMapMemory(shared->allocator, staging_allocation, &mapped));
        std::memcpy(pixels.data(), mapped, pixels.size());
        vmaUnmapMemory(shared->allocator, staging_allocation);
        return pixels;
    }

    static void expect(const std::vector<std::uint8_t>& pixels, int x, int y,
                       std::array<int, 4> rgba)
    {
        const auto offset = static_cast<std::size_t>(y * extent + x) * 4U;
        for (std::size_t channel = 0; channel < rgba.size(); ++channel)
        {
            const auto actual = static_cast<int>(pixels.at(offset + channel));
            if (std::abs(actual - rgba[channel]) > 2)
                check(false, "%s", (std::string("Vulkan capture pixel " + std::to_string(x) + "," +
                    std::to_string(y) + " channel " + std::to_string(channel) +
                    ": " + std::to_string(actual) + " != " + std::to_string(rgba[channel]))).c_str());
        }
    }

    VulkanSharedInfo* shared = nullptr;
    VkQueue queue = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation image_allocation = nullptr;
    VkBuffer staging = VK_NULL_HANDLE;
    VmaAllocation staging_allocation = nullptr;
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;
    vulkan::ExternalTarget target{};
    std::unique_ptr<Context> canvas;
};

#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
inline void verify_vulkan_layer_pixels(VulkanCaptureFixture& fixture)
{
    auto& canvas = *fixture.canvas;
    canvas.set_clear_color(color(0, 0, 0, 0));
    canvas.set_fill_color(color(0, 255, 0, 128));
    canvas.fill_rect(0, 0, 8, 20);
    canvas.set_convex_mask({vec2(0,0), vec2(27,0), vec2(27,22), vec2(0,22)});
    canvas.begin_layer(0.5f);
    bool unbalanced_rejected = false;
    // Verify unbalanced rejection before command recording, on the valid host
    // command buffer contract (no Vulkan calls are reached on this path).
    try { canvas.draw_frame(); }
    catch (const std::logic_error&) { unbalanced_rejected = true; }
    if (!unbalanced_rejected)
        check(false, "%s", (std::string("Vulkan invalid layer scope accepted")).c_str());
    canvas.set_rect_mask(0, 0, 30, 18);
    canvas.set_fill_color(color(255, 0, 0, 128));
    canvas.fill_rect(2, 2, 18, 18);
    const unsigned char blue[] = {0, 0, 255, 128};
    auto& image = canvas.create_image(1, 1, 4, blue, sizeof(blue));
    canvas.draw_image(12, 2, 18, 18, image);
    canvas.end_layer();
     canvas.set_fill_color(color(255, 255, 0, 255));
    canvas.fill_rect(14, 10, 4, 4);
    canvas.fill_rect(28, 4, 3, 3);
    canvas.remove_rect_mask();

    auto pixels = fixture.render();
    VulkanCaptureFixture::expect(pixels, 5, 8, {64, 96, 0, 160});
    VulkanCaptureFixture::expect(pixels, 10, 8, {64, 0, 0, 64});
    VulkanCaptureFixture::expect(pixels, 15, 8, {32, 0, 64, 96});
    VulkanCaptureFixture::expect(pixels, 25, 8, {0, 0, 64, 64});
    VulkanCaptureFixture::expect(pixels, 28, 5, {0, 0, 0, 0});
    VulkanCaptureFixture::expect(pixels, 15, 19, {0, 0, 0, 0});
    VulkanCaptureFixture::expect(pixels, 15, 11, {255, 255, 0, 255});

    // Reuse the private image only after the existing host completion;
    // no stale color, clip, or opacity may survive across frames.
    canvas.set_clear_color(color(0, 0, 0, 0));
    canvas.begin_layer(0.25f);
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(2, 24, 6, 6);
    canvas.end_layer();
    pixels = fixture.render();
    VulkanCaptureFixture::expect(pixels, 5, 26, {64, 64, 64, 64});
    VulkanCaptureFixture::expect(pixels, 15, 8, {0, 0, 0, 0});

    canvas.begin_layer(1.0f);
    canvas.end_layer();
    pixels = fixture.render();
    VulkanCaptureFixture::expect(pixels, 5, 26, {0, 0, 0, 0});

    canvas.begin_layer(0.0f);
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(0, 0, 32, 32);
    canvas.end_layer();
    pixels = fixture.render();
    VulkanCaptureFixture::expect(pixels, 15, 15, {0, 0, 0, 0});

    // Two nested scopes plus a second sibling at each depth, in one submit.
    // Outer red .5; inner opaque blue at group .5; outer group .5:
    // overlap => premultiplied (32,0,64,96), never alpha-squared.
    canvas.set_rect_mask(0, 0, 28, 28);
    canvas.begin_layer(0.5f);
    canvas.set_fill_color(color(255, 0, 0, 128));
    canvas.fill_rect(2, 2, 18, 18);
    canvas.set_convex_mask({vec2(0,0), vec2(24,0), vec2(24,20), vec2(0,20)});
    canvas.begin_layer(0.5f);
    canvas.set_rect_mask(0, 0, 30, 14);
    canvas.set_fill_color(color(0, 0, 255, 255));
    canvas.fill_rect(12, 2, 18, 18);
    canvas.end_layer();
    canvas.begin_layer(1.0f);
    canvas.set_fill_color(color(0, 255, 0, 255));
    canvas.fill_rect(22, 15, 6, 4);
    canvas.end_layer();
    canvas.remove_rect_mask();
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(29, 2, 2, 4);
    canvas.end_layer();
    canvas.remove_rect_mask();

    canvas.begin_layer(0.25f);
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(2, 24, 6, 6);
    canvas.end_layer();
    canvas.begin_layer(1.0f);
    canvas.end_layer(); // empty sibling must not replay stale color
    pixels = fixture.render();
    VulkanCaptureFixture::expect(pixels, 5, 8, {64, 0, 0, 64});
    VulkanCaptureFixture::expect(pixels, 15, 8, {32, 0, 64, 96});
    VulkanCaptureFixture::expect(pixels, 22, 8, {0, 0, 64, 64});
    VulkanCaptureFixture::expect(pixels, 25, 8, {0, 0, 0, 0});
    VulkanCaptureFixture::expect(pixels, 15, 16, {64, 0, 0, 64});
    VulkanCaptureFixture::expect(pixels, 23, 16, {0, 128, 0, 128});
    VulkanCaptureFixture::expect(pixels, 26, 16, {0, 0, 0, 0});
    VulkanCaptureFixture::expect(pixels, 30, 3, {0, 0, 0, 0});
    VulkanCaptureFixture::expect(pixels, 5, 26, {64, 64, 64, 64});
}

inline void verify_vulkan_gaussian_pixels(VulkanCaptureFixture& fixture)
{
    auto& canvas = *fixture.canvas;
    const auto& asset = shader::gaussian5_asset();
    bool wrong_profile = false;
    try { canvas.begin_gaussian_layer(1.0f, shader::color_matrix_asset()); }
    catch (const std::invalid_argument&) { wrong_profile = true; }
    if (!wrong_profile)
        check(false, "%s", (std::string("ordinary image shader accepted as Vulkan Gaussian layer")).c_str());

    // Independent associated-color convolution, quantized at each UNORM8
    // attachment. Compare every channel of every external target pixel.
    constexpr int extent = VulkanCaptureFixture::extent;
    using Pixel = std::array<int, 4>;
    using Frame = std::array<Pixel, extent * extent>;
    Frame source{}, horizontal{}, vertical{};
    std::array<double, 5> weights{};
    double sum = 0.0;
    for (int k = -2; k <= 2; ++k)
        sum += weights[k + 2] = std::exp(-0.5 * k * k);
    for (auto& w : weights) w /= sum;
    for (int y = 0; y < extent; ++y)
        for (int x = 0; x < extent; ++x)
        {
            const bool red = x < 18 && y >= 4 && y < 20;
            const bool blue = x >= 10 && x < 26 && y >= 4 && y < 20;
            source[y * extent + x] = blue
                ? (red ? Pixel{64, 0, 128, 192} : Pixel{0, 0, 128, 128})
                : (red ? Pixel{128, 0, 0, 128} : Pixel{});
        }
    const auto pass = [&](const Frame& input, Frame& output, bool horizontal_axis)
    {
        for (int y = 0; y < extent; ++y)
            for (int x = 0; x < extent; ++x)
                for (int c = 0; c < 4; ++c)
                {
                    double value = 0.0;
                    for (int k = -2; k <= 2; ++k)
                    {
                        const int sx = x + (horizontal_axis ? k : 0);
                        const int sy = y + (horizontal_axis ? 0 : k);
                        if (sx >= 0 && sx < extent && sy >= 0 && sy < extent)
                            value += weights[k + 2] * input[sy * extent + sx][c];
                    }
                    output[y * extent + x][c] = static_cast<int>(std::lround(value));
                }
    };
    pass(source, horizontal, true);
    pass(horizontal, vertical, false);
    canvas.set_clear_color(color(0, 0, 0, 0));
    canvas.set_rect_mask(0, 0, 25, 24);
    canvas.begin_gaussian_layer(0.5f, asset);
    canvas.set_fill_color(color(255, 0, 0, 128));
    canvas.fill_rect(0, 4, 18, 16);
    canvas.set_fill_color(color(0, 0, 255, 128));
    canvas.fill_rect(10, 4, 16, 16);
    canvas.end_layer();
    canvas.set_fill_color(color(0, 255, 0, 255));
    canvas.fill_rect(10, 10, 2, 2);
    canvas.remove_rect_mask();
    auto pixels = fixture.render();
    for (int y = 0; y < extent; ++y)
        for (int x = 0; x < extent; ++x)
        {
            Pixel expected{};
            if (x < 25 && y < 24)
                for (int c = 0; c < 4; ++c)
                    expected[c] = static_cast<int>(std::lround(vertical[y * extent + x][c] * 0.5));
            if (x >= 10 && x < 12 && y >= 10 && y < 12)
                expected = {0, 255, 0, 255};
            VulkanCaptureFixture::expect(pixels, x, y, expected);
        }

    // Nested Gaussian groups reuse the same scratch in ordered passes. A
    // second empty filtered sibling must not retain the old scratch color.
    canvas.begin_gaussian_layer(0.5f, asset);
    canvas.begin_gaussian_layer(1.0f, asset);
    canvas.set_fill_color(color(255, 255, 255, 255));
    canvas.fill_rect(4, 4, 16, 16);
    canvas.end_layer();
    canvas.end_layer();
    canvas.begin_gaussian_layer(1.0f, asset);
    canvas.end_layer();
    pixels = fixture.render();
    VulkanCaptureFixture::expect(pixels, 12, 12, {128,128,128,128});
    VulkanCaptureFixture::expect(pixels, 27, 27, {0,0,0,0});
}

inline void verify_vulkan_gaussian_budgets(VulkanCaptureFixture& fixture)
{
    const auto& asset = shader::gaussian5_asset();
    for (int kind = 0; kind < 2; ++kind)
    {
        ResourceLimits limits;
        limits.max_layer_pixels = (kind == 0 ? 1U : 3U) *
            VulkanCaptureFixture::extent * VulkanCaptureFixture::extent;
        // Four units cover the composite and both filter writes, but only one clear.
        limits.max_layer_work_pixels = (kind == 1 ? 4U : 5U) *
            VulkanCaptureFixture::extent * VulkanCaptureFixture::extent;
        fixture.create(TargetAlphaMode::PremultipliedSourceOver, limits);
        auto& canvas = *fixture.canvas;
        bool rejected = false;
        try { canvas.begin_gaussian_layer(1.0f, asset); }
        catch (const std::length_error&) { rejected = true; }
        if (!rejected)
            check(false, "%s", (std::string("Vulkan Gaussian scratch/work budget not enforced")).c_str());
        canvas.set_clear_color(color(0,0,0,0));
        canvas.begin_layer(1.0f);
        canvas.set_fill_color(color(255,0,0,255));
        canvas.fill_rect(2,2,8,8);
        canvas.end_layer();
        const auto pixels = fixture.render();
        VulkanCaptureFixture::expect(pixels,5,5,{255,0,0,255});
        fixture.canvas.reset();
    }
}

inline void verify_vulkan_layer_budgets(VulkanCaptureFixture& fixture)
{
    // New contexts test each independent admission limit; no private GPU
    // allocation or command publication is allowed for the rejected scope.
    for (int kind = 0; kind < 4; ++kind)
    {
        ResourceLimits limits;
        limits.max_layer_depth = kind == 0 ? 1U : 4U;
        limits.max_layer_pixels = (kind == 1 ? 1U : 4U) *
            VulkanCaptureFixture::extent * VulkanCaptureFixture::extent;
        limits.max_layer_work_pixels = (kind == 2 ? 1U : 4U) *
            VulkanCaptureFixture::extent * VulkanCaptureFixture::extent;
        limits.max_layers_per_frame = kind == 3 ? 1U : 4U;
        fixture.create(TargetAlphaMode::PremultipliedSourceOver, limits);
        auto& canvas = *fixture.canvas;
        canvas.set_clear_color(color(0, 0, 0, 0));
        canvas.begin_layer(1.0f);
        bool rejected = false;
        try { canvas.begin_layer(1.0f); }
        catch (const std::length_error&) { rejected = true; }
        if (!rejected)
            check(false, "%s", (std::string("Vulkan independent layer limit not enforced")).c_str());
        canvas.set_fill_color(color(255, 0, 0, 255));
        canvas.fill_rect(2, 2, 8, 8);
        canvas.end_layer();
        auto pixels = fixture.render();
        VulkanCaptureFixture::expect(pixels, 5, 5, {255, 0, 0, 255});
        VulkanCaptureFixture::expect(pixels, 20, 20, {0, 0, 0, 0});
        fixture.canvas.reset();
    }
}
#endif

inline void verify_vulkan_capture_pixels()
{
    VulkanCaptureFixture fixture;
    fixture.initialize();
    for (const auto mode : {TargetAlphaMode::CanvasAdditive,
                            TargetAlphaMode::PremultipliedSourceOver})
    {
        fixture.create(mode);
        auto& canvas = *fixture.canvas;
        const bool capture = mode == TargetAlphaMode::PremultipliedSourceOver;
        canvas.set_clear_color(capture ? color(23, 45, 67, 0) : color(0, 0, 0, 0));
        canvas.set_fill_color(color(255, 0, 0, 128));
        canvas.fill_rect(2, 2, 18, 18);
        const unsigned char blue[] = {0, 0, 255, 128};
        auto& image = canvas.create_image(1, 1, 4, blue, sizeof(blue));
        canvas.set_convex_mask({vec2(10,0), vec2(30,0), vec2(30,16), vec2(10,16)});
        canvas.draw_image(12, 2, 18, 18, image);
        canvas.remove_rect_mask();
#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
        auto& program = canvas.create_shader(shader::color_matrix_asset());
        auto& material = canvas.create_material(program);
        generated::ColorMatrixParams parameters{};
        material.set_parameters(*generated::ColorMatrixParams_data(), &parameters,
                                sizeof(parameters));
        canvas.set_fill_color(color(255, 0, 0, 128));
        canvas.fill_rect(2, 22, 12, 8);
        canvas.draw_image(2, 22, 12, 8, image, material);
#endif
        auto pixels = fixture.render();
        VulkanCaptureFixture::expect(pixels, 5, 8, {128, 0, 0, 128});
        VulkanCaptureFixture::expect(pixels, 15, 8, {64, 0, 128, capture ? 192 : 255});
        VulkanCaptureFixture::expect(pixels, 25, 8, {0, 0, 128, 128});
        VulkanCaptureFixture::expect(pixels, 25, 18, {0, 0, 0, 0});
        VulkanCaptureFixture::expect(pixels, 1, 25, {0, 0, 0, 0});
#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
        VulkanCaptureFixture::expect(pixels, 5, 25, {64, 0, 128, capture ? 192 : 255});
#endif
        if (capture)
        {
            // An empty capture must clear, even after clipped material draws.
            canvas.set_clear_color(color(200, 100, 50, 128));
            fixture.target.final_layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            fixture.target.final_stage_mask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
            fixture.target.final_access_mask = VK_ACCESS_SHADER_READ_BIT;
            pixels = fixture.render();
            VulkanCaptureFixture::expect(pixels, 5, 8, {100, 50, 25, 128});
            VulkanCaptureFixture::expect(pixels, 25, 25, {100, 50, 25, 128});
            fixture.target.final_layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            fixture.target.final_stage_mask = VK_PIPELINE_STAGE_TRANSFER_BIT;
            fixture.target.final_access_mask = VK_ACCESS_TRANSFER_READ_BIT;
#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
            verify_vulkan_layer_pixels(fixture);
            verify_vulkan_gaussian_pixels(fixture);
#endif
        }
        fixture.canvas.reset();
    }

#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
    verify_vulkan_layer_budgets(fixture);
    verify_vulkan_gaussian_budgets(fixture);
    {
        const auto& asset = shader::gaussian17_asset();
        ResourceLimits limits;
        limits.max_layer_work_pixels = 78U * VulkanCaptureFixture::extent * VulkanCaptureFixture::extent;
        fixture.create(TargetAlphaMode::PremultipliedSourceOver, limits);
        verify_variable_gaussian_frames(*fixture.canvas, asset, [&] {
            return fixture.render();
        }, VulkanCaptureFixture::expect);
        fixture.canvas.reset();
        limits.max_layer_depth = 1U;
        limits.max_layer_pixels = 2U * VulkanCaptureFixture::extent * VulkanCaptureFixture::extent;
        limits.max_layer_work_pixels = 77U * VulkanCaptureFixture::extent * VulkanCaptureFixture::extent;
        fixture.create(TargetAlphaMode::PremultipliedSourceOver, limits);
        verify_effect_chain_frames(*fixture.canvas, [&] {
            return fixture.render();
        }, VulkanCaptureFixture::expect);
        fixture.canvas.reset();
    }
    verify_local_effect_frames(
        [&](ResourceLimits limits) -> Context& {
            fixture.create(TargetAlphaMode::PremultipliedSourceOver, limits);
            return *fixture.canvas;
        },
        [&] { fixture.canvas.reset(); },
        [&](Context&) { return fixture.render(); }, false);
    std::cout << "Vulkan external local effect-chain full-frame RGBA / halo / clip / budget PASS\n";
#endif
    fixture.target.format = VK_FORMAT_R8G8B8A8_SRGB;
    bool rejected_format = false;
    try { fixture.create(TargetAlphaMode::PremultipliedSourceOver); }
    catch (const std::invalid_argument&) { rejected_format = true; }
    fixture.target.format = VK_FORMAT_R8G8B8A8_UNORM;
    fixture.target.final_access_mask = VK_ACCESS_SHADER_READ_BIT;
    bool rejected_output = false;
    try { fixture.create(TargetAlphaMode::PremultipliedSourceOver); }
    catch (const std::invalid_argument&) { rejected_output = true; }
    if (!rejected_format || !rejected_output)
        check(false, "%s", (std::string("invalid Vulkan capture contract accepted")).c_str());
}
} // namespace gcanvas::test
