// EmuCoreV project
// Copyright (C) 2026 EmuCoreV team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#pragma once

// HTTP/1.x protocol pieces of the SceHttp implementation: URL parsing and reference resolution, request
// head serialisation, response head parsing, body framing (RFC 9112 section 6.3), the chunked transfer
// decoder, redirect rules and the hand-off policy for large downloads. Header-only and free of emulator
// state: the host tests (app/src/test/core-host) drive it directly.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ecv::http {

using HeaderList = std::vector<std::pair<std::string, std::string>>;

inline char ascii_lower(char c) {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

inline bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); i++) {
        if (ascii_lower(a[i]) != ascii_lower(b[i]))
            return false;
    }
    return true;
}

inline std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t'))
        s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r'))
        s.remove_suffix(1);
    return s;
}

inline const std::string *find_header(const HeaderList &headers, std::string_view name) {
    for (const auto &[key, value] : headers) {
        if (iequals(key, name))
            return &value;
    }
    return nullptr;
}

inline void remove_header(HeaderList &headers, std::string_view name) {
    headers.erase(std::remove_if(headers.begin(), headers.end(), [&](const auto &h) { return iequals(h.first, name); }), headers.end());
}

inline void set_header(HeaderList &headers, std::string_view name, std::string_view value) {
    for (auto &[key, current] : headers) {
        if (iequals(key, name)) {
            current = std::string(value);
            return;
        }
    }
    headers.emplace_back(std::string(name), std::string(value));
}

inline std::optional<uint64_t> parse_uint(std::string_view s) {
    s = trim(s);
    if (s.empty() || s.size() > 19)
        return std::nullopt;
    uint64_t value = 0;
    for (const char c : s) {
        if (c < '0' || c > '9')
            return std::nullopt;
        value = value * 10 + static_cast<uint64_t>(c - '0');
    }
    return value;
}

// ---------------------------------------------------------------------------------------------- URLs

struct Url {
    std::string scheme; // lower case, "http" or "https"
    std::string userinfo; // without the '@'
    std::string host; // without brackets for an IPv6 literal
    uint16_t port = 0; // explicit or the scheme default
    bool explicit_port = false;
    std::string target; // path + query, at least "/" (the fragment is never sent)
    bool secure() const { return scheme == "https"; }

    // Host header value: host plus the port when it is not the scheme default.
    std::string host_header() const {
        std::string out = host.find(':') != std::string::npos ? "[" + host + "]" : host;
        const uint16_t default_port = secure() ? 443 : 80;
        if (port != default_port)
            out += ":" + std::to_string(port);
        return out;
    }

    std::string origin() const { return scheme + "://" + host_header(); }
    std::string str() const { return origin() + target; }
};

// Parses an absolute http/https URL. Anything else (other schemes, missing host, bad port) is nullopt.
inline std::optional<Url> parse_url(std::string_view text) {
    text = trim(text);
    const size_t colon = text.find("://");
    if (colon == std::string_view::npos || colon == 0)
        return std::nullopt;
    Url url;
    for (const char c : text.substr(0, colon))
        url.scheme.push_back(ascii_lower(c));
    if (url.scheme != "http" && url.scheme != "https")
        return std::nullopt;
    std::string_view rest = text.substr(colon + 3);
    const size_t authority_end = rest.find_first_of("/?#");
    std::string_view authority = rest.substr(0, authority_end);
    std::string_view tail = authority_end == std::string_view::npos ? std::string_view{} : rest.substr(authority_end);

    if (const size_t at = authority.rfind('@'); at != std::string_view::npos) {
        url.userinfo = std::string(authority.substr(0, at));
        authority.remove_prefix(at + 1);
    }
    std::string_view port_text;
    if (!authority.empty() && authority.front() == '[') {
        const size_t close = authority.find(']');
        if (close == std::string_view::npos)
            return std::nullopt;
        url.host = std::string(authority.substr(1, close - 1));
        std::string_view after = authority.substr(close + 1);
        if (!after.empty()) {
            if (after.front() != ':')
                return std::nullopt;
            port_text = after.substr(1);
        }
    } else {
        const size_t port_colon = authority.rfind(':');
        if (port_colon != std::string_view::npos) {
            url.host = std::string(authority.substr(0, port_colon));
            port_text = authority.substr(port_colon + 1);
        } else {
            url.host = std::string(authority);
        }
    }
    if (url.host.empty())
        return std::nullopt;
    for (char &c : url.host)
        c = ascii_lower(c);
    if (!port_text.empty()) {
        const auto port = parse_uint(port_text);
        if (!port || *port == 0 || *port > 65535)
            return std::nullopt;
        url.port = static_cast<uint16_t>(*port);
        url.explicit_port = true;
    } else {
        url.port = url.secure() ? 443 : 80;
    }
    const size_t fragment = tail.find('#');
    if (fragment != std::string_view::npos)
        tail = tail.substr(0, fragment);
    url.target = std::string(tail);
    if (url.target.empty() || url.target.front() == '?')
        url.target.insert(url.target.begin(), '/');
    for (const char c : url.target) {
        if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F)
            return std::nullopt;
    }
    return url;
}

