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

// The HTTP client behind SceHttp: one Request per sceHttpCreateRequest*, sent on the calling guest thread
// (sceHttpSendRequest blocks like the firmware's blocking mode), its body streamed by sceHttpReadData.
// TLS through OpenSSL (SNI, the host's CA store, the SceHttps verification flags), keep-alive reuse per
// connection object, automatic redirects, chunked bodies, per-object timeouts and abort from any thread.
// Large file bodies are handed to the host's system downloader (DownloadHost) and read back from the file
// it is filling, so a multi-gigabyte package never streams through the guest's socket.

#include <http/protocol.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace ecv::http {

// SceHttp / SceHttps error codes the client returns (values of the firmware's libhttp error table).
enum ClientError : uint32_t {
    ERR_NETWORK = 0x80431063,
    ERR_BAD_RESPONSE = 0x80431064,
    ERR_BEFORE_SEND = 0x80431065,
    ERR_AFTER_SEND = 0x80431066,
    ERR_TIMEOUT = 0x80431068,
    ERR_READ_BY_HEAD_METHOD = 0x8043106F,
    ERR_TOO_LARGE_RESPONSE_HEADER = 0x80431073,
    ERR_SSL = 0x80431075,
    ERR_ABORTED = 0x80431080,
    ERR_UNKNOWN = 0x80431081,
    ERR_RESOLVER_ENODNS = 0x80436002,
    ERR_RESOLVER_ETIMEDOUT = 0x80436003,
    ERR_RESOLVER_ENOHOST = 0x80436007,
    HTTPS_ERR_CERT = 0x80435060,
    HTTPS_ERR_HANDSHAKE = 0x80435061,
    HTTPS_ERR_IO = 0x80435062,
};

// SceHttpsFlags
enum SslFlag : uint32_t {
    SSL_SERVER_VERIFY = 1u << 0,
    SSL_CLIENT_VERIFY = 1u << 1,
    SSL_CN_CHECK = 1u << 2,
    SSL_NOT_AFTER_CHECK = 1u << 3,
    SSL_NOT_BEFORE_CHECK = 1u << 4,
    SSL_KNOWN_CA_CHECK = 1u << 5,
    SSL_DEFAULT_FLAGS = SSL_SERVER_VERIFY | SSL_CN_CHECK | SSL_NOT_AFTER_CHECK | SSL_NOT_BEFORE_CHECK | SSL_KNOWN_CA_CHECK,
};

// sceHttpsGetSslError detail bits (provisional: SDK header order of the verification failures).
enum SslDetail : uint32_t {
    SSL_DETAIL_INTERNAL = 0x01,
    SSL_DETAIL_INVALID_CERT = 0x02,
    SSL_DETAIL_CN_CHECK = 0x04,
    SSL_DETAIL_NOT_AFTER_CHECK = 0x08,
    SSL_DETAIL_NOT_BEFORE_CHECK = 0x10,
    SSL_DETAIL_UNKNOWN_CA = 0x20,
};

// Default timeouts of a new template (provisional: SDK documentation defaults, not read from libhttp).
struct Timeouts {
    uint32_t resolve_us = 1'000'000;
    int resolve_retry = 4;
    uint32_t connect_us = 30'000'000;
    uint32_t send_us = 120'000'000;
    uint32_t recv_us = 120'000'000;
};

// Redirects followed by one sceHttpSendRequest (provisional).
constexpr int kMaxRedirects = 10;

struct TlsError {
    uint32_t error = 0; // HTTPS_ERR_*
    uint32_t detail = 0; // SslDetail bits
};

// ------------------------------------------------------------------------------------ system downloader

struct DownloadStatus {
    int status = 0; // DownloadManager STATUS_* (see below)
    uint64_t bytes = 0; // bytes written so far from offset 0
    int64_t total = -1;
    int64_t reason = 0; // -1: the download was cancelled by the user
};

enum DownloadState : int {
    DL_PENDING = 1,
    DL_RUNNING = 2,
    DL_PAUSED = 4,
    DL_SUCCESSFUL = 8,
    DL_FAILED = 16,
};

struct DownloadRequest {
    std::string url;
    std::string headers; // "Name: value\n" lines to replay
    std::string title;
    std::string title_id;
    std::string content_id;
    uint64_t total = 0;
};

