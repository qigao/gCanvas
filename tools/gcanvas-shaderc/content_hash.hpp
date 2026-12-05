#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>

namespace gcanvas::shaderc
{

inline constexpr std::size_t kMaxHashInputBytes = 512U * 1024U * 1024U;

std::string sha256(std::string_view bytes);
std::string hash_file(const std::filesystem::path& path,
                      std::size_t limit = kMaxHashInputBytes);

} // namespace gcanvas::shaderc
