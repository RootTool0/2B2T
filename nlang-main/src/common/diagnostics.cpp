// --==:: N Language. ::==--
// Module: N -> Compiler -> Core -> Common -> Diagnostics

#include "nlang/common/diagnostics.h"

#include <algorithm>
#include <cstdlib>
#include <string_view>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace nlang {
namespace {

const char* severityName(Severity severity) {
    switch (severity) {
    case Severity::Error:
        return "Error";
    case Severity::Warning:
        return "Warning";
    case Severity::Note:
        return "Note";
    }
    return "Diagnostic";
}

TextStyle severityStyle(Severity severity) {
    switch (severity) {
    case Severity::Error:
        return TextStyle::Error;
    case Severity::Warning:
        return TextStyle::Warning;
    case Severity::Note:
        return TextStyle::Note;
    }
    return TextStyle::Plain;
}

void printLabel(std::FILE* out, const Diagnostic& diag, bool color) {
    const std::string id = formatErrorId(diag);
    std::fprintf(out, "%s%s%s: %s%s%s\n", terminalStyle(severityStyle(diag.severity), color), id.c_str(),
                 terminalStyle(TextStyle::Reset, color), terminalStyle(TextStyle::Plain, color), diag.message.c_str(),
                 terminalStyle(TextStyle::Reset, color));
}

} // namespace

bool terminalColorEnabled(std::FILE* out, ColorMode mode) {
    if (mode == ColorMode::Never) {
        return false;
    }
    if (mode == ColorMode::Auto) {
        const char* noColor = std::getenv("NO_COLOR");
        if (noColor && *noColor) {
            return false;
        }
        const char* terminal = std::getenv("TERM");
        if (terminal && std::string_view(terminal) == "dumb") {
            return false;
        }
    }
#ifdef _WIN32
    const intptr_t handle = _get_osfhandle(_fileno(out));
    DWORD settings = 0;
    if (handle != -1 && GetConsoleMode(reinterpret_cast<HANDLE>(handle), &settings)) {
        return SetConsoleMode(reinterpret_cast<HANDLE>(handle), settings | ENABLE_VIRTUAL_TERMINAL_PROCESSING) != 0;
    }
    return mode == ColorMode::Always;
#else
    return mode == ColorMode::Always || isatty(fileno(out)) != 0;
#endif
}

const char* terminalStyle(TextStyle style, bool enabled) {
    if (!enabled) {
        return "";
    }
    switch (style) {
    case TextStyle::Plain:
        return "\x1b[97m";
    case TextStyle::Muted:
        return "\x1b[90m";
    case TextStyle::Accent:
        return "\x1b[38;5;229m";
    case TextStyle::Warning:
        return "\x1b[38;5;208m";
    case TextStyle::Error:
        return "\x1b[91m";
    case TextStyle::Note:
        return "\x1b[95m";
    case TextStyle::Reset:
        return "\x1b[0m";
    }
    return "";
}

void printDiagnostic(std::FILE* out, const Diagnostic& diag, ColorMode color) {
    printLabel(out, diag, terminalColorEnabled(out, color));
}

const char* stageName(Stage stage) {
    switch (stage) {
    case Stage::Lexer:
        return "lexer";
    case Stage::Parser:
        return "parser";
    case Stage::Sema:
        return "sema";
    case Stage::ForwardCheck:
        return "forward check";
    case Stage::Backend:
        return "backend";
    case Stage::Driver:
        return "driver";
    case Stage::ACEC:
        return "ACEC";
    }
    return "unknown";
}

std::string formatErrorId(const Diagnostic& diag) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%s [%u:%02u:%02u]", severityName(diag.severity),
                  static_cast<unsigned>(diag.stage), diag.section, diag.code);
    return std::string(buffer);
}

void Diagnostics::error(Stage stage, std::uint32_t section, std::uint32_t code, std::string message, SourceSpan span) {
    ++errorCount_;
    diagnostics_.push_back(Diagnostic{stage, section, code, std::move(message), span, Severity::Error});
}

void Diagnostics::warn(Stage stage, std::uint32_t section, std::uint32_t code, std::string message, SourceSpan span) {
    ++warningCount_;
    diagnostics_.push_back(Diagnostic{stage, section, code, std::move(message), span, Severity::Warning});
}

void Diagnostics::note(Stage stage, std::uint32_t section, std::uint32_t code, std::string message, SourceSpan span) {
    diagnostics_.push_back(Diagnostic{stage, section, code, std::move(message), span, Severity::Note});
}

void Diagnostics::printAll(std::FILE* out, const SourceManager& sources, ColorMode mode) const {
    const bool color = terminalColorEnabled(out, mode);
    for (const Diagnostic& diag : diagnostics_) {
        printLabel(out, diag, color);

        if (!diag.span.valid() || !sources.has(diag.span.source)) {
            continue;
        }

        const LineCol lc = sources.lineCol(diag.span.source, diag.span.offset);
        const std::string_view line = sources.lineText(diag.span.source, lc.line);
        if (line.empty() && lc.column > 1) {
            continue;
        }

        const std::string lineNumber = std::to_string(lc.line);
        const std::string gutter(lineNumber.size(), ' ');
        const char* muted = terminalStyle(TextStyle::Muted, color);
        const char* reset = terminalStyle(TextStyle::Reset, color);
        std::fprintf(out, "  %s--> %s:%u:%u%s\n", muted, sources.file(diag.span.source).path.c_str(), lc.line,
                     lc.column, reset);
        std::fprintf(out, "%s  %s |%s\n", muted, gutter.c_str(), reset);
        std::fprintf(out, "%s  %s |%s %.*s\n", muted, lineNumber.c_str(), reset, static_cast<int>(line.size()),
                     line.data());

        // The lexer reports length in bytes; clamp the underline to the line.
        std::size_t underline = diag.span.length == 0 ? 1 : diag.span.length;
        const std::size_t available = lc.column - 1 < line.size() ? line.size() - (lc.column - 1) : 1;
        underline = std::max<std::size_t>(1, std::min(underline, available));

        std::string caret(line.substr(0, lc.column - 1));
        for (char& ch : caret) {
            if (ch != '\t') {
                ch = ' ';
            }
        }
        std::fprintf(out, "%s  %s |%s %s%s^", muted, gutter.c_str(), reset, caret.c_str(),
                     terminalStyle(severityStyle(diag.severity), color));
        for (std::size_t i = 1; i < underline; ++i) {
            std::fputc('~', out);
        }
        std::fprintf(out, "%s\n", reset);
    }
}

} // namespace nlang
