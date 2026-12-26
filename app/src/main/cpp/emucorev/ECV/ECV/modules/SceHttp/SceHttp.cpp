// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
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

#include <module/module.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <http/client.h>
#include <http/state.h>
#include <http/uri.h>

#include <kernel/state.h>
#include <net/host_network.h>
#include <util/host_pieces.h>
#include <util/log.h>
#include <util/net_utils.h>
#include <util/string_utils.h>
#include <util/tracy.h>

#include <string>

TRACY_MODULE_NAME(SceHttp);

template <>
std::string to_debug_str<SceHttpAddHeaderMode>(const MemState &mem, SceHttpAddHeaderMode type) {
    switch (type) {
    case SCE_HTTP_HEADER_OVERWRITE:
        return "SCE_HTTP_HEADER_OVERWRITE";
    case SCE_HTTP_HEADER_ADD:
        return "SCE_HTTP_HEADER_ADD";
    }
    return std::to_string(type);
}

template <>
std::string to_debug_str<SceHttpVersion>(const MemState &mem, SceHttpVersion type) {
    switch (type) {
    case SCE_HTTP_VERSION_1_0:
        return "SCE_HTTP_VERSION_1_0";
    case SCE_HTTP_VERSION_1_1:
        return "SCE_HTTP_VERSION_1_1";
    }
    return std::to_string(type);
}

template <>
std::string to_debug_str<SceHttpMethods>(const MemState &mem, SceHttpMethods type) {
    switch (type) {
    case SCE_HTTP_METHOD_GET:
        return "SCE_HTTP_METHOD_GET";
    case SCE_HTTP_METHOD_POST:
        return "SCE_HTTP_METHOD_POST";
    case SCE_HTTP_METHOD_HEAD:
        return "SCE_HTTP_METHOD_HEAD";
    case SCE_HTTP_METHOD_OPTIONS:
        return "SCE_HTTP_METHOD_OPTIONS";
    case SCE_HTTP_METHOD_PUT:
        return "SCE_HTTP_METHOD_PUT";
    case SCE_HTTP_METHOD_DELETE:
        return "SCE_HTTP_METHOD_DELETE";
    case SCE_HTTP_METHOD_TRACE:
        return "SCE_HTTP_METHOD_TRACE";
    case SCE_HTTP_METHOD_CONNECT:
        return "SCE_HTTP_METHOD_CONNECT";
    case SCE_HTTP_METHOD_INVALID:
        break; // Invalid should fallback to raw decimal value
    }
    return std::to_string(type);
}

template <>
std::string to_debug_str<SceHttpsFlags>(const MemState &mem, SceHttpsFlags type) {
    std::string out;

    if (type & SCE_HTTPS_FLAG_SERVER_VERIFY)
        out += "SCE_HTTPS_FLAG_SERVER_VERIFY ";
    if (type & SCE_HTTPS_FLAG_CLIENT_VERIFY)
        out += "SCE_HTTPS_FLAG_CLIENT_VERIFY ";
    if (type & SCE_HTTPS_FLAG_CN_CHECK)
        out += "SCE_HTTPS_FLAG_CN_CHECK ";
    if (type & SCE_HTTPS_FLAG_NOT_AFTER_CHECK)
        out += "SCE_HTTPS_FLAG_NOT_AFTER_CHECK ";
    if (type & SCE_HTTPS_FLAG_NOT_BEFORE_CHECK)
        out += "SCE_HTTPS_FLAG_NOT_BEFORE_CHECK ";
    if (type & SCE_HTTPS_FLAG_KNOWN_CA_CHECK)
        out += "SCE_HTTPS_FLAG_KNOWN_CA_CHECK";

    if (out.empty())
        return std::to_string(type);

    return out;
}

