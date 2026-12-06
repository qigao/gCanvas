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

        explicit FontAtlasPacker(unsigned int side)
        {
            if (side <= 2 * padding || side > max_side)
                throw std::invalid_argument("Invalid font atlas dimensions");
            limit_ = side - padding;
        }

        Origin place(unsigned int width, unsigned int height)
        {
            if (width == 0 || height == 0)
                return {padding, padding};
            if (width > limit_ - padding || height > limit_ - padding)
                throw std::length_error("Glyph exceeds font atlas dimensions");

            auto x = next_x_;
            auto y = row_y_;
            auto row_height = row_height_;
            if (x > limit_ - width)
            {
                x = padding;
                y += row_height + padding;
                row_height = 0;
            }
            if (y > limit_ - height)
                throw std::length_error("Font atlas capacity exceeded");

            next_x_ = x + width + padding;
            row_y_ = y;
            row_height_ = std::max(row_height, height);
            return {x, y};
        }

    private:
        static constexpr unsigned int padding = 4;
        unsigned int limit_;
        unsigned int next_x_ = padding;
        unsigned int row_y_ = padding;
        unsigned int row_height_ = 0;
    };
}

#endif