// RFC 3986 section 5.2.4 remove_dot_segments for a path (no query).
inline std::string remove_dot_segments(std::string_view path) {
    std::vector<std::string_view> out;
    const bool absolute = !path.empty() && path.front() == '/';
    size_t pos = absolute ? 1 : 0;
    bool trailing_slash = false;
    while (pos <= path.size()) {
        const size_t slash = path.find('/', pos);
        const std::string_view seg = path.substr(pos, slash == std::string_view::npos ? std::string_view::npos : slash - pos);
        trailing_slash = false;
        if (seg == "..") {
            if (!out.empty())
                out.pop_back();
            trailing_slash = true;
        } else if (seg == ".") {
            trailing_slash = true;
        } else {
            out.push_back(seg);
        }
        if (slash == std::string_view::npos)
            break;
        pos = slash + 1;
    }
    std::string result = absolute ? "/" : "";
    for (size_t i = 0; i < out.size(); i++) {
        result += out[i];
        if (i + 1 < out.size())
            result += '/';
    }
    if (trailing_slash && (result.empty() || result.back() != '/'))
        result += '/';
    return result;
}

// Resolves a Location header value against the URL it answered (RFC 3986 section 5.2).
inline std::optional<Url> resolve_reference(const Url &base, std::string_view reference) {
    reference = trim(reference);
    if (reference.empty())
        return std::nullopt;
    if (reference.find("://") != std::string_view::npos && reference.find("://") < reference.find_first_of("/?#"))
        return parse_url(reference);
    if (reference.size() >= 2 && reference[0] == '/' && reference[1] == '/')
        return parse_url(base.scheme + ":" + std::string(reference));
    std::string base_path = base.target.substr(0, base.target.find('?'));
    std::string target;
    if (reference.front() == '/') {
        target = std::string(reference);
    } else if (reference.front() == '?') {
        target = base_path + std::string(reference);
    } else {
        const size_t last = base_path.rfind('/');
        target = (last == std::string::npos ? std::string("/") : base_path.substr(0, last + 1)) + std::string(reference);
    }
    const size_t fragment = target.find('#');
    if (fragment != std::string::npos)
        target.resize(fragment);
    const size_t query = target.find('?');
    const std::string path = remove_dot_segments(target.substr(0, query));
    target = (path.empty() ? "/" : path) + (query == std::string::npos ? "" : target.substr(query));
    return parse_url(base.origin() + target);
}

// ------------------------------------------------------------------------------------------ messages

inline std::string build_request_head(std::string_view method, std::string_view target, bool http10, const HeaderList &headers) {
    std::string out;
    out.reserve(256);
    out.append(method).append(" ").append(target).append(http10 ? " HTTP/1.0\r\n" : " HTTP/1.1\r\n");
    for (const auto &[key, value] : headers)
        out.append(key).append(": ").append(value).append("\r\n");
    out.append("\r\n");
    return out;
}