namespace {

using ecv::http::Timeouts;

int32_t method_from_enum(SceHttpMethods method, std::string &out) {
    switch (method) {
    case SCE_HTTP_METHOD_GET: out = "GET"; return 0;
    case SCE_HTTP_METHOD_POST: out = "POST"; return 0;
    case SCE_HTTP_METHOD_HEAD: out = "HEAD"; return 0;
    case SCE_HTTP_METHOD_OPTIONS: out = "OPTIONS"; return 0;
    case SCE_HTTP_METHOD_PUT: out = "PUT"; return 0;
    case SCE_HTTP_METHOD_DELETE: out = "DELETE"; return 0;
    case SCE_HTTP_METHOD_TRACE: out = "TRACE"; return 0;
    case SCE_HTTP_METHOD_CONNECT: out = "CONNECT"; return 0;
    default: return SCE_HTTP_ERROR_UNKNOWN_METHOD;
    }
}

// RFC 9110 token
bool is_method_token(std::string_view method) {
    if (method.empty())
        return false;
    for (const char c : method) {
        if (!(std::isalnum(static_cast<unsigned char>(c)) || std::string_view("!#$%&'*+-.^_`|~").find(c) != std::string_view::npos))
            return false;
    }
    return true;
}

std::shared_ptr<SceRequest> find_request(HTTPState &http, SceInt reqId) {
    const std::lock_guard<std::mutex> lock(http.mutex);
    const auto it = http.requests.find(reqId);
    return it == http.requests.end() ? nullptr : it->second;
}

// sceHttpSet*TimeOut / SetResolveRetry / SetAutoRedirect address a template, a connection or a request; a
// value set on a template or connection is inherited by the objects created from it afterwards.
template <typename Fn>
bool apply_to_object(HTTPState &http, SceInt id, Fn &&fn) {
    const std::lock_guard<std::mutex> lock(http.mutex);
    if (const auto it = http.templates.find(id); it != http.templates.end()) {
        fn(it->second.timeouts, it->second.autoRedirect);
        return true;
    }
    if (const auto it = http.connections.find(id); it != http.connections.end()) {
        fn(it->second.timeouts, it->second.autoRedirect);
        return true;
    }
    if (const auto it = http.requests.find(id); it != http.requests.end()) {
        auto &config = it->second->request->config();
        fn(config.timeouts, config.auto_redirect);
        return true;
    }
    return false;
}

SceInt create_request(EmuEnvState &emuenv, SceInt connId, const std::string &method, const char *url_or_path, bool is_path, SceULong64 contentLength) {
    HTTPState &http = emuenv.http;
    const std::lock_guard<std::mutex> lock(http.mutex);
    const auto conn_it = http.connections.find(connId);
    if (conn_it == http.connections.end())
        return SCE_HTTP_ERROR_INVALID_ID;
    const SceConnection &conn = conn_it->second;
    const auto tmpl_it = http.templates.find(conn.tmplId);
    if (tmpl_it == http.templates.end())
        return SCE_HTTP_ERROR_INVALID_ID;

    std::string url_text = url_or_path;
    if (is_path) {
        if (url_text.empty() || url_text.front() != '/')
            url_text.insert(url_text.begin(), '/');
        url_text = conn.conn->origin().origin() + url_text;
    }
    const auto url = ecv::http::parse_url(url_text);
    if (!url)
        return url_text.find("://") == std::string::npos || url_text.starts_with("http") ? SCE_HTTP_ERROR_INVALID_URL : SCE_HTTP_ERROR_UNKNOWN_SCHEME;

    ecv::http::RequestConfig config;
    config.method = method;
    config.url = *url;
    config.http10 = tmpl_it->second.httpVersion == SCE_HTTP_VERSION_1_0;
    config.user_agent = tmpl_it->second.userAgent;
    config.declared_length = contentLength;
    config.timeouts = conn.timeouts;
    config.auto_redirect = conn.autoRedirect;
    config.ssl_flags = tmpl_it->second.sslFlags;
    config.header_max = static_cast<size_t>(http.defaultResponseHeaderSize);

    auto req = std::make_shared<SceRequest>();
    req->connId = connId;
    req->tmplId = conn.tmplId;
    req->method = 0;
    req->url = url->str();
    req->contentLength = contentLength;
    req->conn = conn.conn;
    req->request = std::make_shared<ecv::http::Request>(std::move(config));

    const SceInt reqId = http.next_id++;
    http.requests.emplace(reqId, std::move(req));
    return reqId;
}

Ptr<char> copy_to_guest(EmuEnvState &emuenv, const std::string &text, const char *name) {
    auto h = Ptr<char>(alloc(emuenv.mem, static_cast<uint32_t>(text.length() + 1), name));
    memcpy(h.get(emuenv.mem), text.c_str(), text.length() + 1);
    return h;
}

} // namespace

EXPORT(int, sceHttpAbortRequest, SceInt reqId) {
    TRACY_FUNC(sceHttpAbortRequest, reqId);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);
    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    req->request->abort();
    return 0;
}

EXPORT(int, sceHttpAbortRequestForce, SceInt reqId) {
    TRACY_FUNC(sceHttpAbortRequestForce, reqId);
    return CALL_EXPORT(sceHttpAbortRequest, reqId);
}

EXPORT(int, sceHttpAbortWaitRequest) {
    TRACY_FUNC(sceHttpAbortWaitRequest);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpAddCookie) {
    TRACY_FUNC(sceHttpAddCookie);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpAddRequestHeader, SceInt reqId, const char *name, const char *value, SceHttpAddHeaderMode mode) {
    TRACY_FUNC(sceHttpAddRequestHeader, reqId, name, value, mode);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (mode != SCE_HTTP_HEADER_OVERWRITE && mode != SCE_HTTP_HEADER_ADD)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    if (!name || !value)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const std::lock_guard<std::mutex> lock(req->io);
    auto &headers = req->request->config().headers;
    if (mode == SCE_HTTP_HEADER_OVERWRITE)
        ecv::http::set_header(headers, name, value);
    else
        headers.emplace_back(name, value);
    return 0;
}

