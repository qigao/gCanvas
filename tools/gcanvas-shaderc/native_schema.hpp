#pragma once

#include <gcanvas/shader_model.hpp>

#include <string>

namespace gcanvas::shaderc
{

// The caller writes this deterministic output beside the compiled asset.
// Invalid schemas throw std::invalid_argument; the source schema is never
// duplicated as an editable native field list.
std::string emit_native_header(const shader::Schema& schema);

} // namespace gcanvas::shaderc
