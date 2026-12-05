#include "native_schema.hpp"

#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace gcanvas::shaderc
{
namespace
{

const char* native_type(shader::ValueType type)
{
    switch (type)
    {
    case shader::ValueType::Float: return "float";
    case shader::ValueType::Float2: return "::gcanvas::shader::Float2";
    case shader::ValueType::Float3: return "::gcanvas::shader::Float3";
    case shader::ValueType::Float4: return "::gcanvas::shader::Float4";
    case shader::ValueType::Float4x4: return "::gcanvas::shader::Float4x4";
    }
    throw std::invalid_argument("unsupported native shader value type");
}

std::string float_literal(float value)
{
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::scientific << std::setprecision(std::numeric_limits<float>::max_digits10 - 1) << value << 'f';
    return text.str();
}

} // namespace

std::string emit_native_header(const shader::Schema& schema)
{
    if (const auto result = shader::validate_schema(schema); !result)
        throw std::invalid_argument(result.message);
    std::ostringstream output;
    output.imbue(std::locale::classic());
    output << "#pragma once\n\n"
              "// Generated from the asset schema; edit the schema, not this file.\n"
              "#include <gcanvas/shader_model.hpp>\n\n"
              "namespace gcanvas::generated\n{\n\n"
           << "struct " << schema.cpp_name << "\n{\n";
    for (std::size_t i = 0; i < schema.field_count; ++i)
    {
        const auto& field = schema.fields[i];
        output << "    " << native_type(field.type) << ' ' << field.name << " = ";
        if (field.type != shader::ValueType::Float) output << '{';
        for (std::size_t scalar = 0; scalar < shader::component_count(field.type); ++scalar)
        {
            if (scalar) output << ", ";
            output << float_literal(field.defaults[scalar]);
        }
        if (field.type != shader::ValueType::Float) output << '}';
        output << ";\n";
    }
    output << "};\n\n" << "cmeta_reflect_data(" << schema.cpp_name << ", \"" << schema.id << "\",\n";
    for (std::size_t i = 0; i < schema.field_count; ++i)
    {
        const auto& field = schema.fields[i];
        output << "    cmeta_data_field_id(" << native_type(field.type) << ", " << field.name
               << ", \"" << field.id << "\", ";
        if (field.type == shader::ValueType::Float)
            output << "&::cmeta_data_float, &::cmeta_type_float)\n";
        else
            output << '&' << native_type(field.type) << "_cmeta_data, &"
                   << native_type(field.type) << "_cmeta_type)\n";
    }
    output << ");\n\n"
              "static inline const ::cmeta_data_desc* " << schema.cpp_name << "_data() noexcept\n{\n"
              "    return cmeta_reflected_data(" << schema.cpp_name << ");\n}\n\n"
              "} // namespace gcanvas::generated\n";
    return output.str();
}

} // namespace gcanvas::shaderc