EXPORT(int, sceHttpAddRequestHeaderRaw) {
    TRACY_FUNC(sceHttpAddRequestHeaderRaw);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpAuthCacheFlush) {
    TRACY_FUNC(sceHttpAuthCacheFlush);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpCookieExport) {
    TRACY_FUNC(sceHttpCookieExport);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpCookieFlush) {
    TRACY_FUNC(sceHttpCookieFlush);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpCookieImport) {
    TRACY_FUNC(sceHttpCookieImport);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpCreateConnectionWithURL, SceInt tmplId, const char *url, SceBool enableKeepalive) {
    TRACY_FUNC(sceHttpCreateConnectionWithURL, tmplId, url, enableKeepalive);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (!url)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_URL);

    const std::string url_text(url);
    const auto parsed = ecv::http::parse_url(url_text);
    if (!parsed) {
        const bool known_scheme = url_text.starts_with("http://") || url_text.starts_with("https://");
        return RET_ERROR(known_scheme || url_text.find("://") == std::string::npos ? SCE_HTTP_ERROR_INVALID_URL : SCE_HTTP_ERROR_UNKNOWN_SCHEME);
    }

    // The socket is opened by the first sceHttpSendRequest (the firmware connects lazily as well): creating
    // a connection object never touches the network.
    const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
    const auto tmpl = emuenv.http.templates.find(tmplId);
    if (tmpl == emuenv.http.templates.end())
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    SceConnection conn;
    conn.tmplId = tmplId;
    conn.url = parsed->str();
    conn.conn = std::make_shared<ecv::http::Connection>(*parsed, enableKeepalive != SCE_FALSE);
    conn.timeouts = tmpl->second.timeouts;
    conn.autoRedirect = tmpl->second.autoRedirect;
    const SceInt connId = emuenv.http.next_id++;
    emuenv.http.connections.emplace(connId, std::move(conn));
    return connId;
}

EXPORT(SceInt, sceHttpCreateConnection, SceInt tmplId, const char *hostname, const char *scheme, SceUShort16 port, SceBool enableKeepalive) {
    TRACY_FUNC(sceHttpCreateConnection, tmplId, hostname, scheme, port, enableKeepalive);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (!scheme)
        return RET_ERROR(SCE_HTTP_ERROR_UNKNOWN_SCHEME);

    const auto schemeStr = std::string_view(scheme);
    if (schemeStr != "http" && schemeStr != "https") {
        LOG_WARN("SCHEME IS: {}", scheme);
        return RET_ERROR(SCE_HTTP_ERROR_UNKNOWN_SCHEME);
    }

    if (!hostname)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_URL);

    if (port == 0)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const std::string host(hostname);
    const std::string authority = host.find(':') != std::string::npos && host.front() != '[' ? "[" + host + "]" : host;
    const std::string url = std::string(scheme) + "://" + authority + ":" + std::to_string(port) + "/";

    return CALL_EXPORT(sceHttpCreateConnectionWithURL, tmplId, url.c_str(), enableKeepalive);
}

EXPORT(int, sceHttpCreateEpoll) {
    TRACY_FUNC(sceHttpCreateEpoll);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpCreateRequestWithURL, SceInt connId, SceHttpMethods method, const char *url, SceULong64 contentLength) {
    TRACY_FUNC(sceHttpCreateRequestWithURL, connId, method, url, contentLength);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    std::string methodStr;
    if (method_from_enum(method, methodStr) != 0)
        return RET_ERROR(SCE_HTTP_ERROR_UNKNOWN_METHOD);

    if (!url)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_URL);

    const SceInt res = create_request(emuenv, connId, methodStr, url, false, contentLength);
    return res < 0 ? RET_ERROR(static_cast<uint32_t>(res)) : res;
}

EXPORT(SceInt, sceHttpCreateRequest, SceInt connId, SceHttpMethods method, const char *path, SceULong64 contentLength) {
    TRACY_FUNC(sceHttpCreateRequest, connId, method, path, contentLength);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    std::string methodStr;
    if (method_from_enum(method, methodStr) != 0)
        return RET_ERROR(SCE_HTTP_ERROR_UNKNOWN_METHOD);

    if (!path)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const SceInt res = create_request(emuenv, connId, methodStr, path, true, contentLength);
    return res < 0 ? RET_ERROR(static_cast<uint32_t>(res)) : res;
}

EXPORT(SceInt, sceHttpCreateRequest2, SceInt connId, const char *method, const char *path, SceULong64 contentLength) {
    TRACY_FUNC(sceHttpCreateRequest2, connId, method, path, contentLength);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (!method || !is_method_token(method))
        return RET_ERROR(SCE_HTTP_ERROR_UNKNOWN_METHOD);

    if (!path)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const SceInt res = create_request(emuenv, connId, method, path, true, contentLength);
    return res < 0 ? RET_ERROR(static_cast<uint32_t>(res)) : res;
}

EXPORT(SceInt, sceHttpCreateRequestWithURL2, SceInt connId, const char *method, const char *url, SceULong64 contentLength) {
    TRACY_FUNC(sceHttpCreateRequestWithURL2, connId, method, url, contentLength);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (!method || !is_method_token(method))
        return RET_ERROR(SCE_HTTP_ERROR_UNKNOWN_METHOD);

    if (!url)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_URL);

    const SceInt res = create_request(emuenv, connId, method, url, false, contentLength);
    return res < 0 ? RET_ERROR(static_cast<uint32_t>(res)) : res;
}

EXPORT(SceInt, sceHttpCreateTemplate, const char *userAgent, SceHttpVersion httpVer, SceBool autoProxyConf) {
    TRACY_FUNC(sceHttpCreateTemplate, userAgent, httpVer, autoProxyConf);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (!userAgent)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    if (httpVer != SceHttpVersion::SCE_HTTP_VERSION_1_0 && httpVer != SceHttpVersion::SCE_HTTP_VERSION_1_1)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VERSION);

    const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
    SceTemplate tmpl;
    tmpl.userAgent = userAgent;
    tmpl.httpVersion = httpVer;
    tmpl.autoProxyConf = autoProxyConf;
    tmpl.sslFlags = emuenv.http.defaultSslFlags;
    const SceInt tmplId = emuenv.http.next_id++;
    emuenv.http.templates.emplace(tmplId, std::move(tmpl));
    return tmplId;
}

