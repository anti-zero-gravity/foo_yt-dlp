#include "stdafx.h"
#include "youtube_utils.h"
#include "config.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwctype>

namespace fb2k_playsound {

namespace {

std::string to_lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::wstring to_lower_wide(std::wstring_view s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t c : s) {
        out.push_back(static_cast<wchar_t>(std::towlower(c)));
    }
    return out;
}

bool is_valid_video_id_char(char c) {
    unsigned char uc = static_cast<unsigned char>(c);
    return std::isalnum(uc) != 0 || c == '_' || c == '-';
}

bool is_valid_video_id(std::string_view id) {
    if (id.size() != 11) return false;
    for (char c : id) {
        if (!is_valid_video_id_char(c)) return false;
    }
    return true;
}

std::string trim_ascii(std::string_view sv) {
    size_t b = 0;
    size_t e = sv.size();
    while (b < e && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
    return std::string(sv.substr(b, e - b));
}

// ============================================================================
// Minimal UTF-8 JSON parser for yt-dlp -J --flat-playlist output
// ============================================================================

struct JsonValue {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    double number_val = 0.0;
    std::string string_val;
    std::vector<JsonValue> array_val;
    std::vector<std::pair<std::string, JsonValue>> object_val;

    const JsonValue* find(std::string_view key) const {
        if (type != Type::Object) return nullptr;
        for (const auto& kv : object_val) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }

    std::string as_string() const {
        if (type == Type::String) return string_val;
        return {};
    }

    double as_number() const {
        if (type == Type::Number) return number_val;
        if (type == Type::String && !string_val.empty()) {
            char* endp = nullptr;
            double v = std::strtod(string_val.c_str(), &endp);
            if (endp && endp != string_val.c_str()) return v;
        }
        return 0.0;
    }
};

void append_utf8_codepoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

class JsonParser {
public:
    explicit JsonParser(std::string_view src) : m_src(src) {}

    bool parse(JsonValue& out) {
        skip_ws();
        if (!parse_value(out, 0)) return false;
        skip_ws();
        return true;
    }

private:
    static constexpr int kMaxDepth = 48;

    void skip_ws() {
        while (m_pos < m_src.size()) {
            unsigned char c = static_cast<unsigned char>(m_src[m_pos]);
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++m_pos;
            } else {
                break;
            }
        }
    }

    bool parse_hex4(uint32_t& out) {
        if (m_pos + 4 > m_src.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = m_src[m_pos++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(10 + (c - 'a'));
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(10 + (c - 'A'));
            else return false;
        }
        out = v;
        return true;
    }

    bool parse_string(std::string& out) {
        if (m_pos >= m_src.size() || m_src[m_pos] != '"') return false;
        ++m_pos;
        out.clear();
        while (m_pos < m_src.size()) {
            char c = m_src[m_pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (m_pos >= m_src.size()) return false;
                char esc = m_src[m_pos++];
                switch (esc) {
                    case '"':  out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/':  out.push_back('/'); break;
                    case 'b':  out.push_back('\b'); break;
                    case 'f':  out.push_back('\f'); break;
                    case 'n':  out.push_back('\n'); break;
                    case 'r':  out.push_back('\r'); break;
                    case 't':  out.push_back('\t'); break;
                    case 'u': {
                        uint32_t u1 = 0;
                        if (!parse_hex4(u1)) return false;
                        if (u1 >= 0xD800u && u1 <= 0xDBFFu &&
                            m_pos + 2 <= m_src.size() &&
                            m_src[m_pos] == '\\' && m_src[m_pos + 1] == 'u') {
                            m_pos += 2;
                            uint32_t u2 = 0;
                            if (!parse_hex4(u2)) return false;
                            if (u2 >= 0xDC00u && u2 <= 0xDFFFu) {
                                uint32_t cp = 0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
                                append_utf8_codepoint(out, cp);
                            }
                        } else {
                            append_utf8_codepoint(out, u1);
                        }
                        break;
                    }
                    default:
                        out.push_back(esc);
                        break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

    bool parse_number(double& out) {
        size_t start = m_pos;
        if (m_pos < m_src.size() && m_src[m_pos] == '-') ++m_pos;
        while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        if (m_pos < m_src.size() && m_src[m_pos] == '.') {
            ++m_pos;
            while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        }
        if (m_pos < m_src.size() && (m_src[m_pos] == 'e' || m_src[m_pos] == 'E')) {
            ++m_pos;
            if (m_pos < m_src.size() && (m_src[m_pos] == '+' || m_src[m_pos] == '-')) ++m_pos;
            while (m_pos < m_src.size() && std::isdigit(static_cast<unsigned char>(m_src[m_pos]))) ++m_pos;
        }
        if (m_pos == start) return false;
        std::string tmp(m_src.substr(start, m_pos - start));
        char* endp = nullptr;
        out = std::strtod(tmp.c_str(), &endp);
        return endp && endp != tmp.c_str();
    }

    bool parse_value(JsonValue& out, int depth) {
        if (depth > kMaxDepth) return false;
        skip_ws();
        if (m_pos >= m_src.size()) return false;
        char c = m_src[m_pos];
        if (c == '"') {
            out.type = JsonValue::Type::String;
            return parse_string(out.string_val);
        }
        if (c == '{') {
            ++m_pos;
            out.type = JsonValue::Type::Object;
            skip_ws();
            if (m_pos < m_src.size() && m_src[m_pos] == '}') {
                ++m_pos;
                return true;
            }
            for (;;) {
                skip_ws();
                std::string key;
                if (!parse_string(key)) return false;
                skip_ws();
                if (m_pos >= m_src.size() || m_src[m_pos] != ':') return false;
                ++m_pos;
                JsonValue val;
                if (!parse_value(val, depth + 1)) return false;
                out.object_val.emplace_back(std::move(key), std::move(val));
                skip_ws();
                if (m_pos >= m_src.size()) return false;
                if (m_src[m_pos] == ',') {
                    ++m_pos;
                    continue;
                }
                if (m_src[m_pos] == '}') {
                    ++m_pos;
                    return true;
                }
                return false;
            }
        }
        if (c == '[') {
            ++m_pos;
            out.type = JsonValue::Type::Array;
            skip_ws();
            if (m_pos < m_src.size() && m_src[m_pos] == ']') {
                ++m_pos;
                return true;
            }
            for (;;) {
                JsonValue elem;
                if (!parse_value(elem, depth + 1)) return false;
                out.array_val.push_back(std::move(elem));
                skip_ws();
                if (m_pos >= m_src.size()) return false;
                if (m_src[m_pos] == ',') {
                    ++m_pos;
                    continue;
                }
                if (m_src[m_pos] == ']') {
                    ++m_pos;
                    return true;
                }
                return false;
            }
        }
        if (m_src.substr(m_pos, 4) == "true") {
            m_pos += 4;
            out.type = JsonValue::Type::Bool;
            return true;
        }
        if (m_src.substr(m_pos, 5) == "false") {
            m_pos += 5;
            out.type = JsonValue::Type::Bool;
            return true;
        }
        if (m_src.substr(m_pos, 4) == "null") {
            m_pos += 4;
            out.type = JsonValue::Type::Null;
            return true;
        }
        out.type = JsonValue::Type::Number;
        return parse_number(out.number_val);
    }

    std::string_view m_src;
    size_t m_pos = 0;
};

void extract_meta_from_json_object(const JsonValue& obj, YoutubeTrackMeta& out) {
    if (const JsonValue* v = obj.find("id")) {
        std::string id = v->as_string();
        if (is_valid_video_id(id)) {
            out.video_id = id;
        }
    }
    if (out.video_id.empty()) {
        if (const JsonValue* v = obj.find("url")) {
            out.video_id = extract_video_id(v->as_string());
        }
    }
    if (!out.video_id.empty()) {
        out.watch_url = make_watch_url(out.video_id);
    }
    if (const JsonValue* v = obj.find("title")) {
        out.title = v->as_string();
    }
    if (const JsonValue* v = obj.find("uploader")) {
        out.uploader = v->as_string();
    }
    if (out.uploader.empty()) {
        if (const JsonValue* v = obj.find("channel")) {
            out.uploader = v->as_string();
        }
    }
    if (const JsonValue* v = obj.find("upload_date")) {
        out.upload_date = v->as_string();
    }
    if (const JsonValue* v = obj.find("duration")) {
        double d = v->as_number();
        if (d > 0.0) out.duration_sec = d;
    }
}

} // namespace

// ============================================================================
// URL Classification & Video ID Extraction
// ============================================================================

bool is_yt_scheme_url(std::string_view url) {
    std::string s = to_lower_ascii(trim_ascii(url));
    return s.rfind("yt+http://", 0) == 0 || s.rfind("yt+https://", 0) == 0 ||
           s.rfind("fy+http://", 0) == 0 || s.rfind("fy+https://", 0) == 0;
}

std::string strip_yt_scheme(std::string_view url) {
    std::string trimmed = trim_ascii(url);
    if (is_yt_scheme_url(trimmed)) {
        return trimmed.substr(3);
    }
    return trimmed;
}

bool is_youtube_url(std::string_view url) {
    std::string s = to_lower_ascii(strip_yt_scheme(url));
    if (s.rfind("https://", 0) == 0) {
        s.erase(0, 8);
    } else if (s.rfind("http://", 0) == 0) {
        s.erase(0, 7);
    } else {
        return false;
    }

    size_t slash = s.find('/');
    std::string host = (slash == std::string::npos) ? s : s.substr(0, slash);
    size_t colon = host.find(':');
    if (colon != std::string::npos) host.resize(colon);

    const bool is_yt_host =
        (host == "youtube.com" ||
         host == "www.youtube.com" ||
         host == "m.youtube.com" ||
         host == "music.youtube.com" ||
         host == "youtu.be" ||
         host == "www.youtu.be");

    if (!is_yt_host) return false;
    if (slash == std::string::npos) return false;

    std::string path_query = s.substr(slash);
    if (host == "youtu.be" || host == "www.youtu.be") {
        return !extract_video_id(url).empty();
    }
    if (path_query.rfind("/playlist", 0) == 0 && path_query.find("list=") != std::string::npos) {
        return true;
    }
    return !extract_video_id(url).empty();
}

bool is_youtube_playlist_only_url(std::string_view url) {
    std::string s = to_lower_ascii(strip_yt_scheme(url));
    if (s.find("youtube.com/playlist") != std::string::npos &&
        s.find("list=") != std::string::npos &&
        extract_video_id(url).empty()) {
        return true;
    }
    return false;
}

std::string extract_video_id(std::string_view url_or_name) {
    if (is_yt_query_placeholder_url(url_or_name)) return {};
    std::string s = strip_yt_scheme(url_or_name);
    if (s.empty()) return {};

    if (is_valid_video_id(s)) {
        return s;
    }

    // Check query parameter ?v= or &v=
    auto check_marker = [&](std::string_view marker) -> std::string {
        size_t pos = 0;
        while ((pos = s.find(marker, pos)) != std::string::npos) {
            size_t id_start = pos + marker.size();
            if (id_start + 11 <= s.size()) {
                std::string_view cand(s.data() + id_start, 11);
                bool boundary_ok = (id_start + 11 == s.size()) || !is_valid_video_id_char(s[id_start + 11]);
                if (is_valid_video_id(cand) && boundary_ok) {
                    return std::string(cand);
                }
            }
            pos = id_start;
        }
        return {};
    };

    for (std::string_view m : { "?v=", "&v=", "youtu.be/", "/shorts/", "/embed/", "/live/" }) {
        std::string found = check_marker(m);
        if (!found.empty()) return found;
    }

    // Check filename patterns: "_[<11chars>][" or "^<11chars>["
    {
        size_t pos = s.find("_[");
        if (pos != std::string::npos && pos + 2 + 11 < s.size() && s[pos + 2 + 11] == ']') {
            std::string_view cand(s.data() + pos + 2, 11);
            if (is_valid_video_id(cand)) return std::string(cand);
        }
    }
    if (s.size() >= 12 && s[11] == '[') {
        std::string_view cand(s.data(), 11);
        if (is_valid_video_id(cand)) return std::string(cand);
    }

    return {};
}

std::string make_watch_url(std::string_view video_id) {
    return "https://www.youtube.com/watch?v=" + std::string(video_id);
}

std::string make_yt_scheme_watch_url(std::string_view video_id) {
    return "yt+https://www.youtube.com/watch?v=" + std::string(video_id);
}

bool is_yt_query_placeholder_url(std::string_view url) {
    if (!is_yt_scheme_url(url)) return false;
    return url.find("/yt_query?q=") != std::string_view::npos;
}

std::string extract_yt_query_token(std::string_view url) {
    if (!is_yt_query_placeholder_url(url)) return {};
    constexpr std::string_view kMarker = "/yt_query?q=";
    size_t pos = url.find(kMarker);
    if (pos == std::string_view::npos) return {};
    pos += kMarker.size();
    size_t end = url.find_first_of("&# \t\r\n", pos);
    if (end == std::string_view::npos) end = url.size();
    return std::string(url.substr(pos, end - pos));
}

std::string make_yt_query_placeholder_url(std::string_view token) {
    return "yt+https://www.youtube.com/yt_query?q=" + std::string(token);
}

std::vector<std::string> extract_youtube_urls_from_text(std::string_view text) {
    std::vector<std::string> results;
    size_t i = 0;
    while (i < text.size()) {
        while (i < text.size() && (std::isspace(static_cast<unsigned char>(text[i])) || text[i] == '"' || text[i] == '\'' || text[i] == '<')) {
            ++i;
        }
        size_t start = i;
        while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i])) && text[i] != '"' && text[i] != '\'' && text[i] != '>') {
            ++i;
        }
        if (i > start) {
            std::string token(text.substr(start, i - start));
            if (is_youtube_url(token)) {
                results.push_back(strip_yt_scheme(token));
            }
        }
    }
    return results;
}

// ============================================================================
// Filename & Metadata Formatting
// ============================================================================

std::wstring sanitize_filename_field(const std::wstring& raw, size_t max_len) {
    std::wstring out;
    out.reserve(raw.size());
    bool prev_underscore = false;
    for (wchar_t c : raw) {
        if (c == L'[') {
            c = L'(';
        } else if (c == L']') {
            c = L')';
        } else if (c < 0x20 || c == L'<' || c == L'>' || c == L':' || c == L'"' ||
                   c == L'/' || c == L'\\' || c == L'|' || c == L'?' || c == L'*') {
            c = L'_';
        }
        if (c == L'_') {
            if (prev_underscore) continue;
            prev_underscore = true;
        } else {
            prev_underscore = false;
        }
        out.push_back(c);
    }

    while (!out.empty() && (out.front() == L'_' || out.front() == L' ' || out.front() == L'.')) {
        out.erase(out.begin());
    }
    while (!out.empty() && (out.back() == L'_' || out.back() == L' ' || out.back() == L'.')) {
        out.pop_back();
    }
    if (max_len > 0 && out.size() > max_len) {
        out.resize(max_len);
        while (!out.empty() && (out.back() == L'_' || out.back() == L' ' || out.back() == L'.')) {
            out.pop_back();
        }
    }
    return out;
}

std::wstring format_duration_ms_style(int total_seconds) {
    if (total_seconds < 0) total_seconds = 0;
    const int mins = total_seconds / 60;
    const int secs = total_seconds % 60;
    wchar_t buf[32]{};
    swprintf_s(buf, L"%dm%02ds", mins, secs);
    return buf;
}

std::wstring format_asr_khz(int asr_hz) {
    if (asr_hz <= 0) return L"0";
    if (asr_hz >= 1000) {
        double khz = static_cast<double>(asr_hz) / 1000.0;
        wchar_t buf[32]{};
        swprintf_s(buf, L"%gk", khz);
        return buf;
    }
    return std::to_wstring(asr_hz);
}

std::wstring format_timestamp_yymmdd_hhmmss(const SYSTEMTIME& st) {
    wchar_t buf[32]{};
    swprintf_s(
        buf,
        L"%02u%02u%02u_%02u%02u%02u",
        static_cast<unsigned>(st.wYear % 100),
        static_cast<unsigned>(st.wMonth),
        static_cast<unsigned>(st.wDay),
        static_cast<unsigned>(st.wHour),
        static_cast<unsigned>(st.wMinute),
        static_cast<unsigned>(st.wSecond));
    return buf;
}

std::wstring format_local_timestamp_yymmdd_hhmmss() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    return format_timestamp_yymmdd_hhmmss(st);
}

