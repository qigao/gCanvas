#ifndef GCANVAS_MSDF_GENERATOR_HPP
#define GCANVAS_MSDF_GENERATOR_HPP

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

#include <cstdint>
#include <vector>

namespace gcanvas::detail
{
    struct MsdfGlyphBitmap
    {
        unsigned int width = 0;
        unsigned int height = 0;
        // Top-left offset of the padded bitmap in pixel units at the outline's
        // current FreeType pixel size (Y-up bearing, matching FT_GlyphSlot).
        float bearing_x = 0.0f;
        float bearing_y = 0.0f;
        // Tightly packed RGBA8 (R,G,B = MSDF, A = true single-channel SDF),
        // normalized to [0, 255] with the glyph boundary at 127.5 (0.5).
        std::vector<unsigned char> rgba;
    };

    /// Generates an MTSDF (Multi-channel + True Signed Distance Field, RGBA8)
    /// bitmap from a FreeType FT_Outline at its current pixel scale, following
    /// Viktor Chlumsky's msdfgen edge-coloring, analytical signed distance,
    /// perpendicular pseudo-distance, and error-correction formulation.
    ///
    /// Returns false if the outline contains no drawable contours (e.g. space
    /// or bitmap-only glyph).
    bool generate_mtsdf_from_outline(const FT_Outline* outline,
                                     float px_range,
                                     unsigned int padding,
                                     MsdfGlyphBitmap& out);

} // namespace gcanvas::detail

#endif // GCANVAS_MSDF_GENERATOR_HPP