EXPORT(SceInt, sceHttpDeleteConnection, SceInt connId) {
    TRACY_FUNC(sceHttpDeleteConnection, connId);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
    const auto it = emuenv.http.connections.find(connId);
    if (it == emuenv.http.connections.end())
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    it->second.conn->close_idle();
    emuenv.http.connections.erase(it);
    return 0;
}

EXPORT(SceInt, sceHttpDeleteRequest, SceInt reqId) {
    TRACY_FUNC(sceHttpDeleteRequest, reqId);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    std::shared_ptr<SceRequest> req;
    {
        const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
        const auto it = emuenv.http.requests.find(reqId);
        if (it == emuenv.http.requests.end())
            return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
        req = it->second;
        emuenv.http.requests.erase(it);
    }
    // a thread still blocked in this request returns ABORTED; the objects go with the last reference
    req->request->abort();
    for (auto pointer : req->guestPointers)
        free(emuenv.mem, pointer.address());
    req->guestPointers.clear();
    return 0;
}

EXPORT(SceInt, sceHttpDeleteTemplate, SceInt tmplId) {
    TRACY_FUNC(sceHttpDeleteTemplate, tmplId);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
    if (emuenv.http.templates.erase(tmplId) == 0)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    return 0;
}

EXPORT(int, sceHttpDestroyEpoll) {
    TRACY_FUNC(sceHttpDestroyEpoll);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpGetAcceptEncodingGZIPEnabled) {
    TRACY_FUNC(sceHttpGetAcceptEncodingGZIPEnabled);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpGetAllResponseHeaders, SceInt reqId, Ptr<char> *header, SceSize *headerSize) {
    TRACY_FUNC(sceHttpGetAllResponseHeaders, reqId, header, headerSize);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    if (!header || !headerSize)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const std::lock_guard<std::mutex> lock(req->io);
    if (!req->request->sent())
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_SEND);

    // the raw head as received: status line and header fields, terminated by the empty line
    const std::string &raw = req->request->raw_head();
    const auto h = copy_to_guest(emuenv, raw, "header");
    req->guestPointers.emplace_back(h);
    *header = h;
    *headerSize = static_cast<SceSize>(raw.length());
    return 0;
}

EXPORT(int, sceHttpGetAuthEnabled) {
    TRACY_FUNC(sceHttpGetAuthEnabled);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpGetAutoRedirect, SceInt id, SceBool *isEnable) {
    TRACY_FUNC(sceHttpGetAutoRedirect, id, isEnable);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);
    if (!isEnable)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);
    bool enabled = true;
    if (!apply_to_object(emuenv.http, id, [&](Timeouts &, bool &redirect) { enabled = redirect; }))
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    *isEnable = enabled ? SCE_TRUE : SCE_FALSE;
    return 0;
}

EXPORT(int, sceHttpGetCookie) {
    TRACY_FUNC(sceHttpGetCookie);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpGetCookieEnabled) {
    TRACY_FUNC(sceHttpGetCookieEnabled);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpGetCookieStats) {
    TRACY_FUNC(sceHttpGetCookieStats);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpGetEpoll) {
    TRACY_FUNC(sceHttpGetEpoll);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpGetEpollId) {
    TRACY_FUNC(sceHttpGetEpollId);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpGetIcmOption) {
    TRACY_FUNC(sceHttpGetIcmOption);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpGetLastErrno, SceInt reqId, SceInt *errNum) {
    TRACY_FUNC(sceHttpGetLastErrno, reqId, errNum);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    if (!errNum)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    *errNum = req->request->last_errno();
    return 0;
}

EXPORT(SceInt, sceHttpGetMemoryPoolStats, SceHttpMemoryPoolStats *currentStat) {
    TRACY_FUNC(sceHttpGetMemoryPoolStats, currentStat);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (!currentStat)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpGetNonblock) {
    TRACY_FUNC(sceHttpGetNonblock);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpGetResponseContentLength, SceInt reqId, SceULong64 *contentLength) {
    TRACY_FUNC(sceHttpGetResponseContentLength, reqId, contentLength);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    if (!contentLength)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const std::lock_guard<std::mutex> lock(req->io);
    if (!req->request->sent())
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_SEND);

    // the length of this answer's body (a 206 answer: the length of the range)
    const auto &framing = req->request->framing();
    if (framing.kind == ecv::http::Framing::Chunked)
        return RET_ERROR(SCE_HTTP_ERROR_CHUNK_ENC);
    const std::string *length = ecv::http::find_header(req->request->head().headers, "Content-Length");
    if (!length || framing.kind == ecv::http::Framing::UntilClose)
        return RET_ERROR(SCE_HTTP_ERROR_NO_CONTENT_LENGTH);
    *contentLength = ecv::http::parse_uint(*length).value_or(0);
    return 0;
}

EXPORT(SceInt, sceHttpGetStatusCode, SceInt reqId, SceInt *statusCode) {
    TRACY_FUNC(sceHttpGetStatusCode, reqId, statusCode);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    if (!statusCode)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const std::lock_guard<std::mutex> lock(req->io);
    if (!req->request->sent())
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_SEND);

    *statusCode = req->request->head().status;
    return 0;
}

