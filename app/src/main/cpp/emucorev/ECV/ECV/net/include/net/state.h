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

#pragma once

#include <net/epoll.h>
#include <net/netctl_model.h>
#include <net/socket.h>
#include <net/types.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

typedef std::map<int, SocketPtr> NetSockets;
typedef std::map<int, EpollPtr> NetEpolls;

struct NetState {
    bool inited = false;
    int next_id = 0;
    NetSockets socks;
    int next_epoll_id = 0;
    NetEpolls epolls;
    int resolver_id = 0;
    int init_memory_size = 0; // SceNetInitParam::size, reported by sceNetGetStatisticsInfo
    int current_addr_index = 0;
    uint32_t broadcastAddr = 0xFFFFFFFF;
    uint32_t netAddr = 0xFFFFFFFF;

    void abort_all();
    void deinit();
};

struct NetCtlState {
    // init state, Inet/ad hoc handler tables and the ad hoc events still to deliver
    netctl::Model model;
    std::vector<SceNetCtlAdhocPeerInfo> adhocPeers;
    std::thread adhocThread;
    std::atomic<bool> adhocCondVarReady = false;
    std::condition_variable adhocCondVar;
    SceNetCtlState adhocState = SCE_NET_CTL_STATE_DISCONNECTED;
    std::atomic<bool> adhocThreadRun = false;
    std::mutex mutex;

    void deinit() {
        {
            const std::lock_guard<std::mutex> lock(mutex);
            adhocThreadRun = false;
            adhocCondVarReady = false;
        }
        adhocCondVar.notify_all();
        if (adhocThread.joinable())
            adhocThread.join();

        model.term();
        adhocPeers.clear();
        adhocState = SCE_NET_CTL_STATE_DISCONNECTED;
    }

    ~NetCtlState() {
        deinit();
    }
};
