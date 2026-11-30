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

#include <net/host_network.h>

#include <mutex>

namespace host_network {

namespace {

std::mutex g_mutex;

Info initial() {
    Info info;
#ifndef __ANDROID__
    // desktop hosts: the host stack is the connection
    info.connected = true;
    info.wifi = true;
#endif
    return info;
}

Info g_info = initial();

} // namespace

Info snapshot() {
    const std::lock_guard<std::mutex> lock(g_mutex);
    return g_info;
}

void set(bool connected, bool wifi, const std::string &ipv4, const std::string &netmask, const std::string &gateway,
    const std::string &dns1, const std::string &dns2, const std::string &ssid) {
    const std::lock_guard<std::mutex> lock(g_mutex);
    const bool changed = g_info.connected != connected || g_info.wifi != wifi || g_info.ipv4 != ipv4 || g_info.netmask != netmask
        || g_info.gateway != gateway || g_info.dns1 != dns1 || g_info.dns2 != dns2 || g_info.ssid != ssid;
    if (!changed)
        return;
    g_info.connected = connected;
    g_info.wifi = wifi;
    g_info.ipv4 = ipv4;
    g_info.netmask = netmask;
    g_info.gateway = gateway;
    g_info.dns1 = dns1;
    g_info.dns2 = dns2;
    g_info.ssid = ssid;
    g_info.generation++;
}

} // namespace host_network
