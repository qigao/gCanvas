#include "font_impl_vulkan.hpp"

#include <iostream>
#include <map>
#include <vector>

#include "image_impl_vulkan.hpp"

namespace gcanvas
{
    FontImplVulkan::FontImplVulkan(std::string file_path)
    {
        load_from_file(file_path);

        _loaded = true;
    }

    FontImplVulkan::FontImplVulkan(const unsigned char* buffer, size_t size)
    {
        load_from_memory(buffer, size);

        _loaded = true;
    }

    void FontImplVulkan::upload(const VkCommandPool& commandPool, const VkQueue& queue)
    {
        if (!_loaded)
            return;

        sync_atlas_image_pixels();
        auto* iiv = static_cast<ImageImplVulkan*>(_texture_atlas.get());
        iiv->upload(commandPool, queue);
        release_atlas_pixels();
        clear_dirty_atlas();

        _uploaded = true;
    }

    void FontImplVulkan::sync_atlas(const VkCommandPool& commandPool, const VkQueue& queue)
    {
        if (!_loaded)
            return;
        if (!_uploaded)
        {
            upload(commandPool, queue);
            return;
        }
        if (!has_dirty_atlas())
            return;

        sync_atlas_image_pixels();
        auto* iiv = static_cast<ImageImplVulkan*>(_texture_atlas.get());
        iiv->upload_update(commandPool, queue);
        clear_dirty_atlas();
    }

    std::unique_ptr<Image> FontImplVulkan::create_atlas(int width, int height, int components,
                                                       const unsigned char* data)
    {
        const auto size = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) *
                          static_cast<std::size_t>(components);
        ImageConfig config{};
        if (components == 1)
            config.channel_mapping = ImageChannelMapping::CoverageR8;
        return std::make_unique<ImageImplVulkan>(width, height, components, data, size, config);
    }

} // namespace gcanvas
