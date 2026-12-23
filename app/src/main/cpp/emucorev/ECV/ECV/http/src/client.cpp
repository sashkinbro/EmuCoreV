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

#include <http/client.h>

#include <util/log.h>
#include <util/touch_pages.h>

#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
using socket_t = SOCKET;
static constexpr socket_t kInvalidSocket = INVALID_SOCKET;
static int poll_sockets(pollfd *fds, unsigned n, int timeout_ms) { return WSAPoll(fds, n, timeout_ms); }
static void close_socket(socket_t s) { closesocket(s); }
static int socket_error() { return WSAGetLastError(); }
static bool set_nonblocking(socket_t s) {
    u_long mode = 1;
    return ioctlsocket(s, FIONBIO, &mode) == 0;
}
static bool in_progress(int err) { return err == WSAEWOULDBLOCK || err == WSAEINPROGRESS; }
static bool would_block(int err) { return err == WSAEWOULDBLOCK; }
#else
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
using socket_t = int;
static constexpr socket_t kInvalidSocket = -1;
static int poll_sockets(pollfd *fds, unsigned n, int timeout_ms) { return poll(fds, n, timeout_ms); }
static void close_socket(socket_t s) { close(s); }
static int socket_error() { return errno; }
static bool set_nonblocking(socket_t s) {
    const int flags = fcntl(s, F_GETFL, 0);
    return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
static bool in_progress(int err) { return err == EINPROGRESS || err == EWOULDBLOCK || err == EAGAIN; }
static bool would_block(int err) { return err == EWOULDBLOCK || err == EAGAIN; }
#endif

namespace ecv::http {

namespace {

using Clock = std::chrono::steady_clock;

// Aborts are noticed within this slice of every wait.
constexpr int kAbortSliceMs = 50;

int32_t as_result(uint32_t error) { return static_cast<int32_t>(error); }

// ------------------------------------------------------------------------------ download host registry

std::mutex g_host_mutex;
std::shared_ptr<const DownloadHost> g_host;

// ----------------------------------------------------------------------------------------- TLS context

// The host's trust store. Android keeps its CA certificates as one PEM file per certificate (the
// conscrypt APEX since Android 14, /system before); OpenSSL's hashed-directory lookup does not match the
// file names, so every file is loaded into the store once.
void load_ca_directory(X509_STORE *store, const std::filesystem::path &dir, int &loaded) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec))
        return;
    for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
        FILE *file = fopen(entry.path().string().c_str(), "rb");
        if (!file)
            continue;
        while (X509 *cert = PEM_read_X509(file, nullptr, nullptr, nullptr)) {
            if (X509_STORE_add_cert(store, cert) == 1)
                loaded++;
            X509_free(cert);
        }
        fclose(file);
        ERR_clear_error();
    }
}

SSL_CTX *client_context() {
    static std::once_flag once;
    static SSL_CTX *ctx = nullptr;
    std::call_once(once, [] {
        ctx = SSL_CTX_new(TLS_client_method());
        if (!ctx)
            return;
        SSL_CTX_set_mode(ctx, SSL_MODE_AUTO_RETRY | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER | SSL_MODE_ENABLE_PARTIAL_WRITE);
        // the Vita's libssl speaks TLS 1.0-1.2; servers of its era may still offer only those
        SSL_CTX_set_min_proto_version(ctx, TLS1_VERSION);
        SSL_CTX_set_security_level(ctx, 0);
        X509_STORE *store = SSL_CTX_get_cert_store(ctx);
        int loaded = 0;
#ifdef __ANDROID__
        load_ca_directory(store, "/apex/com.android.conscrypt/cacerts", loaded);
        if (loaded == 0)
            load_ca_directory(store, "/system/etc/security/cacerts", loaded);
#else
        if (SSL_CTX_set_default_verify_paths(ctx) == 1)
            loaded = 1;
#endif
        (void)store;
        LOG_INFO("HTTP client: TLS trust store has {} certificates", loaded);
    });
    return ctx;
}

int verify_flags_index() {
    static const int index = SSL_get_ex_new_index(0, nullptr, nullptr, nullptr, nullptr);
    return index;
}