EXPORT(SceInt, sceHttpInit, SceSize poolSize) {
    TRACY_FUNC(sceHttpInit, poolSize);
    if (emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_ALREADY_INITED);

    if (poolSize == 0)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    // the pool backs libhttp's own allocations; the host client allocates on the host heap
    emuenv.http.inited = true;
    return 0;
}

EXPORT(SceInt, sceHttpParseResponseHeader, Ptr<const char> headers, SceSize headersLen, const char *fieldStr, Ptr<char> *fieldValue, SceSize *valueLen) {
    TRACY_FUNC(sceHttpParseResponseHeader, headers, headersLen, fieldStr, fieldValue, valueLen);
    if (!headers)
        return RET_ERROR(SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE);

    if (!fieldStr || !fieldValue || valueLen == 0)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    if (headersLen == 0)
        return RET_ERROR(SCE_HTTP_ERROR_PARSE_HTTP_NOT_FOUND);

    *valueLen = 0; // reset to 0 to check after

    std::string headerStr = std::string(headers.get(emuenv.mem));
    HeadersMapType parsedHeaders;
    if (!net_utils::parseHeaders(headerStr, parsedHeaders))
        return RET_ERROR(SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE);

    auto foundIt = parsedHeaders.find(fieldStr);

    if (foundIt == parsedHeaders.end())
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    // is alloc name ok?
    auto h = Ptr<char>(alloc(emuenv.mem, foundIt->second.length() + 1, "fieldValue")); // Allocate on guest mem
    memcpy(h.get(emuenv.mem), foundIt->second.data(), foundIt->second.length() + 1); // Put header data on guest mem
    emuenv.http.guestPointers.emplace_back(h); // Save the pointer to free it later
    *fieldValue = h; // make header point to the guest address where headers are located

    *valueLen = foundIt->second.length() + 1;

    return 0;
}

EXPORT(SceInt, sceHttpParseStatusLine, const char *statusLine, SceSize lineLen, SceInt *httpMajorVer, SceInt *httpMinorVer, SceInt *responseCode, Ptr<char> *reasonPhrase, SceSize *phraseLen) {
    TRACY_FUNC(sceHttpParseStatusLine, statusLine, lineLen, httpMajorVer, httpMinorVer, responseCode, reasonPhrase, phraseLen);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (!statusLine)
        return RET_ERROR(SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE);

    if (httpMajorVer == 0 || httpMinorVer == 0 || responseCode == 0 || reasonPhrase == 0 || phraseLen == 0)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    *httpMajorVer = 0;
    *httpMinorVer = 0;

    if (lineLen < 8)
        return RET_ERROR(SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE);

    STUBBED("Ignore lineLen");

    // TODO: test
    auto line = std::string(statusLine);
    auto cleanLine = line.substr(0, line.find("\r\n"));
    // even if there is no \r\n, the result will still be the whole string

    std::string version;
    int code;
    std::string reason;
    if (!net_utils::parseStatusLine(cleanLine, version, code, reason))
        return RET_ERROR(SCE_HTTP_ERROR_PARSE_HTTP_INVALID_RESPONSE);

    *httpMajorVer = string_utils::stoi_def(version.substr(0, version.find('.'))); // we know this wont fail because parseStatusLine returned true :)
    if (version.contains('.')) {
        auto minorVer = version.substr(version.find('.') + 1);
        *httpMinorVer = string_utils::stoi_def(minorVer);
    } else {
        *httpMinorVer = 0;
    }

    auto statusCodeLine = cleanLine.substr(cleanLine.find(' ') + 1, 3);
    *responseCode = code;

    auto h = Ptr<char>(alloc(emuenv.mem, reason.length() + 1, "reasonPhrase"));
    memcpy(h.get(emuenv.mem), reason.data(), reason.length() + 1);
    emuenv.http.guestPointers.emplace_back(h);
    *reasonPhrase = h;

    *phraseLen = reason.length() + 1;

    return 0;
}

EXPORT(SceInt, sceHttpReadData, SceInt reqId, void *data, SceSize size) {
    TRACY_FUNC(sceHttpReadData, reqId, data, size);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    if (!data && size != 0)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    guest_sched_release_for_block(); // the server can take its time: the other threads of the game go on
    const std::lock_guard<std::mutex> lock(req->io);
    // the answer comes by system calls, which cannot write into closed guest pages; the game asks again for what is left
    const uint32_t wanted = static_cast<uint32_t>(std::min<size_t>(size, host_pieces::piece_size));
    const int32_t res = req->request->read(*req->conn, host_pieces::piece(), wanted);
    if (res < 0)
        return RET_ERROR(static_cast<uint32_t>(res));
    std::memcpy(data, host_pieces::piece(), res);
    return res;
}

EXPORT(int, sceHttpRedirectCacheFlush) {
    TRACY_FUNC(sceHttpRedirectCacheFlush);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpRemoveRequestHeader, SceInt reqId, const char *name) {
    TRACY_FUNC(sceHttpRemoveRequestHeader, reqId, name);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    if (!name)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const std::lock_guard<std::mutex> lock(req->io);
    ecv::http::remove_header(req->request->config().headers, name);
    return 0;
}

