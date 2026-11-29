#pragma once
#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

namespace caliper::list_search {
struct TextOptions { bool match_case{}, whole_words{}, regex{}, fuzzy{}; };
class Matcher {
    std::wstring query_;
    TextOptions options_;
    std::optional<std::wregex> expression_;
    static bool word(wchar_t c) { return std::iswalnum(c) || c == L'_'; }
    static std::wstring folded(std::wstring s) { for (auto& c : s) c = static_cast<wchar_t>(std::towlower(c)); return s; }
public:
    Matcher(std::wstring query, TextOptions options = {}) : query_(std::move(query)), options_(options) {
        if (query_.size() > 512) throw std::invalid_argument("Search expression exceeds 512 characters");
        if (options_.regex) expression_.emplace(query_, std::regex::ECMAScript | (options_.match_case ? std::regex::flag_type{} : std::regex::icase));
        else if (!options_.match_case) query_ = folded(query_);
    }
    bool matches(const std::wstring& input) const {
        if (query_.empty()) return true;
        if (expression_) {
            for (std::wsregex_iterator i(input.begin(), input.end(), *expression_), end; i != end; ++i) {
                const auto begin = static_cast<std::size_t>(i->position()), finish = begin + i->length();
                if (!options_.whole_words || ((begin == 0 || !word(input[begin - 1])) && (finish == input.size() || !word(input[finish])))) return true;
            }
            return false;
        }
        const auto value = options_.match_case ? input : folded(input);
        if (options_.fuzzy) { std::size_t p = 0; for (auto c : value) if (p < query_.size() && c == query_[p]) ++p; return p == query_.size(); }
        for (auto p = value.find(query_); p != std::wstring::npos; p = value.find(query_, p + 1)) {
            const auto finish = p + query_.size();
            if (!options_.whole_words || ((p == 0 || !word(value[p - 1])) && (finish == value.size() || !word(value[finish])))) return true;
        }
        return false;
    }
};
struct PatternByte { std::uint8_t value{}, mask{0xff}; bool text{}; };
inline std::vector<PatternByte> parse_pattern(const std::wstring& query, bool utf16 = false) {
    std::vector<PatternByte> result;
    auto hex = [](wchar_t c) -> int { if (c >= L'0' && c <= L'9') return c - L'0'; if (c >= L'a' && c <= L'f') return c - L'a' + 10; if (c >= L'A' && c <= L'F') return c - L'A' + 10; return -1; };
    auto emit = [&](std::uint32_t c) {
        const auto start = result.size();
        const bool ascii = c < 128;
        auto byte = [&](unsigned b) { result.push_back({static_cast<std::uint8_t>(b), 0xff, true}); };
        if (utf16) { if (c > 0xffff) { c -= 0x10000; const auto h = 0xd800 + (c >> 10), l = 0xdc00 + (c & 1023); byte(h); byte(h >> 8); byte(l); byte(l >> 8); } else { byte(c); byte(c >> 8); } }
        else if (c < 0x80) byte(c);
        else if (c < 0x800) { byte(0xc0 | (c >> 6)); byte(0x80 | (c & 63)); }
        else if (c < 0x10000) { byte(0xe0 | (c >> 12)); byte(0x80 | ((c >> 6) & 63)); byte(0x80 | (c & 63)); }
        else { byte(0xf0 | (c >> 18)); byte(0x80 | ((c >> 12) & 63)); byte(0x80 | ((c >> 6) & 63)); byte(0x80 | (c & 63)); }
        for (auto i = start; i < result.size(); ++i) result[i].text = ascii && (!utf16 || i == start);
    };
    for (std::size_t i = 0; i < query.size();) {
        if (std::iswspace(query[i])) { ++i; continue; }
        if (query[i] == L'"') {
            ++i; bool closed = false;
            while (i < query.size()) {
                std::uint32_t c = query[i++];
                if (c == '"') { closed = true; break; }
                if (c == '\\') { if (i == query.size()) throw std::invalid_argument("Incomplete quoted escape"); c = query[i++]; switch (c) { case 'n': c = '\n'; break; case 'r': c = '\r'; break; case 't': c = '\t'; break; case '0': c = 0; break; case '"': case '\\': break; default: throw std::invalid_argument("Unsupported quoted escape"); } }
                if (c >= 0xd800 && c <= 0xdbff && i < query.size() && query[i] >= 0xdc00 && query[i] <= 0xdfff) c = 0x10000 + ((c - 0xd800) << 10) + (query[i++] - 0xdc00);
                if (c >= 0xd800 && c <= 0xdfff) throw std::invalid_argument("Unpaired Unicode surrogate");
                emit(c);
            }
            if (!closed) throw std::invalid_argument("Close the quoted string with a double quote");
        } else {
            const auto start = i; while (i < query.size() && !std::iswspace(query[i])) ++i;
            const auto token = query.substr(start, i - start);
            if (token == L"?") { result.push_back({0, 0, false}); continue; }
            if (token.size() != 2) throw std::invalid_argument("Use hex pairs, ?/?? wildcards, or quoted text");
            PatternByte b{0, 0, false};
            for (wchar_t c : token) { b.value <<= 4; b.mask <<= 4; if (c != L'?') { const int v = hex(c); if (v < 0) throw std::invalid_argument("Invalid hexadecimal byte"); b.value |= static_cast<std::uint8_t>(v); b.mask |= 15; } }
            result.push_back(b);
        }
        if (result.size() > 65536) throw std::invalid_argument("Byte pattern is too long");
    }
    if (result.empty()) throw std::invalid_argument("Enter a non-empty search pattern");
    return result;
}
inline bool matches_bytes(const std::vector<std::uint8_t>& data, std::size_t offset, const std::vector<PatternByte>& pattern, bool match_case = true) {
    if (pattern.empty() || offset > data.size() || pattern.size() > data.size() - offset) return false;
    for (std::size_t j = 0; j < pattern.size(); ++j) {
        auto a = data[offset + j], b = pattern[j].value;
        if (!match_case && pattern[j].text) { if (a >= 'A' && a <= 'Z') a += 32; if (b >= 'A' && b <= 'Z') b += 32; }
        if ((a & pattern[j].mask) != (b & pattern[j].mask)) return false;
    }
    return true;
}
} // namespace caliper::list_search