int detail_index() {
    static const int index = SSL_get_ex_new_index(0, nullptr, nullptr, nullptr, nullptr);
    return index;
}

// Applies the SceHttps flags that are cleared (a cleared check accepts that failure) and records what failed.
int verify_callback(int preverify_ok, X509_STORE_CTX *store_ctx) {
    if (preverify_ok)
        return 1;
    SSL *ssl = static_cast<SSL *>(X509_STORE_CTX_get_ex_data(store_ctx, SSL_get_ex_data_X509_STORE_CTX_idx()));
    if (!ssl)
        return 0;
    const auto flags = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(SSL_get_ex_data(ssl, verify_flags_index())));
    auto detail = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(SSL_get_ex_data(ssl, detail_index())));
    bool accept = false;
    switch (X509_STORE_CTX_get_error(store_ctx)) {
    case X509_V_ERR_CERT_HAS_EXPIRED:
        detail |= SSL_DETAIL_NOT_AFTER_CHECK;
        accept = !(flags & SSL_NOT_AFTER_CHECK);
        break;
    case X509_V_ERR_CERT_NOT_YET_VALID:
        detail |= SSL_DETAIL_NOT_BEFORE_CHECK;
        accept = !(flags & SSL_NOT_BEFORE_CHECK);
        break;
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT:
    case X509_V_ERR_UNABLE_TO_GET_ISSUER_CERT_LOCALLY:
    case X509_V_ERR_SELF_SIGNED_CERT_IN_CHAIN:
    case X509_V_ERR_DEPTH_ZERO_SELF_SIGNED_CERT:
    case X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE:
        detail |= SSL_DETAIL_UNKNOWN_CA;
        accept = !(flags & SSL_KNOWN_CA_CHECK);
        break;
    case X509_V_ERR_HOSTNAME_MISMATCH:
        detail |= SSL_DETAIL_CN_CHECK;
        accept = !(flags & SSL_CN_CHECK);
        break;
    default:
        detail |= SSL_DETAIL_INVALID_CERT;
        break;
    }
    SSL_set_ex_data(ssl, detail_index(), reinterpret_cast<void *>(static_cast<uintptr_t>(detail)));
    return accept ? 1 : 0;
}

} // namespace

void set_download_host(std::shared_ptr<const DownloadHost> host) {
    const std::lock_guard<std::mutex> lock(g_host_mutex);
    g_host = std::move(host);
}

std::shared_ptr<const DownloadHost> download_host() {
    const std::lock_guard<std::mutex> lock(g_host_mutex);
    return g_host;
}

// ------------------------------------------------------------------------------------------ transport

class Transport {
public:
    Transport(socket_t socket, std::string host, uint16_t port, bool secure)
        : socket_(socket)
        , host_(std::move(host))
        , port_(port)
        , secure_(secure) {}

    ~Transport() {
        if (ssl_) {
            SSL_shutdown(ssl_);
            SSL_free(ssl_);
        }
        if (socket_ != kInvalidSocket)
            close_socket(socket_);
    }

    bool matches(const Url &url) const { return url.host == host_ && url.port == port_ && url.secure() == secure_; }

    // A parked socket the server already closed (or that has unexpected bytes) is not reusable.
    bool alive() const {
        pollfd pfd{ socket_, POLLIN, 0 };
        const int ready = poll_sockets(&pfd, 1, 0);
        return ready == 0;
    }