// Length of the response head including its terminating empty line, or 0 while it is incomplete.
// Bare LF line ends are accepted (RFC 9112 section 2.2).
inline size_t head_length(std::string_view buffer) {
    for (size_t i = 0; i < buffer.size(); i++) {
        if (buffer[i] != '\n')
            continue;
        if (i + 1 < buffer.size() && buffer[i + 1] == '\n')
            return i + 2;
        if (i + 2 < buffer.size() && buffer[i + 1] == '\r' && buffer[i + 2] == '\n')
            return i + 3;
    }
    return 0;
}

struct ResponseHead {
    int major = 1;
    int minor = 1;
    int status = 0;
    std::string reason;
    std::string status_line;
    HeaderList headers;
};

// Parses a complete response head (status line + header fields, terminator optional). Obsolete line
// folding is joined into the previous value.
inline bool parse_response_head(std::string_view head, ResponseHead &out) {
    out = {};
    size_t pos = 0;
    bool first = true;
    while (pos < head.size()) {
        size_t eol = head.find('\n', pos);
        if (eol == std::string_view::npos)
            eol = head.size();
        std::string_view line = head.substr(pos, eol - pos);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        pos = eol + 1;
        if (first) {
            first = false;
            if (line.size() < 12 || line.substr(0, 5) != "HTTP/" || line[6] != '.' || line[8] != ' ')
                return false;
            if (line[5] < '0' || line[5] > '9' || line[7] < '0' || line[7] > '9')
                return false;
            out.major = line[5] - '0';
            out.minor = line[7] - '0';
            const auto status = parse_uint(line.substr(9, 3));
            if (!status || *status < 100 || *status > 999 || (line.size() > 12 && line[12] != ' '))
                return false;
            out.status = static_cast<int>(*status);
            out.reason = line.size() > 13 ? std::string(line.substr(13)) : std::string();
            out.status_line = std::string(line);
            continue;
        }
        if (line.empty())
            break;
        if ((line.front() == ' ' || line.front() == '\t') && !out.headers.empty()) {
            out.headers.back().second += " ";
            out.headers.back().second += std::string(trim(line));
            continue;
        }
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos || colon == 0)
            return false;
        out.headers.emplace_back(std::string(line.substr(0, colon)), std::string(trim(line.substr(colon + 1))));
    }
    return !first;
}

// "Name: value\r\n" for every field, the form sceHttpGetAllResponseHeaders returns (status line first).
inline std::string serialize_head(const ResponseHead &head) {
    std::string out = head.status_line + "\r\n";
    for (const auto &[key, value] : head.headers)
        out.append(key).append(": ").append(value).append("\r\n");
    return out;
}

enum class Framing {
    None, // no body (HEAD, 1xx, 204, 304)
    Length, // Content-Length bytes
    Chunked, // chunked transfer coding
    UntilClose, // body ends when the server closes the connection
};

struct BodyFraming {
    Framing kind = Framing::None;
    uint64_t length = 0;
    bool valid = true; // false: conflicting/invalid Content-Length
};

inline bool has_token(std::string_view list, std::string_view token) {
    size_t pos = 0;
    while (pos <= list.size()) {
        const size_t comma = list.find(',', pos);
        const std::string_view item = trim(list.substr(pos, comma == std::string_view::npos ? std::string_view::npos : comma - pos));
        if (iequals(item, token))
            return true;
        if (comma == std::string_view::npos)
            break;
        pos = comma + 1;
    }
    return false;
}