std::wstring build_youtube_cache_filename(
    const std::wstring& timestamp_yymmdd_hhmmss,
    const std::string& video_id,
    const std::wstring& uploader,
    const std::wstring& title,
    int duration_seconds,
    const std::wstring& format_id,
    int asr_hz,
    int abr_kbps,
    const std::wstring& ext) {

    std::wstring clean_uploader = sanitize_filename_field(uploader, 48);
    std::wstring clean_title = sanitize_filename_field(title, 100);
    std::wstring clean_format_id = sanitize_filename_field(format_id, 16);
    std::wstring clean_ext = sanitize_filename_field(ext.empty() ? L"webm" : ext, 10);
    if (!clean_ext.empty() && clean_ext.front() == L'.') {
        clean_ext.erase(clean_ext.begin());
    }
    if (clean_ext.empty()) clean_ext = L"webm";
    if (abr_kbps < 0) abr_kbps = 0;

    std::wstring name = timestamp_yymmdd_hhmmss;
    name += L"_[";
    name += utf8_to_wide(video_id);
    name += L"][";
    name += clean_uploader;
    name += L"][";
    name += clean_title;
    name += L"][";
    name += format_duration_ms_style(duration_seconds);
    name += L"][";
    name += std::to_wstring(abr_kbps);
    name += L"kbps][";
    name += format_asr_khz(asr_hz);
    if (!clean_format_id.empty()) {
        name += L"(";
        name += clean_format_id;
        name += L")";
    }
    name += L"].";
    name += clean_ext;
    return name;
}