EXPORT(SceInt, sceHttpRequestGetAllHeaders, SceInt reqId, Ptr<char> *header, SceSize *headerSize) {
    TRACY_FUNC(sceHttpRequestGetAllHeaders, reqId, header, headerSize);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    if (!header || !headerSize)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const std::lock_guard<std::mutex> lock(req->io);
    std::string headers;
    for (const auto &[key, value] : req->request->config().headers)
        headers.append(key).append(": ").append(value).append("\r\n");
    const auto h = copy_to_guest(emuenv, headers, "headers");
    req->guestPointers.emplace_back(h);
    *header = h;
    *headerSize = static_cast<SceSize>(headers.length());
    return 0;
}

EXPORT(SceInt, sceHttpSendRequest, SceInt reqId, const char *postData, SceSize size) {
    TRACY_FUNC(sceHttpSendRequest, reqId, postData, size);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    if (!postData && size != 0)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    // The console is online exactly while the host has a default network (and the network features of the
    // emulator are enabled).
    const bool online = emuenv.cfg.http_enable && host_network::snapshot().connected;

    guest_sched_release_for_block();
    const std::lock_guard<std::mutex> lock(req->io);
    ecv::http::TlsError tls;
    const uint32_t res = req->request->send(*req->conn, reinterpret_cast<const uint8_t *>(postData), size, online, tls);
    if (tls.error != 0) {
        const std::lock_guard<std::mutex> state_lock(emuenv.http.mutex);
        if (const auto tmpl = emuenv.http.templates.find(req->tmplId); tmpl != emuenv.http.templates.end())
            tmpl->second.lastSslError = tls;
    }
    if (res != 0) {
        LOG_WARN("sceHttpSendRequest {} {} failed: 0x{:08X}", req->request->config().method, req->url, res);
        return RET_ERROR(res);
    }
    LOG_INFO("sceHttpSendRequest {} {} -> {}", req->request->config().method, req->request->final_url().str(), req->request->head().status);
    return 0;
}


EXPORT(int, sceHttpSetAcceptEncodingGZIPEnabled) {
    TRACY_FUNC(sceHttpSetAcceptEncodingGZIPEnabled);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetAuthEnabled) {
    TRACY_FUNC(sceHttpSetAuthEnabled);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetAuthInfoCallback) {
    TRACY_FUNC(sceHttpSetAuthInfoCallback);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpSetAutoRedirect, SceInt id, SceBool enable) {
    TRACY_FUNC(sceHttpSetAutoRedirect, id, enable);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);
    if (!apply_to_object(emuenv.http, id, [&](Timeouts &, bool &redirect) { redirect = enable != SCE_FALSE; }))
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    return 0;
}

EXPORT(SceInt, sceHttpSetConnectTimeOut, SceInt id, SceUInt usec) {
    TRACY_FUNC(sceHttpSetConnectTimeOut, id, usec);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);
    if (!apply_to_object(emuenv.http, id, [&](Timeouts &t, bool &) { t.connect_us = usec; }))
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    return 0;
}

EXPORT(int, sceHttpSetCookieEnabled) {
    TRACY_FUNC(sceHttpSetCookieEnabled);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetCookieMaxNum) {
    TRACY_FUNC(sceHttpSetCookieMaxNum);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetCookieMaxNumPerDomain) {
    TRACY_FUNC(sceHttpSetCookieMaxNumPerDomain);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetCookieMaxSize) {
    TRACY_FUNC(sceHttpSetCookieMaxSize);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetCookieRecvCallback) {
    TRACY_FUNC(sceHttpSetCookieRecvCallback);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetCookieSendCallback) {
    TRACY_FUNC(sceHttpSetCookieSendCallback);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetCookieTotalMaxSize) {
    TRACY_FUNC(sceHttpSetCookieTotalMaxSize);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetDefaultAcceptEncodingGZIPEnabled) {
    TRACY_FUNC(sceHttpSetDefaultAcceptEncodingGZIPEnabled);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetEpoll) {
    TRACY_FUNC(sceHttpSetEpoll);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetEpollId) {
    TRACY_FUNC(sceHttpSetEpollId);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetIcmOption) {
    TRACY_FUNC(sceHttpSetIcmOption);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetInflateGZIPEnabled) {
    TRACY_FUNC(sceHttpSetInflateGZIPEnabled);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpSetNonblock) {
    TRACY_FUNC(sceHttpSetNonblock);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpSetRecvTimeOut, SceInt id, SceUInt usec) {
    TRACY_FUNC(sceHttpSetRecvTimeOut, id, usec);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);
    if (!apply_to_object(emuenv.http, id, [&](Timeouts &t, bool &) { t.recv_us = usec; }))
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    return 0;
}

EXPORT(int, sceHttpSetRedirectCallback) {
    TRACY_FUNC(sceHttpSetRedirectCallback);
    return UNIMPLEMENTED();
}


EXPORT(SceInt, sceHttpSetRequestContentLength, SceInt reqId, SceULong64 contentLength) {
    TRACY_FUNC(sceHttpSetRequestContentLength, reqId, contentLength);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const auto req = find_request(emuenv.http, reqId);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    const std::lock_guard<std::mutex> lock(req->io);
    req->contentLength = contentLength;
    req->request->config().declared_length = contentLength;
    ecv::http::set_header(req->request->config().headers, "Content-Length", std::to_string(contentLength));
    return 0;
}

EXPORT(SceInt, sceHttpSetResolveRetry, SceInt id, SceInt retry) {
    TRACY_FUNC(sceHttpSetResolveRetry, id, retry);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);
    if (retry < 0)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);
    if (!apply_to_object(emuenv.http, id, [&](Timeouts &t, bool &) { t.resolve_retry = retry; }))
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    return 0;
}

