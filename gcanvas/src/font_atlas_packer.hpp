#ifndef GCANVAS_FONT_ATLAS_PACKER_HPP
#define GCANVAS_FONT_ATLAS_PACKER_HPP

#include <algorithm>
#include <stdexcept>

namespace gcanvas::detail
{
    class FontAtlasPacker
    {
    public:
        static constexpr unsigned int max_side = 8192;

        struct Origin
        {
            unsigned int x;
            unsigned int y;
        };

        explicit FontAtlasPacker(unsigned int side) : FontAtlasPacker(side, side) {}

        FontAtlasPacker(unsigned int width, unsigned int height)
        {
            if (width <= 2 * padding || width > max_side ||
                height <= 2 * padding || height > max_side)
                throw std::invalid_argument("Invalid font atlas dimensions");
            limit_x_ = width - padding;
            limit_y_ = height - padding;
        }

        Origin place(unsigned int width, unsigned int height)
        {
            if (width == 0 || height == 0)
                return {padding, padding};
            if (width > limit_x_ - padding || height > limit_y_ - padding)
                throw std::length_error("Glyph exceeds font atlas dimensions");

            auto x = next_x_;
            auto y = row_y_;
            auto row_height = row_height_;
            if (x > limit_x_ - width)
            {
                x = padding;
                y += row_height + padding;
                row_height = 0;
            }
            if (y > limit_y_ - height)
                throw std::length_error("Font atlas capacity exceeded");

            next_x_ = x + width + padding;
            row_y_ = y;
            row_height_ = std::max(row_height, height);
            return {x, y};
        }

        unsigned int used_height() const noexcept
        {
            return row_y_ + row_height_ + padding;
        }

    private:
        static constexpr unsigned int padding = 4;
        unsigned int limit_x_;
        unsigned int limit_y_;
        unsigned int next_x_ = padding;
        unsigned int row_y_ = padding;
        unsigned int row_height_ = 0;
    };
}

#endif