// ============================================================================
// Cache Lookup
// ============================================================================

std::wstring find_cached_youtube_audio(
    const std::wstring& cache_dir,
    const std::string& video_id) {

    if (cache_dir.empty() || !is_valid_video_id(video_id)) return {};

    std::wstring pattern = join_path_w(cache_dir, L"*");
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) return {};

    const std::wstring bracket_key = L"[" + utf8_to_wide(video_id) + L"]";
    const std::wstring legacy_prefix = utf8_to_wide(video_id) + L"[";
    std::wstring found_path;

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring fname = fd.cFileName;
        if (fname.empty() || fname.front() == L'.') continue;

        const bool matches_id =
            (fname.find(bracket_key) != std::wstring::npos) ||
            (fname.rfind(legacy_prefix, 0) == 0);
        if (!matches_id) continue;
        // Require finalized metadata brackets "][" so incomplete staging files like "YYMMDD_HHMMSS_[id].webm" are ignored
        if (fname.find(L"][") == std::wstring::npos) continue;

        std::wstring lower = to_lower_wide(fname);
        auto ends_with = [&](std::wstring_view suf) {
            return lower.size() >= suf.size() &&
                   lower.compare(lower.size() - suf.size(), suf.size(), suf) == 0;
        };
        if (ends_with(L".part") || ends_with(L".ytdl") || ends_with(L".tmp") ||
            ends_with(L".txt") || ends_with(L".json") || ends_with(L".jpg") ||
            ends_with(L".webp") || ends_with(L".png")) {
            continue;
        }

        found_path = join_path_w(cache_dir, fname);
        break;
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
    return found_path;
}