EXPORT(SceInt, sceHttpSetResolveTimeOut, SceInt id, SceUInt usec) {
    TRACY_FUNC(sceHttpSetResolveTimeOut, id, usec);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);
    if (!apply_to_object(emuenv.http, id, [&](Timeouts &t, bool &) { t.resolve_us = usec; }))
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    return 0;
}

EXPORT(SceInt, sceHttpSetResponseHeaderMaxSize, SceInt id, SceSize headerSize) {
    TRACY_FUNC(sceHttpSetResponseHeaderMaxSize, id, headerSize);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (headerSize == 0 || headerSize > SCE_HTTP_DEFAULT_RESPONSE_HEADER_MAX)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    const auto req = find_request(emuenv.http, id);
    if (!req)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);

    const std::lock_guard<std::mutex> lock(req->io);
    req->request->config().header_max = headerSize;
    return 0;
}

EXPORT(SceInt, sceHttpSetSendTimeOut, SceInt id, SceUInt usec) {
    TRACY_FUNC(sceHttpSetSendTimeOut, id, usec);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);
    if (!apply_to_object(emuenv.http, id, [&](Timeouts &t, bool &) { t.send_us = usec; }))
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    return 0;
}

EXPORT(int, sceHttpSslIsCtxCreated) {
    TRACY_FUNC(sceHttpSslIsCtxCreated);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpTerm) {
    TRACY_FUNC(sceHttpTerm);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    std::map<SceInt, std::shared_ptr<SceRequest>> requests;
    {
        const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
        requests.swap(emuenv.http.requests);
        emuenv.http.connections.clear();
        emuenv.http.templates.clear();
    }
    for (auto &[id, req] : requests) {
        req->request->abort();
        for (auto pointer : req->guestPointers)
            free(emuenv.mem, pointer.address());
        req->guestPointers.clear();
    }
    for (auto &pointer : emuenv.http.guestPointers)
        free(emuenv.mem, pointer.address());
    emuenv.http.guestPointers.clear();
    emuenv.http.inited = false;
    emuenv.http.next_id = 1;
    return 0;
}

EXPORT(int, sceHttpUnsetEpoll) {
    TRACY_FUNC(sceHttpUnsetEpoll);
    return UNIMPLEMENTED();
}


EXPORT(SceInt, sceHttpUriBuild, char *out, SceSize *require, SceSize prepare, const SceHttpUriElement *srcElement, SceUInt option) {
    TRACY_FUNC(sceHttpUriBuild, out, require, prepare, srcElement, option);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (!out || !srcElement)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    // TODO: need example from game

    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpUriEscape, char *out, SceSize *require, SceSize prepare, const char *in) {
    TRACY_FUNC(sceHttpUriEscape, out, require, prepare, in);
    const uint32_t result = http::uri::escape(out, require, prepare, in, emuenv.kernel.compiled_sdk_version(emuenv.mem));
    return result ? RET_ERROR(result) : 0;
}

EXPORT(SceInt, sceHttpUriMerge, char *mergedUrl, const char *url, const char *relativeUrl, SceSize *require, SceSize prepare, SceUInt option) {
    TRACY_FUNC(sceHttpUriMerge, mergedUrl, url, relativeUrl, require, prepare, option);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    if (!mergedUrl || !relativeUrl)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    if (!url)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_URL);

    // TODO: need example from game

    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpUriParse, SceHttpUriElement *out, const char *srcUrl, Ptr<void> pool, SceSize *require, SceSize prepare) {
    TRACY_FUNC(sceHttpUriParse, out, srcUrl, pool, require, prepare);

    if (!srcUrl)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_URL);

    if ((!pool || !out) && !require) {
        return SCE_HTTP_ERROR_INVALID_VALUE;
    }

    net_utils::parsedUrl parsed;
    auto parseRet = net_utils::parse_url(srcUrl, parsed);
    if (parseRet != 0) {
        switch (parseRet) {
        case SCE_HTTP_ERROR_UNKNOWN_SCHEME: {
            LOG_WARN("SCHEME IS: {}", parsed.scheme);
            return RET_ERROR(SCE_HTTP_ERROR_UNKNOWN_SCHEME);
        }
        case SCE_HTTP_ERROR_OUT_OF_SIZE: return RET_ERROR(SCE_HTTP_ERROR_OUT_OF_SIZE);
        default:
            LOG_WARN("Returning missing case of parse_url {}", (int)parseRet);
            assert(false);
            return parseRet;
        }
    }

    if (parsed.invalid)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_URL);

    if (parsed.port.empty())
        parsed.port = "0"; // Threat 0 as invalid, even if it isn't

    const SceSize internal_require = parsed.scheme.size() + parsed.username.size() + parsed.password.size() + parsed.hostname.size() + parsed.path.size() + parsed.query.size() + parsed.fragment.size() + 7;
    if (require) {
        *require = internal_require;
    }
    if (prepare < internal_require)
        return RET_ERROR(SCE_HTTP_ERROR_OUT_OF_MEMORY);

    if (pool && out) {
        memset(out, 0, sizeof(*out));
        auto pool_ptr = pool.address();
        const auto set_str_value = [&](Ptr<char> &field, const std::string &value) {
            field = Ptr<char>(pool_ptr);
            strcpy(field.get(emuenv.mem), value.c_str());
            pool_ptr += value.size() + 1;
        };
        out->opaque = false;
        set_str_value(out->scheme, parsed.scheme);
        set_str_value(out->username, parsed.username);
        set_str_value(out->password, parsed.password);
        set_str_value(out->hostname, parsed.hostname);
        set_str_value(out->path, parsed.path);
        set_str_value(out->query, parsed.query);
        set_str_value(out->fragment, parsed.fragment);
        SceUShort16 port = string_utils::stoi_def(parsed.port);
        out->port = port;
    }

    return 0;
}

