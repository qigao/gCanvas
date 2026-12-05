#include "content_hash.hpp"

#include <file/fs.h>
#include <core/error_codes.h>
#include <picosha2.h>

#include <array>
#include <stdexcept>

namespace gcanvas::shaderc
{
namespace
{
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}
} // namespace

std::string sha256(std::string_view bytes)
{
    return picosha2::hash256_hex_string(bytes.begin(), bytes.end());
}

std::string hash_file(const std::filesystem::path& path, std::size_t limit)
{
    const auto name = path.u8string();
    fs_stat_t info{};
    require(fs_stat(name.c_str(), &info) == SALTS_OK && info.is_file && info.size <= limit,
            "cannot hash bounded regular file: " + name);
    const auto handle = fs_open(name.c_str(), SALTS_FS_O_RDONLY, 0);
    require(handle != SALTS_INVALID_FILE, "cannot open for hashing: " + name);
    struct Close { file_t handle; ~Close() { fs_close(handle); } } close{handle};
    picosha2::hash256_one_by_one hash;
    std::array<unsigned char, 65536> buffer{};
    std::size_t total = 0;
    for (;;)
    {
        const int count = fs_read(handle, reinterpret_cast<char*>(buffer.data()), buffer.size());
        require(count >= 0, "cannot read for hashing: " + name);
        if (count == 0) break;
        total += static_cast<std::size_t>(count);
        require(total <= limit, "hash input exceeds its byte limit: " + name);
        hash.process(buffer.begin(), buffer.begin() + count);
    }
    hash.finish();
    return picosha2::get_hash_hex_string(hash);
}

} // namespace gcanvas::shaderc
