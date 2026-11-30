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

#include <http/state.h>

#include <openssl/ssl.h>

#ifdef _WIN32
#include <WinSock2.h>
#else
#include <sys/socket.h>
#include <unistd.h>
#endif

void HTTPState::shutdown_connections() {
    // session stop: every blocked send/read returns ERR_ABORTED within one abort slice
    const std::lock_guard<std::mutex> lock(mutex);
    for (auto &[id, req] : requests)
        req->request->abort();
    for (auto &[id, conn] : connections)
        conn.conn->close_idle();
}

void HTTPState::deinit() {
    {
        const std::lock_guard<std::mutex> lock(mutex);
        templates.clear();
        connections.clear();
        requests.clear();
        guestPointers.clear();
    }

    if (ssl_ctx) {
        SSL_CTX_free((SSL_CTX *)ssl_ctx);
        ssl_ctx = nullptr;
    }

    inited = false;
    sslInited = false;
    defaultResponseHeaderSize = SCE_HTTP_DEFAULT_RESPONSE_HEADER_MAX;
    defaultSslFlags = ecv::http::SSL_DEFAULT_FLAGS;
    next_id = 1;
}