inline BodyFraming body_framing(bool head_request, const ResponseHead &head) {
    BodyFraming f;
    if (head_request || (head.status >= 100 && head.status < 200) || head.status == 204 || head.status == 304)
        return f;
    if (const auto *te = find_header(head.headers, "Transfer-Encoding")) {
        if (has_token(*te, "chunked")) {
            f.kind = Framing::Chunked;
            return f;
        }
        f.kind = Framing::UntilClose;
        return f;
    }
    std::optional<uint64_t> length;
    for (const auto &[key, value] : head.headers) {
        if (!iequals(key, "Content-Length"))
            continue;
        const auto parsed = parse_uint(value);
        if (!parsed || (length && *length != *parsed)) {
            f.valid = false;
            return f;
        }
        length = parsed;
    }
    if (length) {
        f.kind = Framing::Length;
        f.length = *length;
        return f;
    }
    f.kind = Framing::UntilClose;
    return f;
}

// Chunked transfer coding decoder (RFC 9112 section 7.1): chunk extensions and trailer fields are
// consumed and ignored.
class ChunkedDecoder {
public:
    enum class State { Size, SizeExt, SizeLf, Data, DataCr, DataLf, Trailer, TrailerLf, Done, Error };

    // Decodes from `in` into `out`. Returns the number of input bytes consumed; `produced` gets the
    // number of payload bytes written. Stops when `out` is full, the input is used up or the body ends.
    size_t feed(const uint8_t *in, size_t in_size, uint8_t *out, size_t out_size, size_t &produced) {
        produced = 0;
        size_t i = 0;
        while (i < in_size && state_ != State::Done && state_ != State::Error) {
            const uint8_t c = in[i];
            switch (state_) {
            case State::Size: {
                const int digit = hex_value(c);
                if (digit >= 0) {
                    if (size_digits_ >= 15) {
                        state_ = State::Error;
                        break;
                    }
                    remaining_ = remaining_ * 16 + static_cast<uint64_t>(digit);
                    size_digits_++;
                    i++;
                } else if (size_digits_ == 0) {
                    state_ = State::Error;
                } else if (c == ';' || c == ' ' || c == '\t') {
                    state_ = State::SizeExt;
                    i++;
                } else if (c == '\r') {
                    state_ = State::SizeLf;
                    i++;
                } else if (c == '\n') {
                    i++;
                    end_of_size_line();
                } else {
                    state_ = State::Error;
                }
                break;
            }
            case State::SizeExt:
                if (c == '\n')
                    end_of_size_line();
                else if (c == '\r')
                    state_ = State::SizeLf;
                i++;
                break;
            case State::SizeLf:
                if (c != '\n') {
                    state_ = State::Error;
                    break;
                }
                i++;
                end_of_size_line();
                break;
            case State::Data: {
                if (produced == out_size)
                    return i;
                const size_t n = static_cast<size_t>(std::min<uint64_t>({ remaining_, in_size - i, out_size - produced }));
                std::copy(in + i, in + i + n, out + produced);
                produced += n;
                i += n;
                remaining_ -= n;
                if (remaining_ == 0)
                    state_ = State::DataCr;
                break;
            }
            case State::DataCr:
                if (c == '\r') {
                    state_ = State::DataLf;
                    i++;
                } else if (c == '\n') {
                    state_ = State::Size;
                    i++;
                } else {
                    state_ = State::Error;
                }
                break;
            case State::DataLf:
                if (c != '\n') {
                    state_ = State::Error;
                    break;
                }
                state_ = State::Size;
                i++;
                break;
            case State::Trailer:
                // a trailer line: an empty line ends the message
                if (c == '\n') {
                    if (trailer_line_length_ == 0)
                        state_ = State::Done;
                    trailer_line_length_ = 0;
                } else if (c != '\r') {
                    trailer_line_length_++;
                }
                i++;
                break;
            default:
                break;
            }
        }
        return i;
    }

    bool done() const { return state_ == State::Done; }
    bool error() const { return state_ == State::Error; }

private:
    static int hex_value(uint8_t c) {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return c - 'a' + 10;
        if (c >= 'A' && c <= 'F')
            return c - 'A' + 10;
        return -1;
    }

    void end_of_size_line() {
        size_digits_ = 0;
        if (remaining_ == 0) {
            state_ = State::Trailer;
            trailer_line_length_ = 0;
        } else {
            state_ = State::Data;
        }
    }

