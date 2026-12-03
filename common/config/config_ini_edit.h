#pragma once

#include <string_view>

#include "config_ini_reader.h"

namespace ce::config_text {

enum class IniEditStatus {
    kChanged,
    kUnchanged,
    kNotFound,
    kInvalidSection,
    kInvalidKey,
    kInvalidValue,
};

IniEditStatus SetIniValue(IniDocument* document, std::string_view section, std::string_view key,
                          std::string_view value);
IniEditStatus RemoveIniValue(IniDocument* document, std::string_view section, std::string_view key);

}