// ============================================================================
// yt-dlp Stdout Line Parsers
// ============================================================================

bool parse_ytdlp_sleep_line(std::string_view line, int& out_wait_seconds) {
    // Example: "[download] Sleeping 5.00 seconds as required by the site..."
    size_t pos = line.find("Sleeping ");
    if (pos == std::string_view::npos) return false;
    pos += 9;
    while (pos < line.size() && line[pos] == ' ') ++pos;
    if (pos >= line.size() || !std::isdigit(static_cast<unsigned char>(line[pos]))) return false;

    std::string num_str;
    while (pos < line.size() && (std::isdigit(static_cast<unsigned char>(line[pos])) || line[pos] == '.')) {
        num_str.push_back(line[pos++]);
    }
    if (num_str.empty()) return false;
    double sec = std::strtod(num_str.c_str(), nullptr);
    int rounded = static_cast<int>(std::ceil(sec));
    if (rounded < 1) rounded = 1;
    out_wait_seconds = rounded;
    return true;
}

bool parse_ytdlp_progress_line(std::string_view line, double& out_percent, std::string& out_eta) {
    // Example: "[download]  15.2% of    3.28MiB at   20.22MiB/s ETA 00:02"
    size_t dl_pos = line.find("[download]");
    if (dl_pos == std::string_view::npos) return false;
    size_t pct_pos = line.find('%', dl_pos);
    if (pct_pos == std::string_view::npos) return false;

    size_t num_start = pct_pos;
    while (num_start > dl_pos && (std::isdigit(static_cast<unsigned char>(line[num_start - 1])) || line[num_start - 1] == '.')) {
        --num_start;
    }
    if (num_start == pct_pos) return false;

    std::string pct_str(line.substr(num_start, pct_pos - num_start));
    out_percent = std::strtod(pct_str.c_str(), nullptr);

    size_t eta_pos = line.find("ETA ", pct_pos);
    if (eta_pos != std::string_view::npos) {
        eta_pos += 4;
        while (eta_pos < line.size() && line[eta_pos] == ' ') ++eta_pos;
        size_t eta_end = eta_pos;
        while (eta_end < line.size() && !std::isspace(static_cast<unsigned char>(line[eta_end]))) {
            ++eta_end;
        }
        std::string raw_eta(line.substr(eta_pos, eta_end - eta_pos));
        if (raw_eta.empty() || raw_eta == "Unknown" || raw_eta == "N/A") {
            out_eta = "--:--";
        } else {
            out_eta = raw_eta;
        }
    } else if (out_percent >= 99.9) {
        out_eta = "00:00";
    } else {
        out_eta = "--:--";
    }
    return true;
}

