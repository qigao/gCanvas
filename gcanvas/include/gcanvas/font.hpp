#ifndef GCANVAS_FONT_HPP
#define GCANVAS_FONT_HPP

#include <cstddef>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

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
        vec2 size;    // Size of glyph in LOADED_HEIGHT metric space
        vec2 bearing; // Offset from baseline to left/top of glyph in LOADED_HEIGHT space
        vec2 origin;  // Origin in atlas texels
        int advance;  // Horizontal offset to advance to next glyph in LOADED_HEIGHT space
        bool has_color;
        vec2 atlas_size = vec2(0.0f, 0.0f); // Size in atlas texels (0 => fallback to `size`)
    };

    class GCANVAS_API Font
    {
    public:
        virtual ~Font();
        Font(const Font&) = delete;
        Font& operator=(const Font&) = delete;

        // Metadata map of currently realized glyphs. Dynamic fonts populate
        // entries lazily as codepoints are measured or drawn.
        const std::map<char32_t, character>& get_characters() const noexcept;
        float get_line_height() const noexcept;
        float get_ascent() const noexcept;
        float get_descent() const noexcept;
        gcanvas::Image& get_image();
        bool is_color_font() const noexcept;
        bool is_msdf() const noexcept;
        float msdf_px_range() const noexcept;
        bool has_glyph(char32_t codepoint) const noexcept;

        // Ensures codepoints are realized in the glyph map and CPU atlas buffer.
        // Returns true if one or more new glyphs were packed into the atlas.
        bool ensure_glyph(char32_t codepoint) const;
        bool ensure_glyphs(const std::u32string& text) const;

        bool has_dirty_atlas() const noexcept;
        bool dirty_atlas_rows(int& out_y, int& out_height) const noexcept;
        void sync_atlas_image_pixels() const;
        void clear_dirty_atlas() const noexcept;

        std::u32string fit_substring(std::u32string text, int width, int font_size) const;
        vec2 measure_dimensions(std::u32string text, int font_size) const;

        static std::string UnicodeToUTF8(unsigned int unicode);

    protected:
        std::string _name;
        bool _is_color_font = false;
        bool _is_msdf = false;
        float _msdf_px_range = 0.0f;

        std::unique_ptr<Image> _texture_atlas;

        Font();
        // Construct metadata before publication (e.g. backend-provided
        // faces). There is no mutable metadata accessor after construction.
        Font(float line_height, std::map<char32_t, character> characters);

        void load_from_file(std::string file_path);
        void load_from_memory(const unsigned char* data, size_t size);
        void release_atlas_pixels() noexcept;
        int fit_one_substring(std::u32string text, int width, int font_size) const;
        virtual std::unique_ptr<Image> create_atlas(int width, int height, int components,
                                                    const unsigned char* data) = 0;

    private:
        struct DynamicState;

        float _line_height = 0;
        float _ascent = 0;
        float _descent = 0;
        Context* _owner = nullptr;
        mutable std::map<char32_t, character> _characters;
        mutable std::unique_ptr<DynamicState> _dynamic;
        friend class Context;
    };

} // namespace gcanvas

#endif // GCANVAS_FONT_HPP
