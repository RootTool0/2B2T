// --==:: N Language. ::==--
// Module: N -> SDK -> nbindapi

#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace nbindapi {

inline constexpr std::uint32_t abi_version = 1;

struct Text {
    const char* data;
    std::size_t size;

    std::string_view view() const noexcept {
        return size == 0 ? std::string_view{} : std::string_view{data, size};
    }
};

constexpr Text text(std::string_view value) noexcept {
    return {value.data(), value.size()};
}

enum class Syntax : std::uint32_t {
    Directive, // @name(...) or @!name(...)
    Keyword,   // name(...)
};

struct Invocation {
    Syntax syntax;
    Text name;
    Text arguments; // Exact source between '(' and ')'. Nested calls are still present.
    Text spelling;  // The entire invocation, including delimiters.
    Text path;      // UTF-8 source path.
    std::uint32_t line;
    std::uint32_t column;
    bool critical; // True for @!name(...).
};

struct Result {
    void* context;

    // Call once to submit N source, or pass empty text to remove the invocation.
    // All result text is copied by the compiler before the function returns.
    bool (*replace)(void* context, Text source);
    void (*warning)(void* context, Text message);
    void (*error)(void* context, Text message);
};

// Invocation and Result are borrowed for the duration of a callback.
using Expand = void (*)(void* user, const Invocation* invocation, const Result* result);

struct Host {
    std::uint32_t abi_version;
    std::uint32_t struct_size;
    void* context;

    // Available during initialize. The compiler copies name and retains the
    // callback and user pointer for subsequent expansions on the same thread.
    bool (*register_expansion)(void* context, Syntax syntax, Text name, Expand callback, void* user);
};

struct Plugin {
    std::uint32_t abi_version;
    std::uint32_t struct_size;
    bool (*initialize)(const Host* host);
};

} // namespace nbindapi

#ifdef _WIN32
#define NBINDAPI_EXPORT __declspec(dllexport)
#else
#define NBINDAPI_EXPORT __attribute__((visibility("default")))
#endif

// Return a descriptor that stays valid while the shared library is loaded.
#define NBINDAPI_ENTRY extern "C" NBINDAPI_EXPORT const ::nbindapi::Plugin* nbindapi_plugin_v1()