    State state_ = State::Size;
    uint64_t remaining_ = 0;
    int size_digits_ = 0;
    size_t trailer_line_length_ = 0;
};

// ------------------------------------------------------------------------------------------ redirects

inline bool is_redirect(int status) {
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

// 303 turns any method but HEAD into GET; 301/302 turn POST into GET (what every user agent does,
// RFC 9110 section 15.4.2/15.4.3); 307/308 keep the method and body.
inline std::string redirect_method(int status, std::string_view method) {
    if (status == 303 && method != "HEAD")
        return "GET";
    if ((status == 301 || status == 302) && method == "POST")
        return "GET";
    return std::string(method);
}

// ------------------------------------------------------------------------------------ range answers

struct ContentRange {
    uint64_t first = 0;
    uint64_t last = 0;
    std::optional<uint64_t> total;
};

// "bytes first-last/total" (total may be "*").
inline std::optional<ContentRange> parse_content_range(std::string_view value) {
    value = trim(value);
    if (value.size() < 6 || !iequals(value.substr(0, 6), "bytes "))
        return std::nullopt;
    value.remove_prefix(6);
    const size_t dash = value.find('-');
    const size_t slash = value.find('/');
    if (dash == std::string_view::npos || slash == std::string_view::npos || dash > slash)
        return std::nullopt;
    const auto first = parse_uint(value.substr(0, dash));
    const auto last = parse_uint(value.substr(dash + 1, slash - dash - 1));
    if (!first || !last || *last < *first)
        return std::nullopt;
    ContentRange range{ *first, *last, std::nullopt };
    const std::string_view total = trim(value.substr(slash + 1));
    if (total != "*") {
        const auto t = parse_uint(total);
        if (!t || *t <= *last)
            return std::nullopt;
        range.total = *t;
    }
    return range;
}

// "bytes=N-" request ranges (the only form a resuming downloader sends); nullopt for anything else.
inline std::optional<uint64_t> parse_open_range_start(std::string_view value) {
    value = trim(value);
    if (value.size() < 7 || !iequals(value.substr(0, 6), "bytes="))
        return std::nullopt;
    value.remove_prefix(6);
    if (value.empty() || value.back() != '-')
        return std::nullopt;
    return parse_uint(value.substr(0, value.size() - 1));
}

// ------------------------------------------------------------------------- download hand-off policy

// A body is handed to the system downloader (instead of streaming it over the guest's own socket) when it
// is a file download the way a browser sees one: a successful GET answer that is not a page/text document
// and has a known size of at least kHandOffMinBytes (the full resource size, also for a 206 answer).
// EmuCoreV policy, not a firmware value.
constexpr uint64_t kHandOffMinBytes = 1ull << 20;

inline bool is_document_type(std::string_view content_type) {
    content_type = trim(content_type.substr(0, content_type.find(';')));
    if (content_type.size() >= 5 && iequals(content_type.substr(0, 5), "text/"))
        return true;
    static constexpr std::string_view documents[] = {
        "application/json", "application/xml", "application/xhtml+xml", "application/javascript",
        "application/x-www-form-urlencoded", "application/rss+xml", "application/atom+xml"
    };
    for (const auto doc : documents) {
        if (iequals(content_type, doc))
            return true;
    }
    return content_type.size() > 5 && (iequals(content_type.substr(content_type.size() - 5), "+json") || iequals(content_type.substr(content_type.size() - 4), "+xml"));
}

// Full size of the resource the answer belongs to (Content-Length for 200, the Content-Range total for 206).
inline std::optional<uint64_t> resource_size(const ResponseHead &head, const BodyFraming &framing) {
    if (head.status == 200 && framing.kind == Framing::Length)
        return framing.length;
    if (head.status == 206) {
        if (const auto *cr = find_header(head.headers, "Content-Range")) {
            if (const auto range = parse_content_range(*cr))
                return range->total;
        }
    }
    return std::nullopt;
}

inline bool should_hand_off(std::string_view method, const ResponseHead &head, const BodyFraming &framing) {
    if (method != "GET" || (head.status != 200 && head.status != 206) || framing.kind != Framing::Length || !framing.valid)
        return false;
    if (const auto *ce = find_header(head.headers, "Content-Encoding")) {
        if (!iequals(trim(*ce), "identity"))
            return false; // a downloader would store the encoded bytes
    }
    if (const auto *ct = find_header(head.headers, "Content-Type")) {
        if (is_document_type(*ct))
            return false;
    }
    const auto size = resource_size(head, framing);
    return size && *size >= kHandOffMinBytes;
}

// ---------------------------------------------------------------------------- download labelling

struct PackageLabel {
    std::string content_id;
    std::string title_id;
    std::string title;
};

inline uint32_t read_be32(const uint8_t *p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

inline uint32_t read_le32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

inline uint16_t read_le16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

// Reads the UTF-8 string `key` of a param.sfo image; empty when absent.
inline std::string sfo_string(const uint8_t *sfo, size_t size, std::string_view key) {
    if (size < 20 || read_le32(sfo) != 0x46535000u) // "\0PSF"
        return {};
    const uint32_t key_table = read_le32(sfo + 8);
    const uint32_t data_table = read_le32(sfo + 12);
    const uint32_t count = read_le32(sfo + 16);
    if (count > 1024 || 20ull + count * 16ull > size || key_table > size || data_table > size)
        return {};
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *entry = sfo + 20 + i * 16;
        const size_t key_pos = size_t(key_table) + read_le16(entry);
        const uint16_t fmt = read_le16(entry + 2);
        const uint32_t len = read_le32(entry + 4);
        const size_t data_pos = size_t(data_table) + read_le32(entry + 12);
        if (key_pos >= size)
            continue;
        const auto *k = reinterpret_cast<const char *>(sfo + key_pos);
        const size_t key_len = std::find(k, reinterpret_cast<const char *>(sfo + size), '\0') - k;
        if (std::string_view(k, key_len) != key || fmt != 0x0204 || data_pos > size || len > size - data_pos)
            continue;
        std::string value(reinterpret_cast<const char *>(sfo + data_pos), len);
        value.resize(std::find(value.begin(), value.end(), '\0') - value.begin());
        return value;
    }
    return {};
}

// Names a PS Vita package download from its first bytes (the unencrypted header and, when it lies inside
// `size`, the param.sfo copy the header points at). nullopt when the bytes are not a PKG.
inline std::optional<PackageLabel> describe_package(const uint8_t *data, size_t size) {
    if (size < 0x60 || read_be32(data) != 0x7F504B47u)
        return std::nullopt;
    PackageLabel label;
    const auto *cid = reinterpret_cast<const char *>(data + 0x30);
    label.content_id.assign(cid, std::find(cid, cid + 0x24, '\0'));
    if (label.content_id.size() >= 16)
        label.title_id = label.content_id.substr(7, 9);
    const uint32_t info_offset = read_be32(data + 8);
    const uint32_t info_count = read_be32(data + 12);
    uint64_t cursor = info_offset;
    for (uint32_t i = 0; i < info_count && i < 64 && cursor + 8 <= size; i++) {
        const uint32_t type = read_be32(data + cursor);
        const uint32_t record_size = read_be32(data + cursor + 4);
        if (type == 14 && record_size >= 8 && cursor + 16 <= size) {
            const uint32_t sfo_offset = read_be32(data + cursor + 8);
            const uint32_t sfo_size = read_be32(data + cursor + 12);
            if (sfo_size != 0 && uint64_t(sfo_offset) + sfo_size <= size) {
                label.title = sfo_string(data + sfo_offset, sfo_size, "TITLE");
                const std::string title_id = sfo_string(data + sfo_offset, sfo_size, "TITLE_ID");
                if (!title_id.empty())
                    label.title_id = title_id;
            }
        }
        cursor += 8ull + record_size;
    }
    return label;
}

} // namespace ecv::http