    uint32_t handshake(const Url &url, uint32_t flags, uint32_t timeout_us, const std::atomic<bool> &abort, TlsError &tls) {
        SSL_CTX *ctx = client_context();
        if (!ctx || !(ssl_ = SSL_new(ctx))) {
            tls = { HTTPS_ERR_INTERNAL_VALUE, SSL_DETAIL_INTERNAL };
            return ERR_SSL;
        }
        SSL_set_fd(ssl_, static_cast<int>(socket_));
        SSL_set_tlsext_host_name(ssl_, url.host.c_str());
        SSL_set_ex_data(ssl_, verify_flags_index(), reinterpret_cast<void *>(static_cast<uintptr_t>(flags)));
        SSL_set_ex_data(ssl_, detail_index(), nullptr);
        if (flags & SSL_SERVER_VERIFY) {
            SSL_set_verify(ssl_, SSL_VERIFY_PEER, verify_callback);
            if (flags & SSL_CN_CHECK)
                SSL_set1_host(ssl_, url.host.c_str());
        } else {
            SSL_set_verify(ssl_, SSL_VERIFY_NONE, nullptr);
        }
        const auto deadline = Clock::now() + std::chrono::microseconds(timeout_us);
        while (true) {
            ERR_clear_error();
            const int ret = SSL_connect(ssl_);
            if (ret == 1)
                return 0;
            const int err = SSL_get_error(ssl_, ret);
            short events = 0;
            if (err == SSL_ERROR_WANT_READ)
                events = POLLIN;
            else if (err == SSL_ERROR_WANT_WRITE)
                events = POLLOUT;
            else {
                const auto detail = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(SSL_get_ex_data(ssl_, detail_index())));
                const long verify = SSL_get_verify_result(ssl_);
                tls = { verify != X509_V_OK || detail != 0 ? static_cast<uint32_t>(HTTPS_ERR_CERT) : static_cast<uint32_t>(HTTPS_ERR_HANDSHAKE),
                    detail != 0 ? detail : static_cast<uint32_t>(SSL_DETAIL_INTERNAL) };
                char reason[256]{};
                ERR_error_string_n(ERR_peek_last_error(), reason, sizeof(reason));
                LOG_WARN("HTTP client: TLS handshake with {} failed (ssl error {}, verify {}, detail 0x{:X}): {}", url.host, err, verify, tls.detail, reason);
                return ERR_SSL;
            }
            const uint32_t wait = wait_ready(events, deadline, abort);
            if (wait != 0)
                return wait;
        }
    }

    // 0 when every byte was written, else an error.
    uint32_t write_all(const uint8_t *data, size_t size, uint32_t timeout_us, const std::atomic<bool> &abort) {
        auto deadline = Clock::now() + std::chrono::microseconds(timeout_us);
        size_t done = 0;
        while (done < size) {
            if (abort.load())
                return ERR_ABORTED;
            const size_t chunk = std::min<size_t>(size - done, 1 << 20);
            short events = POLLOUT;
            if (ssl_) {
                ERR_clear_error();
                const int ret = SSL_write(ssl_, data + done, static_cast<int>(chunk));
                if (ret > 0) {
                    done += static_cast<size_t>(ret);
                    deadline = Clock::now() + std::chrono::microseconds(timeout_us);
                    continue;
                }
                const int err = SSL_get_error(ssl_, ret);
                if (err == SSL_ERROR_WANT_READ)
                    events = POLLIN;
                else if (err != SSL_ERROR_WANT_WRITE)
                    return ERR_NETWORK;
            } else {
#ifdef _WIN32
                const int ret = send(socket_, reinterpret_cast<const char *>(data + done), static_cast<int>(chunk), 0);
#else
                const ssize_t ret = send(socket_, data + done, chunk, MSG_NOSIGNAL);
#endif
                if (ret > 0) {
                    done += static_cast<size_t>(ret);
                    deadline = Clock::now() + std::chrono::microseconds(timeout_us);
                    continue;
                }
                if (ret < 0 && !would_block(socket_error())) {
                    errno_ = socket_error();
                    return ERR_NETWORK;
                }
            }
            const uint32_t wait = wait_ready(events, deadline, abort);
            if (wait != 0)
                return wait;
        }
        return 0;
    }

    // > 0 bytes, 0 when the server closed the connection, or an error (negative).
    int32_t read_some(uint8_t *out, size_t size, uint32_t timeout_us, const std::atomic<bool> &abort) {
        const auto deadline = Clock::now() + std::chrono::microseconds(timeout_us);
        size = std::min<size_t>(size, 1 << 20);
        while (true) {
            if (abort.load())
                return as_result(ERR_ABORTED);
            short events = POLLIN;
            if (ssl_) {
                ERR_clear_error();
                const int ret = SSL_read(ssl_, out, static_cast<int>(size));
                if (ret > 0)
                    return ret;
                const int err = SSL_get_error(ssl_, ret);
                if (err == SSL_ERROR_ZERO_RETURN)
                    return 0;
                if (err == SSL_ERROR_WANT_WRITE)
                    events = POLLOUT;
                else if (err != SSL_ERROR_WANT_READ) {
                    // an unclean close after the last byte is a close, not a failure, for UntilClose bodies
                    if (err == SSL_ERROR_SYSCALL && ERR_peek_error() == 0)
                        return 0;
                    return as_result(ERR_NETWORK);
                }
            } else {
#ifdef _WIN32
                const int ret = recv(socket_, reinterpret_cast<char *>(out), static_cast<int>(size), 0);
#else
                const ssize_t ret = recv(socket_, out, size, 0);
#endif
                if (ret > 0)
                    return static_cast<int32_t>(ret);
                if (ret == 0)
                    return 0;
                if (!would_block(socket_error())) {
                    errno_ = socket_error();
                    return as_result(ERR_NETWORK);
                }
            }
            const uint32_t wait = wait_ready(events, deadline, abort);
            if (wait != 0)
                return as_result(wait);
        }
    }

    int last_errno() const { return errno_; }

    static constexpr uint32_t HTTPS_ERR_INTERNAL_VALUE = 0x80435063;