// ============================================================================
// yt-dlp -J --flat-playlist JSON Parser
// ============================================================================

bool parse_ytdlp_flat_json(
    std::string_view json_utf8,
    std::vector<YoutubeTrackMeta>& out_entries,
    std::string* out_playlist_title) {

    out_entries.clear();
    if (out_playlist_title) out_playlist_title->clear();

    size_t brace = json_utf8.find('{');
    if (brace == std::string_view::npos) return false;

    JsonParser parser(json_utf8.substr(brace));
    JsonValue root;
    if (!parser.parse(root) || root.type != JsonValue::Type::Object) {
        return false;
    }

    if (const JsonValue* entries = root.find("entries"); entries && entries->type == JsonValue::Type::Array) {
        if (out_playlist_title) {
            if (const JsonValue* t = root.find("title")) {
                *out_playlist_title = t->as_string();
            }
        }
        for (const JsonValue& item : entries->array_val) {
            if (item.type != JsonValue::Type::Object) continue;
            YoutubeTrackMeta m;
            extract_meta_from_json_object(item, m);
            if (!m.video_id.empty()) {
                out_entries.push_back(std::move(m));
            }
        }
        return !out_entries.empty();
    }

    YoutubeTrackMeta single;
    extract_meta_from_json_object(root, single);
    if (!single.video_id.empty()) {
        out_entries.push_back(std::move(single));
        return true;
    }
    return false;
}

} // namespace fb2k_playsound
