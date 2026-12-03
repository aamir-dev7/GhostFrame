#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace ce::precompiled_shaders {

struct Bytecode {
    const uint8_t* data = nullptr;
    size_t size = 0;
    explicit operator bool() const { return data && size; }
};

uint64_t RequestKey(std::string_view source, const char* entry, const char* target, uint32_t flags);
Bytecode Find(std::string_view source, const char* entry, const char* target, uint32_t flags);
size_t EntryCount();

}