private:
    uint32_t wait_ready(short events, Clock::time_point deadline, const std::atomic<bool> &abort) {
        while (true) {
            if (abort.load())
                return ERR_ABORTED;
            const auto now = Clock::now();
            if (now >= deadline)
                return ERR_TIMEOUT;
            const int slice = static_cast<int>(std::min<int64_t>(kAbortSliceMs, std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count() + 1));
            pollfd pfd{ socket_, events, 0 };
            const int ready = poll_sockets(&pfd, 1, slice);
            if (ready > 0)
                return 0; // readable/writable or an error the next call reports
            if (ready < 0 && socket_error() != EINTR)
                return ERR_NETWORK;
        }
    }

    socket_t socket_;
    std::string host_;
    uint16_t port_;
    bool secure_;
    SSL *ssl_ = nullptr;
    int errno_ = 0;
};

namespace {

struct Resolved {
    std::mutex mutex;
    bool done = false;
    int status = 0;
    addrinfo *result = nullptr;
    ~Resolved() {
        if (result)
            freeaddrinfo(result);
    }
};

// getaddrinfo has no timeout of its own: it runs on a helper thread that is abandoned (and frees its own
// result) when the caller times out or aborts.
uint32_t resolve(const Url &url, const Timeouts &timeouts, const std::atomic<bool> &abort, std::shared_ptr<Resolved> &out) {
    auto state = std::make_shared<Resolved>();
    const std::string host = url.host;
    const std::string port = std::to_string(url.port);
    std::thread([state, host, port] {
        addrinfo hints{};
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        addrinfo *result = nullptr;
        const int status = getaddrinfo(host.c_str(), port.c_str(), &hints, &result);
        const std::lock_guard<std::mutex> lock(state->mutex);
        state->status = status;
        state->result = result;
        state->done = true;
    }).detach();
    const auto budget = std::chrono::microseconds(static_cast<uint64_t>(timeouts.resolve_us) * static_cast<uint64_t>(std::max(1, timeouts.resolve_retry + 1)));
    const auto deadline = Clock::now() + budget;
    while (true) {
        {
            const std::lock_guard<std::mutex> lock(state->mutex);
            if (state->done) {
                if (state->status != 0 || !state->result) {
                    LOG_WARN("HTTP client: cannot resolve {} ({})", url.host, state->status);
                    return ERR_RESOLVER_ENOHOST;
                }
                out = state;
                return 0;
            }
        }
        if (abort.load())
            return ERR_ABORTED;
        if (Clock::now() >= deadline)
            return ERR_RESOLVER_ETIMEDOUT;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

uint32_t open_transport(const Url &url, const RequestConfig &config, const std::atomic<bool> &abort, TransportPtr &out, TlsError &tls, int &last_errno) {
    std::shared_ptr<Resolved> resolved;
    if (const uint32_t res = resolve(url, config.timeouts, abort, resolved))
        return res;

    uint32_t failure = ERR_NETWORK;
    for (addrinfo *ai = resolved->result; ai; ai = ai->ai_next) {
        if (abort.load())
            return ERR_ABORTED;
        socket_t s = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (s == kInvalidSocket)
            continue;
        if (!set_nonblocking(s)) {
            close_socket(s);
            continue;
        }
#ifdef SO_NOSIGPIPE
        int one = 1;
        setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#endif
        int nodelay = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&nodelay), sizeof(nodelay));
        const int ret = connect(s, ai->ai_addr, static_cast<int>(ai->ai_addrlen));
        bool connected = ret == 0;
        if (!connected && in_progress(socket_error())) {
            const auto deadline = Clock::now() + std::chrono::microseconds(config.timeouts.connect_us);
            while (!connected) {
                if (abort.load()) {
                    close_socket(s);
                    return ERR_ABORTED;
                }
                if (Clock::now() >= deadline) {
                    failure = ERR_TIMEOUT;
                    break;
                }
                pollfd pfd{ s, POLLOUT, 0 };
                const int ready = poll_sockets(&pfd, 1, kAbortSliceMs);
                if (ready > 0) {
                    int error = 0;
                    socklen_t len = sizeof(error);
                    getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&error), &len);
                    if (error == 0)
                        connected = true;
                    else {
                        last_errno = error;
                        failure = ERR_NETWORK;
                        break;
                    }
                }
            }
        } else if (!connected) {
            last_errno = socket_error();
        }
        if (!connected) {
            close_socket(s);
            continue;
        }
        auto transport = std::make_unique<Transport>(s, url.host, url.port, url.secure());
        if (url.secure()) {
            if (const uint32_t res = transport->handshake(url, config.ssl_flags, config.timeouts.recv_us, abort, tls))
                return res;
        }
        out = std::move(transport);
        return 0;
    }
    LOG_WARN("HTTP client: cannot connect to {}:{} (errno {})", url.host, url.port, last_errno);
    return failure;
}

