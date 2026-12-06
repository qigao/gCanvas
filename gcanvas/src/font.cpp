#include "font_atlas_packer.hpp"
#include "gcanvas/font.hpp"
#include "text_glyph_layout.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include <algorithm>
#include <fstream>
#include <math.h>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace gcanvas
{
    const std::map<char32_t, character>& Font::get_characters() const noexcept
    {
        return _characters;
    }

    float Font::get_line_height() const noexcept
    {
        return _line_height;
    }

    gcanvas::Image& Font::get_image()
    {
        return *_texture_atlas;
    }

    bool Font::is_color_font()
    {
        return _is_color_font;
    }

    std::u32string Font::fit_substring(std::u32string text, int width, int font_size) const
    {
        std::u32string _ret = U"";
        int index = fit_one_substring(text, width, font_size);

        if (index < text.size())
        {
            _ret = text.substr(0, index);

            int start = 0;
            int text_len = (int)(text.size() - 1);
            while (index <= text_len)
            {
                start = index;
                index += fit_one_substring(text.substr(index), width, font_size);
                std::u32string line = text.substr(start, index - start);
                if (line[0] == ' ')
                {
                    line = line.substr(1, line.size() - 1);
                }
                if (_ret[_ret.size() - 1] == '\n')
                {
                    _ret += line;
                }
                else
                {
                    _ret += U"\n" + line;
                }
            }
        }
        else
        {
            _ret = text;
        }

        return _ret;
    }

    vec2 Font::measure_dimensions(std::u32string text, int font_size) const
    {
        float x = 0;
        float y = 0;
        float width = 0;
        float height = 0;

        float scale = (float)font_size / LOADED_HEIGHT;

        for (auto& token : text)
        {
            character ch = detail::lookup_glyph(_characters, token);

            if (token == '\n')
            {
                if (x > width)
                {
                    width = x;
                }

                y += _line_height * scale;
                x = 0;

                continue;
            }

            float xpos = x + ch.bearing.x() * scale;
            float ypos = y + (LOADED_HEIGHT - ch.bearing.y()) * scale;

            float text_width = ch.size.x() * scale;
            float text_height = ch.size.y() * scale;

            x += ch.advance * scale;
        }
        if (x > width)
        {
            width = x;
        }

        height = y + _line_height * scale;

        return gcanvas::vec2(width, height);
    }

    std::string Font::UnicodeToUTF8(unsigned int unicode)
    {
        std::string out;

        if (unicode <= 0x7f)
            out.append(1, static_cast<char>(unicode));
        else if (unicode <= 0x7ff)
        {
            out.append(1, static_cast<char>(0xc0 | ((unicode >> 6) & 0x1f)));
            out.append(1, static_cast<char>(0x80 | (unicode & 0x3f)));
        }
        else if (unicode <= 0xffff)
        {
            out.append(1, static_cast<char>(0xe0 | ((unicode >> 12) & 0x0f)));
            out.append(1, static_cast<char>(0x80 | ((unicode >> 6) & 0x3f)));
            out.append(1, static_cast<char>(0x80 | (unicode & 0x3f)));
        }
        else
        {
            out.append(1, static_cast<char>(0xf0 | ((unicode >> 18) & 0x07)));
            out.append(1, static_cast<char>(0x80 | ((unicode >> 12) & 0x3f)));
            out.append(1, static_cast<char>(0x80 | ((unicode >> 6) & 0x3f)));
            out.append(1, static_cast<char>(0x80 | (unicode & 0x3f)));
        }
        return out;
    }

    void Font::load_from_file(std::string file_path)
    {
        std::ifstream file(file_path, std::ios::binary | std::ios::ate);
        if (!file)
        {
            throw std::runtime_error("Font not found: " + file_path);
        }
        const auto file_size = static_cast<std::size_t>(file.tellg());
        if (file_size == 0)
        {
            throw std::runtime_error("Font file is empty: " + file_path);
        }
        std::vector<unsigned char> file_buffer(file_size);
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(file_buffer.data()),
                       static_cast<std::streamsize>(file_size)))
        {
            throw std::runtime_error("Could not read font: " + file_path);
        }
        load_from_memory(file_buffer.data(), file_buffer.size());
    }

    void Font::load_from_memory(const unsigned char* data, size_t size)
    {
        if (_owner != nullptr)
            throw std::logic_error("Cannot reload a Context-owned font");

        if (data == nullptr || size == 0)
        {
            throw std::invalid_argument("Font memory must not be empty");
        }
        FT_Library ft_library = nullptr;
        FT_Face face = nullptr;
        FT_Error ft_error;

        ft_error = FT_Init_FreeType(&ft_library);
        if (ft_error)
        {
            throw std::runtime_error("FreeType initialization failed");
        }
        auto library_guard =
            std::unique_ptr<std::remove_pointer_t<FT_Library>, decltype(&FT_Done_FreeType)>(
                ft_library, &FT_Done_FreeType);

        ft_error = FT_New_Memory_Face(ft_library, data, (FT_Long)size, 0, &face);
        if (ft_error)
        {
            throw std::runtime_error(ft_error == FT_Err_Unknown_File_Format
                                         ? "Unsupported font format"
                                         : "Could not create a FreeType font face");
        }
        auto face_guard = std::unique_ptr<std::remove_pointer_t<FT_Face>, decltype(&FT_Done_Face)>(
            face, &FT_Done_Face);

        const char* postscript_name = FT_Get_Postscript_Name(face);
        std::string name = postscript_name ? postscript_name : "";
        FT_Set_Pixel_Sizes(face, 0, LOADED_HEIGHT);
        const auto line_height = static_cast<float>(face->size->metrics.height >> 6);

        const bool is_color_font = FT_HAS_COLOR(face);
        const unsigned int components = is_color_font ? 4U : 1U;
        const FT_Int32 flags = FT_LOAD_RENDER | (is_color_font ? FT_LOAD_COLOR : 0);

        // Estimate a tight power-of-two atlas width using typical glyph aspect ratios,
        // and crop the height to the actual packed rows so we never waste tens of MB
        // on empty square padding.
        const double estimated_area =
            static_cast<double>(face->num_glyphs) * (line_height * 0.6 + 4.0) * (line_height + 4.0);
        unsigned int tex_width = 64;
        while (static_cast<double>(tex_width) * static_cast<double>(tex_width) < estimated_area &&
               tex_width < detail::FontAtlasPacker::max_side)
            tex_width <<= 1;

        std::vector<unsigned char> pixels;
        std::map<char32_t, character> characters;
        unsigned int tex_height = 0;

        for (;;)
        {
            pixels.clear();
            characters.clear();
            detail::FontAtlasPacker packer(tex_width, detail::FontAtlasPacker::max_side);
            const unsigned int initial_rows = (std::min)(tex_width, 256U);
            pixels.assign(static_cast<std::size_t>(tex_width) * initial_rows * components, 0);

            bool overflowed = false;
            FT_UInt gindex;
            FT_ULong charcode = FT_Get_First_Char(face, &gindex);
            while (gindex != 0)
            {
                if (FT_Load_Glyph(face, gindex, flags))
                    throw std::runtime_error("Could not rasterize font glyph");
                const FT_Bitmap* bmp = &face->glyph->bitmap;
                detail::FontAtlasPacker::Origin origin{};
                try
                {
                    origin = packer.place(bmp->width, bmp->rows);
                }
                catch (const std::length_error&)
                {
                    if (tex_width < detail::FontAtlasPacker::max_side)
                    {
                        overflowed = true;
                        break;
                    }
                    throw;
                }
                const unsigned int pen_x = origin.x;
                const unsigned int pen_y = origin.y;

                const unsigned int required_height = packer.used_height();
                const std::size_t required_bytes =
                    static_cast<std::size_t>(tex_width) * required_height * components;
                if (required_bytes > pixels.size())
                {
                    const unsigned int current_rows =
                        static_cast<unsigned int>(pixels.size() / (static_cast<std::size_t>(tex_width) * components));
                    const unsigned int next_rows = (std::min)(
                        detail::FontAtlasPacker::max_side,
                        (std::max)(required_height, current_rows * 2U));
                    pixels.resize(static_cast<std::size_t>(tex_width) * next_rows * components, 0);
                }

                if (is_color_font && bmp->pixel_mode == FT_PIXEL_MODE_BGRA)
                {
                    for (unsigned int row = 0; row < bmp->rows; ++row)
                    {
                        const std::size_t y = static_cast<std::size_t>(pen_y + row);
                        for (unsigned int col = 0; col < bmp->width; ++col)
                        {
                            const std::size_t x = static_cast<std::size_t>(pen_x + col);
                            const std::size_t dst = (y * tex_width + x) * 4U;
                            const std::size_t src =
                                static_cast<std::size_t>(row) * static_cast<std::size_t>(bmp->pitch) +
                                static_cast<std::size_t>(col) * 4U;
                            pixels[dst + 0] = bmp->buffer[src + 2];
                            pixels[dst + 1] = bmp->buffer[src + 1];
                            pixels[dst + 2] = bmp->buffer[src + 0];
                            pixels[dst + 3] = bmp->buffer[src + 3];
                        }
                    }
                }
                else if (is_color_font)
                {
                    for (unsigned int row = 0; row < bmp->rows; ++row)
                    {
                        const std::size_t y = static_cast<std::size_t>(pen_y + row);
                        for (unsigned int col = 0; col < bmp->width; ++col)
                        {
                            const std::size_t x = static_cast<std::size_t>(pen_x + col);
                            const unsigned char p =
                                bmp->buffer[row * bmp->pitch + col];
                            const std::size_t dst = (y * tex_width + x) * 4U;
                            pixels[dst + 0] = p;
                            pixels[dst + 1] = p;
                            pixels[dst + 2] = p;
                            pixels[dst + 3] = p;
                        }
                    }
                }
                else
                {
                    for (unsigned int row = 0; row < bmp->rows; ++row)
                    {
                        const std::size_t y = static_cast<std::size_t>(pen_y + row);
                        for (unsigned int col = 0; col < bmp->width; ++col)
                        {
                            const std::size_t x = static_cast<std::size_t>(pen_x + col);
                            pixels[y * tex_width + x] = bmp->buffer[row * bmp->pitch + col];
                        }
                    }
                }

                character character = {
                    vec2((float)(face->glyph->bitmap.width), (float)(bmp->rows)),
                    vec2((float)(face->glyph->bitmap_left), (float)(face->glyph->bitmap_top)),
                    vec2((float)(pen_x), (float)(pen_y)), (int)(face->glyph->advance.x >> 6),
                    (bmp->pixel_mode >= FT_PIXEL_MODE_LCD)
                };

                characters.emplace(static_cast<char32_t>(charcode), character);
                charcode = FT_Get_Next_Char(face, charcode, &gindex);
            }

            if (overflowed)
            {
                tex_width = (std::min)(tex_width << 1, detail::FontAtlasPacker::max_side);
                continue;
            }

            tex_height = (std::max)(16U, packer.used_height());
            pixels.resize(static_cast<std::size_t>(tex_width) * tex_height * components);
            break;
        }

        auto atlas = create_atlas(static_cast<int>(tex_width), static_cast<int>(tex_height),
                                  static_cast<int>(components), pixels.data());
        _name.swap(name);
        _characters.swap(characters);
        _line_height = line_height;
        _is_color_font = is_color_font;
        _texture_atlas = std::move(atlas);
    }

    void Font::release_atlas_pixels() noexcept
    {
        if (_texture_atlas != nullptr)
            _texture_atlas->release_cpu_pixels();
    }

    int Font::fit_one_substring(std::u32string text, int width, int font_size) const
    {
        int character_index = 0;
        int last_word_index = 0;
        float x = 0;
        float y = 0;

        float scale = (float)font_size / LOADED_HEIGHT;

        for (auto& token : text)
        {
            character ch = detail::lookup_glyph(_characters, token);

            if (token == '\n')
            {
                y += _line_height * scale;
                x = 0;

                return character_index + 1;
            }

            float xpos = x + ch.bearing.x() * scale;
            float ypos = y + (LOADED_HEIGHT - ch.bearing.y()) * scale;

            float text_width = ch.size.x() * scale;
            float text_height = ch.size.y() * scale;

            x += ch.advance * scale;

            if (token == ' ')
            {
                if ((width - x) < 0)
                {
                    return last_word_index;
                }
                else
                {
                    last_word_index = character_index;
                }
            }
            ++character_index;
        }

        return character_index;
    }

} // namespace gcanvas