EXPORT(SceInt, sceHttpUriSweepPath, char *dst, const char *src, SceSize srcSize) {
    TRACY_FUNC(sceHttpUriSweepPath, dst, src, srcSize);
    if (srcSize == 0)
        return 0;

    if (!dst || !src)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    auto srcStr = std::string(src);

    unsigned int srcStrLen = srcSize - 1;
    if (srcStr[0] == '/') {
        auto lex = std::filesystem::path(src).lexically_normal();
        const std::string lexStr = lex.string();
        const char *realPath = lexStr.c_str();
        strcpy(dst, realPath);
    } else {
        // Nicely copy the contents of src into dst
        memcpy(dst, src, srcStrLen);
        dst[srcSize - 1] = 0;
    }

    return 0;
}

EXPORT(SceInt, sceHttpUriUnescape, char *out, SceSize *require, SceSize prepare, const char *in) {
    TRACY_FUNC(sceHttpUriUnescape, out, require, prepare, in);
    const uint32_t result = http::uri::unescape(out, require, prepare, in, emuenv.kernel.compiled_sdk_version(emuenv.mem));
    return result ? RET_ERROR(result) : 0;
}

EXPORT(int, sceHttpWaitRequest) {
    TRACY_FUNC(sceHttpWaitRequest);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpWaitRequestCB) {
    TRACY_FUNC(sceHttpWaitRequestCB);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpsDisableOption, SceHttpsFlags sslFlags) {
    TRACY_FUNC(sceHttpsDisableOption, sslFlags);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    // the default of the templates created afterwards
    const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
    emuenv.http.defaultSslFlags &= ~static_cast<uint32_t>(sslFlags);
    return 0;
}

EXPORT(SceInt, sceHttpsDisableOption2, SceInt tmplId, SceHttpsFlags sslFlags) {
    TRACY_FUNC(sceHttpsDisableOption2, tmplId, sslFlags);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
    const auto tmpl = emuenv.http.templates.find(tmplId);
    if (tmpl == emuenv.http.templates.end())
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    tmpl->second.sslFlags &= ~static_cast<uint32_t>(sslFlags);
    return 0;
}

EXPORT(int, sceHttpsDisableOptionPrivate) {
    TRACY_FUNC(sceHttpsDisableOptionPrivate);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpsEnableOption2, SceInt tmplId, SceHttpsFlags sslFlags) {
    TRACY_FUNC(sceHttpsEnableOption2, tmplId, sslFlags);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
    const auto tmpl = emuenv.http.templates.find(tmplId);
    if (tmpl == emuenv.http.templates.end())
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    tmpl->second.sslFlags |= static_cast<uint32_t>(sslFlags);
    return 0;
}

EXPORT(SceInt, sceHttpsEnableOption, SceHttpsFlags sslFlags) {
    TRACY_FUNC(sceHttpsEnableOption, sslFlags);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
    emuenv.http.defaultSslFlags |= static_cast<uint32_t>(sslFlags);
    return 0;
}

EXPORT(int, sceHttpsEnableOptionPrivate) {
    TRACY_FUNC(sceHttpsEnableOptionPrivate);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpsFreeCaList) {
    TRACY_FUNC(sceHttpsFreeCaList);
    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpsGetCaList) {
    TRACY_FUNC(sceHttpsGetCaList);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpsGetSslError, SceInt tmplId, SceInt *errNum, SceUInt *detail) {
    TRACY_FUNC(sceHttpsGetSslError, tmplId, errNum, detail);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
    const auto tmpl = emuenv.http.templates.find(tmplId);
    if (tmpl == emuenv.http.templates.end())
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    if (errNum)
        *errNum = static_cast<SceInt>(tmpl->second.lastSslError.error);
    if (detail)
        *detail = tmpl->second.lastSslError.detail;
    return 0;
}

EXPORT(int, sceHttpsLoadCert) {
    TRACY_FUNC(sceHttpsLoadCert);
    return UNIMPLEMENTED();
}

EXPORT(SceInt, sceHttpsSetSslCallback, SceInt tmplId, SceHttpsCallback cbFunction, void *userArg) {
    TRACY_FUNC(sceHttpsSetSslCallback, tmplId, cbFunction, userArg);
    if (!emuenv.http.inited)
        return RET_ERROR(SCE_HTTP_ERROR_BEFORE_INIT);

    {
        const std::lock_guard<std::mutex> lock(emuenv.http.mutex);
        if (!emuenv.http.templates.contains(tmplId))
            return RET_ERROR(SCE_HTTP_ERROR_INVALID_ID);
    }

    if (!cbFunction)
        return RET_ERROR(SCE_HTTP_ERROR_INVALID_VALUE);

    return UNIMPLEMENTED();
}

EXPORT(int, sceHttpsUnloadCert) {
    TRACY_FUNC(sceHttpsUnloadCert);
    return UNIMPLEMENTED();
}