bool is_hop_header(std::string_view name) {
    static constexpr std::string_view hop[] = { "Host", "Connection", "Keep-Alive", "Content-Length", "Transfer-Encoding",
        "Range", "If-Range", "TE", "Trailer", "Upgrade", "Proxy-Connection" };
    for (const auto h : hop) {
        if (iequals(name, h))
            return true;
    }
    return false;
}

} // namespace

std::string replay_headers(const RequestConfig &config) {
    std::string out;
    bool has_agent = false;
    for (const auto &[key, value] : config.headers) {
        if (is_hop_header(key))
            continue;
        has_agent |= iequals(key, "User-Agent");
        out.append(key).append(": ").append(value).append("\n");
    }
    if (!has_agent && !config.user_agent.empty())
        out.insert(0, "User-Agent: " + config.user_agent + "\n");
    return out;
}

// --------------------------------------------------------------------------------------- connection

Connection::Connection(Url origin, bool keep_alive)
    : origin_(std::move(origin))
    , keep_alive_(keep_alive) {}

Connection::~Connection() = default;

TransportPtr Connection::take_idle(const Url &url) {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (idle_ && idle_->matches(url) && idle_->alive())
        return std::move(idle_);
    idle_.reset();
    return nullptr;
}

void Connection::park(TransportPtr transport) {
    const std::lock_guard<std::mutex> lock(mutex_);
    idle_ = keep_alive_ ? std::move(transport) : nullptr;
}

void Connection::close_idle() {
    const std::lock_guard<std::mutex> lock(mutex_);
    idle_.reset();
}

// ------------------------------------------------------------------------------------------- request

Request::Request(RequestConfig config)
    : config_(std::move(config)) {}

Request::~Request() {
    if (download_file_)
        fclose(static_cast<FILE *>(download_file_));
}

