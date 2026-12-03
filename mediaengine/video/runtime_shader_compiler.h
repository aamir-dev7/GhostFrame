#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>

namespace ce::video_color {

struct RuntimeShaderEntry {
    const char* entry = nullptr;
    const char* target = nullptr;
    uint32_t flags = 0;
};

struct ShaderBytecodeView {
    const void* data = nullptr;
    size_t size = 0;
};

bool PrepareShaderBytecode(const char* source, size_t sourceLength, const RuntimeShaderEntry* entries, size_t count,
                           const char* logTag, const std::function<bool(const ShaderBytecodeView* shaders)>& create);

uint64_t RuntimeCompiledShaderCount();

}