struct DownloadHost {
    // Starts (or finds the running/finished) download of `url`; returns its id and the absolute path of the
    // file it fills, nullopt when the downloader refused.
    std::function<std::optional<std::pair<int64_t, std::string>>(const DownloadRequest &)> open;
    std::function<DownloadStatus(int64_t)> query;
    // The guest read the whole body: the downloader may drop the file.
    std::function<void(int64_t)> consumed;
};

// Registered by the platform layer (Android: the Emulator activity); without one every body streams.
void set_download_host(std::shared_ptr<const DownloadHost> host);
std::shared_ptr<const DownloadHost> download_host();

// ---------------------------------------------------------------------------------------- transport

class Transport;
using TransportPtr = std::unique_ptr<Transport>;

// One SceHttp connection object: its origin, keep-alive setting and the idle socket a finished request
// leaves for the next request to the same origin.
class Connection {
public:
    Connection(Url origin, bool keep_alive);
    ~Connection();
    const Url &origin() const { return origin_; }
    bool keep_alive() const { return keep_alive_; }
    TransportPtr take_idle(const Url &url);
    void park(TransportPtr transport);
    void close_idle();

private:
    Url origin_;
    bool keep_alive_;
    std::mutex mutex_;
    TransportPtr idle_;
};

struct RequestConfig {
    std::string method; // "GET", "POST", ...
    Url url;
    bool http10 = false;
    std::string user_agent;
    HeaderList headers; // the guest's request headers, in insertion order
    uint64_t declared_length = 0; // contentLength of sceHttpCreateRequest*
    Timeouts timeouts;
    bool auto_redirect = true;
    uint32_t ssl_flags = SSL_DEFAULT_FLAGS;
    size_t header_max = 5 * 1024;
    bool allow_hand_off = true; // false: never hand the body to the system downloader (header probes)
};

class Request {
public:
    explicit Request(RequestConfig config);
    ~Request();

    RequestConfig &config() { return config_; }

    // Blocking send: connect (or reuse), write the head and `body`, read the response head, follow
    // redirects. 0 or an error code; `tls` gets the TLS failure of an ERR_SSL answer.
    uint32_t send(Connection &connection, const uint8_t *body, size_t body_size, bool network_enabled, TlsError &tls);

    // Blocking read of the body: >= 0 bytes (0 = end of body), or an error code (as a negative int).
    int32_t read(Connection &connection, uint8_t *out, uint32_t size);

    // From any thread: every blocked and later call returns ERR_ABORTED.
    void abort() { aborted_.store(true); }
    bool aborted() const { return aborted_.load(); }

    bool sent() const { return sent_; }
    const ResponseHead &head() const { return head_; }
    const std::string &raw_head() const { return raw_head_; }
    const BodyFraming &framing() const { return framing_; }
    const Url &final_url() const { return final_url_; }
    bool handed_off() const { return download_id_ >= 0; }
    int last_errno() const { return last_errno_; }

private:
    uint32_t exchange(Connection &connection, const Url &url, const std::string &method, const uint8_t *body, size_t body_size, TlsError &tls);
    uint32_t read_head();
    void try_hand_off();
    int32_t read_socket(Connection &connection, uint8_t *out, uint32_t size);
    int32_t read_download(uint8_t *out, uint32_t size);
    void finish_body(Connection &connection);

    RequestConfig config_;
    std::atomic<bool> aborted_{ false };
    bool sent_ = false;
    bool body_done_ = false;
    int last_errno_ = 0;
    TransportPtr transport_;
    Url final_url_;
    std::string method_;
    ResponseHead head_;
    std::string raw_head_;
    BodyFraming framing_;
    uint64_t body_remaining_ = 0; // Framing::Length
    std::string pending_; // received bytes not yet decoded/returned
    ChunkedDecoder chunked_;

    // hand-off to the system downloader
    std::shared_ptr<const DownloadHost> host_;
    int64_t download_id_ = -1;
    std::string download_path_;
    uint64_t download_offset_ = 0; // next resource byte the guest reads
    uint64_t download_end_ = 0; // one past the last resource byte of this answer
    bool download_consumed_ = false;
    void *download_file_ = nullptr; // FILE*
};

// Builds the "Name: value\n" header lines a downloader replays for `config` (everything but hop-by-hop and
// range fields). Exposed for the host tests.
std::string replay_headers(const RequestConfig &config);

} // namespace ecv::http
