#include "gcanvas/svg.hpp"
#include "tinytest.hpp"

#include <cstddef>
#include <stdexcept>

namespace
{
    constexpr const char* svg =
        "<svg xmlns='http://www.w3.org/2000/svg' width='8' height='4'>"
        "<rect width='8' height='4' fill='#ff0000'/></svg>";
}

suite("gcanvas svg")
{
    it("reports the intrinsic document size")
    {
        const auto document = gcanvas::SvgDocument::load_data(svg);
        check(document != nullptr);
        check_within(document->intrinsic_width(), 8.0f, 0.01f);
        check_within(document->intrinsic_height(), 4.0f, 0.01f);
    }

    it("rasterizes at the intrinsic size")
    {
        const auto document = gcanvas::SvgDocument::load_data(svg);
        check(document != nullptr);
        const gcanvas::SvgBitmap intrinsic = document->rasterize();
        check_false(intrinsic.empty());
        check_equal(intrinsic.width, 8);
        check_equal(intrinsic.height, 4);
        check_equal(intrinsic.rgba.size(), std::size_t{8 * 4 * 4});
        check_greater_equal(intrinsic.rgba[0], 250);
        check_less_equal(intrinsic.rgba[1], 5);
        check_less_equal(intrinsic.rgba[2], 5);
        check_greater_equal(intrinsic.rgba[3], 250);
    }

    it("rasterizes an explicit size")
    {
        const auto document = gcanvas::SvgDocument::load_data(svg);
        check(document != nullptr);
        const gcanvas::SvgBitmap scaled = document->rasterize(16, 12);
        check_false(scaled.empty());
        check_equal(scaled.width, 16);
        check_equal(scaled.height, 12);
    }

    it("rejects input that is not an SVG document")
    {
        check(gcanvas::SvgDocument::load_data("not an svg document") == nullptr);
    }

    it("rejects a non-positive raster size")
    {
        const auto document = gcanvas::SvgDocument::load_data(svg);
        check(document != nullptr);
        check_throws_as(document->rasterize(0, 4), std::invalid_argument);
    }
}