uint32_t Request::send(Connection &connection, const uint8_t *body, size_t body_size, bool network_enabled, TlsError &tls) {
    touch_pages_for_reading(body, body_size);
    if (sent_)
        return ERR_AFTER_SEND;
    if (aborted_.load())
        return ERR_ABORTED;
    if (!network_enabled)
        return ERR_RESOLVER_ENODNS; // no access point connection: there is no DNS server to ask

    Url url = config_.url;
    std::string method = config_.method;
    std::vector<uint8_t> payload(body, body + body_size);
    for (int hop = 0;; hop++) {
        const uint32_t res = exchange(connection, url, method, payload.data(), payload.size(), tls);
        if (res != 0) {
            transport_.reset();
            return res;
        }
        const std::string *location = find_header(head_.headers, "Location");
        if (!config_.auto_redirect || !is_redirect(head_.status) || !location || hop >= kMaxRedirects)
            break;
        const auto next = resolve_reference(url, *location);
        if (!next)
            break; // unusable Location: the guest gets the 3xx answer itself
        // the redirect answer's body is not wanted; its socket is dropped rather than drained
        transport_.reset();
        const std::string next_method = redirect_method(head_.status, method);
        if (next_method != method)
            payload.clear();
        method = next_method;
        LOG_INFO("HTTP client: {} redirect to {}", head_.status, next->str());
        url = *next;
    }
    final_url_ = url;
    method_ = method;
    sent_ = true;
    framing_ = body_framing(method == "HEAD", head_);
    if (!framing_.valid) {
        transport_.reset();
        return ERR_BAD_RESPONSE;
    }
    body_remaining_ = framing_.kind == Framing::Length ? framing_.length : 0;
    body_done_ = framing_.kind == Framing::None || (framing_.kind == Framing::Length && framing_.length == 0);
    if (body_done_)
        finish_body(connection);
    else
        try_hand_off();
    return 0;
}

uint32_t Request::exchange(Connection &connection, const Url &url, const std::string &method, const uint8_t *body, size_t body_size, TlsError &tls) {
    HeaderList headers;
    headers.emplace_back("Host", url.host_header());
    if (!find_header(config_.headers, "User-Agent") && !config_.user_agent.empty())
        headers.emplace_back("User-Agent", config_.user_agent);
    for (const auto &[key, value] : config_.headers) {
        if (iequals(key, "Host") || iequals(key, "Content-Length") || iequals(key, "Connection"))
            continue;
        headers.emplace_back(key, value);
    }
    const bool has_body = method == "POST" || method == "PUT" || body_size != 0;
    if (has_body) {
        const std::string *declared = find_header(config_.headers, "Content-Length");
        headers.emplace_back("Content-Length", declared ? *declared : std::to_string(body_size));
    }
    if (!connection.keep_alive() || config_.http10)
        headers.emplace_back("Connection", connection.keep_alive() ? "Keep-Alive" : "close");
    const std::string request_head = build_request_head(method, url.target, config_.http10, headers);

    // a reused socket may have been closed by the server between requests: one retry on a fresh one
    for (int attempt = 0; attempt < 2; attempt++) {
        bool reused = false;
        if (!transport_) {
            transport_ = connection.take_idle(url);
            reused = transport_ != nullptr;
        }
        if (!transport_) {
            if (const uint32_t res = open_transport(url, config_, aborted_, transport_, tls, last_errno_))
                return res;
        }
        uint32_t res = transport_->write_all(reinterpret_cast<const uint8_t *>(request_head.data()), request_head.size(), config_.timeouts.send_us, aborted_);
        if (res == 0 && has_body && body_size != 0)
            res = transport_->write_all(body, body_size, config_.timeouts.send_us, aborted_);
        if (res == 0)
            res = read_head();
        if (res == 0)
            return 0;
        last_errno_ = transport_->last_errno();
        transport_.reset();
        if (!reused || res == ERR_ABORTED || res == ERR_TOO_LARGE_RESPONSE_HEADER)
            return res;
    }
    return ERR_NETWORK;
}

uint32_t Request::read_head() {
    pending_.clear();
    std::vector<uint8_t> buffer(16 * 1024);
    while (true) {
        size_t length = head_length(pending_);
        while (length == 0) {
            if (pending_.size() > config_.header_max)
                return ERR_TOO_LARGE_RESPONSE_HEADER;
            const int32_t got = transport_->read_some(buffer.data(), buffer.size(), config_.timeouts.recv_us, aborted_);
            if (got < 0)
                return static_cast<uint32_t>(got);
            if (got == 0)
                return pending_.empty() ? ERR_NETWORK : ERR_BAD_RESPONSE;
            pending_.append(reinterpret_cast<const char *>(buffer.data()), static_cast<size_t>(got));
            length = head_length(pending_);
        }
        if (length > config_.header_max)
            return ERR_TOO_LARGE_RESPONSE_HEADER;
        if (!parse_response_head(std::string_view(pending_).substr(0, length), head_))
            return ERR_BAD_RESPONSE;
        raw_head_ = pending_.substr(0, length);
        pending_.erase(0, length);
        // interim answers (100 Continue, 103 Early Hints) are skipped
        if (head_.status >= 100 && head_.status < 200 && head_.status != 101)
            continue;
        chunked_ = ChunkedDecoder();
        return 0;
    }
}

