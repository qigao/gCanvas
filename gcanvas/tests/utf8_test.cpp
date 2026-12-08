#include "../src/utf8.hpp"
#include "tinytest.hpp"

#include <array>
#include <stdexcept>
#include <string>

namespace
{
    const std::array<std::string, 7> malformed{{
        "\x80",
        "\xC0\xAF",
        "\xE0\x80\xAF",
        "\xED\xA0\x80",
        "\xF0\x80\x80\xAF",
        "\xF4\x90\x80\x80",
        "\xE2\x82",
    }};
}

suite("gcanvas utf8")
{
    it("decodes one-, two-, three-, and four-byte sequences")
    {
        const std::u32string decoded =
            gcanvas::detail::decode_utf8("A\xC2\xA2\xE2\x82\xAC\xF0\x9F\x98\x80");
        check(decoded == U"A\u00A2\u20AC\U0001F600");
    }

    it("rejects every malformed sequence")
    {
        for (const std::string& input : malformed)
            check_throws_as(gcanvas::detail::decode_utf8(input), std::range_error);
    }
}
