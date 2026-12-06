#ifndef GCANVAS_FONT_HPP
#define GCANVAS_FONT_HPP

#include <map>
#include <memory>
#include <utility>

#include "gcanvas/gcanvas.hpp"
#include "gcanvas/image.hpp"
#include "gcanvas/vec2.hpp"

#define LOADED_HEIGHT 64
//#define NUM_GLYPHS 128

namespace gcanvas
{
    class Context;
    struct GCANVAS_API character
    {
        vec2 size;    // Size of glyph
        vec2 bearing; // Offset from baseline to left/top of glyph
        vec2 origin;
        int advance; // Horizontal offset to advance to next glyph
        bool has_color;
    };

    class GCANVAS_API Font
    {
    public:
        virtual ~Font() = default;
        Font(const Font&) = delete;
        Font& operator=(const Font&) = delete;

        // Metadata is fixed after the Context-owned font is loaded.
        const std::map<char32_t, character>& get_characters() const noexcept;
        float get_line_height() const noexcept;
        gcanvas::Image& get_image();
        bool is_color_font();

        std::u32string fit_substring(std::u32string text, int width, int font_size) const;
        vec2 measure_dimensions(std::u32string text, int font_size) const;

        static std::string UnicodeToUTF8(unsigned int unicode);

    protected:
        std::string _name;
        bool _is_color_font = false;

        std::unique_ptr<Image> _texture_atlas;

        Font() = default;
        // Construct metadata before publication (e.g. backend-provided
        // faces). There is no mutable metadata accessor after construction.
        Font(float line_height, std::map<char32_t, character> characters)
            : _line_height(line_height), _characters(std::move(characters)) {}


        void load_from_file(std::string file_path);
        void load_from_memory(const unsigned char* data, size_t size);
        void release_atlas_pixels() noexcept;
        int fit_one_substring(std::u32string text, int width, int font_size) const;
        virtual std::unique_ptr<Image> create_atlas(int width, int height, int components,
                                                    const unsigned char* data) = 0;

    private:
        float _line_height = 0;
        Context* _owner = nullptr;
        std::map<char32_t, character> _characters;
        friend class Context;
    };

} // namespace gcanvas

#endif // GCANVAS_FONT_HPP