void Request::try_hand_off() {
    host_ = download_host();
    if (!host_ || !config_.allow_hand_off || !should_hand_off(method_, head_, framing_))
        return;

    uint64_t first = 0;
    if (head_.status == 206) {
        const auto range = parse_content_range(*find_header(head_.headers, "Content-Range"));
        first = range->first;
    }
    const uint64_t total = *resource_size(head_, framing_);

    // name the download from the package header when the answer starts at byte 0 (the bytes read here stay
    // in `pending_` so a refused hand-off still streams them)
    DownloadRequest request;
    request.url = final_url_.str();
    request.headers = replay_headers(config_);
    request.total = total;
    if (first == 0) {
        constexpr size_t kLabelBytes = 64 * 1024;
        std::vector<uint8_t> buffer(16 * 1024);
        while (pending_.size() < std::min<uint64_t>(kLabelBytes, framing_.length)) {
            const int32_t got = transport_->read_some(buffer.data(), buffer.size(), config_.timeouts.recv_us, aborted_);
            if (got <= 0)
                break;
            pending_.append(reinterpret_cast<const char *>(buffer.data()), static_cast<size_t>(got));
        }
        if (const auto label = describe_package(reinterpret_cast<const uint8_t *>(pending_.data()), pending_.size())) {
            request.title = label->title;
            request.title_id = label->title_id;
            request.content_id = label->content_id;
        }
    }
    if (request.title.empty()) {
        const std::string &target = final_url_.target;
        const std::string path = target.substr(0, target.find('?'));
        request.title = path.substr(path.rfind('/') + 1);
    }

    const auto opened = host_->open(request);
    if (!opened) {
        LOG_WARN("HTTP client: the system downloader refused {}, streaming it", request.url);
        return;
    }
    download_id_ = opened->first;
    download_path_ = opened->second;
    download_offset_ = first;
    download_end_ = first + framing_.length;
    pending_.clear();
    transport_.reset();
    LOG_INFO("HTTP client: {} ({} bytes from {}) handed to the system downloader as #{} -> {}", request.url, framing_.length, first, download_id_, download_path_);
}

int32_t Request::read(Connection &connection, uint8_t *out, uint32_t size) {
    if (!sent_)
        return as_result(ERR_BEFORE_SEND);
    if (method_ == "HEAD")
        return as_result(ERR_READ_BY_HEAD_METHOD);
    if (aborted_.load())
        return as_result(ERR_ABORTED);
    if (size == 0)
        return 0;
    if (download_id_ >= 0)
        return read_download(out, size);
    return read_socket(connection, out, size);
}

