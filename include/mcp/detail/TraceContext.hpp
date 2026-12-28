#pragma once

#include <cstddef>
#include <string_view>

namespace mcp { namespace detail {

inline constexpr std::size_t kMaxTraceparentBytes = 1024;
inline constexpr std::size_t kMaxTracestateBytes = 512;
inline constexpr std::size_t kMaxBaggageBytes = 8192;
inline constexpr std::size_t kMaxTracestateEntries = 32;
inline constexpr std::size_t kMaxBaggageEntries = 64;

inline bool IsLowerHex(std::string_view value) {
    if (value.empty()) return false;
    for (char c : value) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

inline bool IsAllZeros(std::string_view value) {
    if (value.empty()) return false;
    for (char c : value) {
        if (c != '0') return false;
    }
    return true;
}

inline bool IsHttpToken(std::string_view value) {
    if (value.empty()) return false;
    for (unsigned char c : value) {
        const bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                           (c >= '0' && c <= '9');
        const bool special = c == '!' || c == '#' || c == '$' || c == '%' || c == '&' ||
                             c == '\'' || c == '*' || c == '+' || c == '-' || c == '.' ||
                             c == '^' || c == '_' || c == '`' || c == '|' || c == '~';
        if (!alnum && !special) return false;
    }
    return true;
}

inline bool IsValidTraceparent(std::string_view value) {
    if (value.empty() || value.size() > kMaxTraceparentBytes) return false;
    std::size_t dashes = 0;
    for (char c : value) {
        if (c == '-') ++dashes;
    }
    if (dashes < 3 || dashes > 4) return false;

    std::string_view parts[5];
    std::size_t count = 0;
    std::size_t start = 0;
    for (std::size_t i = 0; i < value.size() && count < 5; ++i) {
        if (value[i] == '-') {
            parts[count++] = value.substr(start, i - start);
            start = i + 1;
        }
    }
    parts[count++] = value.substr(start);

    if (!IsLowerHex(parts[0]) || parts[0].size() != 2 || parts[0] == "ff") return false;
    if (!IsLowerHex(parts[1]) || parts[1].size() != 32 || IsAllZeros(parts[1])) return false;
    if (!IsLowerHex(parts[2]) || parts[2].size() != 16 || IsAllZeros(parts[2])) return false;
    if (!IsLowerHex(parts[3]) || parts[3].size() != 2) return false;
    if (count == 4) return parts[0] == "00";
    if (parts[0] == "00" || parts[4].empty()) return false;
    for (unsigned char c : parts[4]) {
        if (c < 0x21 || c > 0x7E || c == '-') return false;
    }
    return true;
}

inline bool IsValidTracestate(std::string_view value) {
    if (value.empty() || value.size() > kMaxTracestateBytes) return false;
    std::size_t entries = 0;
    std::size_t pos = 0;
    while (true) {
        const auto comma = value.find(',', pos);
        const auto entry = comma == std::string_view::npos
            ? value.substr(pos) : value.substr(pos, comma - pos);
        if (entry.empty() || entry.size() > 256) return false;
        const auto eq = entry.find('=');
        if (eq == std::string_view::npos || eq == 0) return false;
        const auto key = entry.substr(0, eq);
        const auto val = entry.substr(eq + 1);
        const char first = key[0];
        if (!((first >= 'a' && first <= 'z') || (first >= '0' && first <= '9'))) return false;
        for (char c : key) {
            const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                            c == '_' || c == '-' || c == '*' || c == '/';
            if (!ok) return false;
        }
        for (unsigned char c : val) {
            if (c < 0x20 || c == 0x7F || c == ',' || c == '=') return false;
        }
        ++entries;
        if (entries > kMaxTracestateEntries) return false;
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }
    return entries > 0;
}

inline bool IsValidBaggage(std::string_view value) {
    if (value.empty() || value.size() > kMaxBaggageBytes) return false;
    std::size_t entries = 0;
    std::size_t pos = 0;
    while (true) {
        const auto comma = value.find(',', pos);
        const auto member = comma == std::string_view::npos
            ? value.substr(pos) : value.substr(pos, comma - pos);
        const auto semi = member.find(';');
        const auto pair = semi == std::string_view::npos ? member : member.substr(0, semi);
        const auto eq = pair.find('=');
        if (eq == std::string_view::npos || eq == 0) return false;
        if (!IsHttpToken(pair.substr(0, eq))) return false;
        for (unsigned char c : pair.substr(eq + 1)) {
            if (c < 0x21 || c > 0x7E || c == ',' || c == ';' || c == '\\' || c == '"')
                return false;
        }
        if (semi != std::string_view::npos) {
            std::size_t p = semi;
            while (p < member.size()) {
                const auto next = member.find(';', p + 1);
                const auto prop = next == std::string_view::npos
                    ? member.substr(p + 1) : member.substr(p + 1, next - p - 1);
                const auto peq = prop.find('=');
                if (peq == std::string_view::npos || peq == 0) return false;
                if (!IsHttpToken(prop.substr(0, peq)) || !IsHttpToken(prop.substr(peq + 1)))
                    return false;
                if (next == std::string_view::npos) break;
                p = next;
            }
        }
        ++entries;
        if (entries > kMaxBaggageEntries) return false;
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }
    return entries > 0;
}

}} // namespace mcp::detail
