// --==:: N Language. ::==--
// Module: N -> Compiler -> Common -> Quoted literals

#include "nlang/common/literal.h"

namespace nlang {
namespace {

void appendUtf8(std::string& out, std::uint32_t value) {
    if (value < 0x80) {
        out += static_cast<char>(value);
        return;
    }
    if (value < 0x800) {
        out += static_cast<char>(0xc0 | (value >> 6));
    } else {
        if (value < 0x10000) {
            out += static_cast<char>(0xe0 | (value >> 12));
        } else {
            out += static_cast<char>(0xf0 | (value >> 18));
            out += static_cast<char>(0x80 | ((value >> 12) & 63));
        }
        out += static_cast<char>(0x80 | ((value >> 6) & 63));
    }
    out += static_cast<char>(0x80 | (value & 63));
}

} // namespace

std::size_t decodeEscape(std::string_view raw, std::string* out) {
    if (raw.size() < 2 || raw[0] != '\\') {
        return 0;
    }
    constexpr std::string_view codes = "nrt\\'\"0abfv";
    constexpr char values[] = "\n\r\t\\'\"\0\a\b\f\v";
    static_assert(codes.size() + 1 == sizeof(values));
    const auto index = codes.find(raw[1]);
    if (index != std::string_view::npos) {
        if (out) {
            *out += values[index];
        }
        return 2;
    }
    const bool unicode = raw.starts_with("\\u{");
    if (!unicode && raw[1] != 'x') {
        return 0;
    }
    const auto digits = raw.substr(unicode ? 3 : 2, unicode ? 6 : 2);
    std::uint32_t value = 0;
    const auto parsed = std::from_chars(digits.data(), digits.data() + digits.size(), value, 16);
    if (parsed.ec != std::errc{}) {
        return 0;
    }
    const auto consumed = static_cast<std::size_t>(parsed.ptr - raw.data());
    if (unicode) {
        if (consumed == raw.size() || raw[consumed] != '}' || value > 0x10ffff ||
            (value >= 0xd800 && value <= 0xdfff)) {
            return 0;
        }
        if (out) {
            appendUtf8(*out, value);
        }
        return consumed + 1;
    }
    if (out) {
        *out += static_cast<char>(value);
    }
    return consumed;
}

std::string decodeString(std::string_view raw) {
    if (raw.size() >= 2 && (raw.front() == '"' || raw.front() == '\'') && raw.back() == raw.front()) {
        raw = raw.substr(1, raw.size() - 2);
    }
    std::string out;
    out.reserve(raw.size());
    while (!raw.empty()) {
        const auto consumed = raw.front() == '\\' ? decodeEscape(raw, &out) : 0;
        if (consumed == 0) {
            out += raw.front();
        }
        raw.remove_prefix(consumed == 0 ? 1 : consumed);
    }
    return out;
}

} // namespace nlang