int32_t Request::read_socket(Connection &connection, uint8_t *out, uint32_t size) {
    if (body_done_)
        return 0;
    std::vector<uint8_t> buffer;
    while (true) {
        // decode what is already buffered
        if (!pending_.empty()) {
            const auto *in = reinterpret_cast<const uint8_t *>(pending_.data());
            size_t produced = 0;
            size_t consumed = 0;
            switch (framing_.kind) {
            case Framing::Chunked:
                consumed = chunked_.feed(in, pending_.size(), out, size, produced);
                if (chunked_.error()) {
                    transport_.reset();
                    return as_result(ERR_BAD_RESPONSE);
                }
                break;
            case Framing::Length:
                produced = consumed = static_cast<size_t>(std::min<uint64_t>({ body_remaining_, pending_.size(), size }));
                std::memcpy(out, in, produced);
                body_remaining_ -= produced;
                break;
            default:
                produced = consumed = std::min<size_t>(pending_.size(), size);
                std::memcpy(out, in, produced);
                break;
            }
            pending_.erase(0, consumed);
            if ((framing_.kind == Framing::Chunked && chunked_.done()) || (framing_.kind == Framing::Length && body_remaining_ == 0)) {
                body_done_ = true;
                finish_body(connection);
            }
            if (produced > 0 || body_done_)
                return static_cast<int32_t>(produced);
        }
        if (!transport_)
            return as_result(ERR_NETWORK);
        if (buffer.empty())
            buffer.resize(std::min<size_t>(std::max<size_t>(size, 16 * 1024), 256 * 1024));
        const int32_t got = transport_->read_some(buffer.data(), buffer.size(), config_.timeouts.recv_us, aborted_);
        if (got < 0) {
            last_errno_ = transport_->last_errno();
            transport_.reset();
            return got;
        }
        if (got == 0) {
            transport_.reset();
            if (framing_.kind == Framing::UntilClose) {
                body_done_ = true;
                return 0;
            }
            return as_result(ERR_NETWORK); // the server closed before the body ended
        }
        pending_.append(reinterpret_cast<const char *>(buffer.data()), static_cast<size_t>(got));
    }
}

int32_t Request::read_download(uint8_t *out, uint32_t size) {
    if (download_offset_ >= download_end_) {
        if (!download_consumed_) {
            download_consumed_ = true;
            if (download_file_) {
                fclose(static_cast<FILE *>(download_file_));
                download_file_ = nullptr;
            }
            host_->consumed(download_id_);
        }
        return 0;
    }
    uint64_t last_bytes = 0;
    auto last_progress = Clock::now();
    while (true) {
        if (aborted_.load())
            return as_result(ERR_ABORTED);
        const DownloadStatus status = host_->query(download_id_);
        if (status.status == DL_FAILED) {
            LOG_WARN("HTTP client: system download #{} failed (reason {})", download_id_, status.reason);
            return as_result(status.reason == -1 ? ERR_ABORTED : ERR_NETWORK);
        }
        if (status.bytes > download_offset_) {
            if (!download_file_) {
                download_file_ = fopen(download_path_.c_str(), "rb");
                if (!download_file_) {
                    LOG_ERROR("HTTP client: cannot open the downloaded file {}", download_path_);
                    return as_result(ERR_NETWORK);
                }
            }
            auto *file = static_cast<FILE *>(download_file_);
            const uint64_t available = std::min<uint64_t>(status.bytes, download_end_) - download_offset_;
            const size_t want = static_cast<size_t>(std::min<uint64_t>(available, size));
#ifdef _WIN32
            const bool seeked = _fseeki64(file, static_cast<int64_t>(download_offset_), SEEK_SET) == 0;
#else
            const bool seeked = fseeko(file, static_cast<off_t>(download_offset_), SEEK_SET) == 0;
#endif
            const size_t got = seeked ? fread(out, 1, want, file) : 0;
            if (got == 0) {
                LOG_ERROR("HTTP client: short read of {} at {}", download_path_, download_offset_);
                return as_result(ERR_NETWORK);
            }
            download_offset_ += got;
            return static_cast<int32_t>(got);
        }
        if (status.status == DL_SUCCESSFUL) {
            LOG_ERROR("HTTP client: system download #{} ended at {} bytes, the answer needs {}", download_id_, status.bytes, download_end_);
            return as_result(ERR_BAD_RESPONSE);
        }
        // nothing new yet: the firmware's receive timeout applies to a download that stopped moving
        if (status.bytes != last_bytes) {
            last_bytes = status.bytes;
            last_progress = Clock::now();
        } else if (Clock::now() - last_progress >= std::chrono::microseconds(config_.timeouts.recv_us)) {
            return as_result(ERR_TIMEOUT);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

void Request::finish_body(Connection &connection) {
    if (!transport_)
        return;
    const std::string *conn = find_header(head_.headers, "Connection");
    const bool server_keeps = head_.minor >= 1 ? !(conn && has_token(*conn, "close")) : (conn && has_token(*conn, "keep-alive"));
    if (server_keeps && !config_.http10 && pending_.empty() && connection.origin().host == final_url_.host && connection.origin().port == final_url_.port)
        connection.park(std::move(transport_));
    transport_.reset();
}

} // namespace ecv::http
