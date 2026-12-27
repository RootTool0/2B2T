// --==:: N Language. ::==--
// Module: N -> Compiler -> Common -> Numeric literals

#pragma once

#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>

namespace nlang {

// Number of source bytes in one valid escape, including the backslash. Zero on error.
// A null output asks for validation only, as used by the lexer.
std::size_t decodeEscape(std::string_view raw, std::string* out = nullptr);
std::string decodeString(std::string_view raw);

// Source tokens are unsigned. MIR may also supply a decimal result with a sign.
// Accumulate as bits so the magnitude of INT64_MIN and the full u64 range fit.
inline std::optional<std::uint64_t> integerBits(std::string_view raw) {
    const bool negative = raw.starts_with('-');
    if (negative || raw.starts_with('+')) {
        raw.remove_prefix(1);
    }
    int base = 10;
    if (raw.starts_with("0x") || raw.starts_with("0X")) {
        base = 16;
    } else if (raw.starts_with("0b") || raw.starts_with("0B")) {
        base = 2;
    } else if (raw.starts_with("0o") || raw.starts_with("0O")) {
        base = 8;
    }
    if (base != 10) {
        raw.remove_prefix(2);
    }
    std::string digits;
    if (raw.find('_') != std::string_view::npos) {
        digits = raw;
        std::erase(digits, '_');
        raw = digits;
    }
    if (raw.empty()) {
        return std::nullopt;
    }
    std::uint64_t bits = 0;
    const auto end = raw.data() + raw.size();
    const auto result = std::from_chars(raw.data(), end, bits, base);
    if (result.ec != std::errc{} || result.ptr != end) {
        return std::nullopt;
    }
    return negative ? -bits : bits;
}

// Only use after the lexer has checked the complete spelling.
inline std::int64_t parseIntLiteral(std::string_view raw) {
    return static_cast<std::int64_t>(integerBits(raw).value_or(0));
}

inline double parseFloatLiteral(std::string_view raw) {
    std::string text(raw);
    std::erase(text, '_');
    return std::strtod(text.c_str(), nullptr);
}

} // namespace nlang
