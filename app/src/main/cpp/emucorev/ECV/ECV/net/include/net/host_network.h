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

// The host's Internet connection as the emulated console sees it: the Vita's infrastructure (Wi-Fi access
// point) connection exists exactly while the host has a default network. On Android the app pushes every
// change of the default network (ConnectivityManager); other hosts are treated as always connected through
// the host stack.

#include <cstdint>
#include <string>

namespace host_network {

struct Info {
    bool connected = false;
    bool wifi = false; // Wi-Fi/Ethernet transport (else mobile data)
    std::string ipv4; // dotted, "" when the network has no IPv4 address
    std::string netmask;
    std::string gateway;
    std::string dns1;
    std::string dns2;
    std::string ssid;
    uint64_t generation = 0; // bumped on every change
};

Info snapshot();
void set(bool connected, bool wifi, const std::string &ipv4, const std::string &netmask, const std::string &gateway,
    const std::string &dns1, const std::string &dns2, const std::string &ssid);

} // namespace host_network
