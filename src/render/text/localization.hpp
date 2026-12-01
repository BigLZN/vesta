#pragma once

#include <string_view>

namespace render::localization
{

enum class id : int
{
    en = 0,
    fr = 1,
    ru = 2,
    count
};

[[nodiscard]] id current();

[[nodiscard]] const char* code(id value);

[[nodiscard]] const char* tr(const char* english);

[[nodiscard]] std::string_view tr(std::string_view english);

}