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

#include <../SceAppUtil/SceAppUtil.h>
#include <../SceNet/SceNet.h>
#include <../SceNpManager/SceNpManager.h>

#include <module/module.h>
#include <modules/saved_services.h>

#include <dialog/state.h>
#include <kernel/state.h>
#include <net/host_network.h>
#include <net/state.h>
#include <net/types.h>
#include <packages/sfo.h>
#include <rtc/rtc.h>
#include <util/lock_and_find.h>
#include <util/net_utils.h>

#include <util/tracy.h>

#include <algorithm>
#include <cstring>

TRACY_MODULE_NAME(SceNetCtl);

#define SCE_NETCTL_INFO_SSID_LEN_MAX 32
#define SCE_NETCTL_INFO_CONFIG_NAME_LEN_MAX 64

enum {
    SCE_NET_CTL_ERROR_NOT_INITIALIZED = 0x80412101,
    SCE_NET_CTL_ERROR_NOT_TERMINATED = 0x80412102,
    SCE_NET_CTL_ERROR_CALLBACK_MAX = 0x80412103,
    SCE_NET_CTL_ERROR_ID_NOT_FOUND = 0x80412104,
    SCE_NET_CTL_ERROR_INVALID_ID = 0x80412105,
    SCE_NET_CTL_ERROR_INVALID_CODE = 0x80412106,
    SCE_NET_CTL_ERROR_INVALID_ADDR = 0x80412107,
    SCE_NET_CTL_ERROR_NOT_CONNECTED = 0x80412108,
    SCE_NET_CTL_ERROR_NOT_AVAIL = 0x80412109,
    SCE_NET_CTL_ERROR_AUTO_CONNECT_DISABLED = 0x8041210a,
    SCE_NET_CTL_ERROR_AUTO_CONNECT_FAILED = 0x8041210b,
    SCE_NET_CTL_ERROR_NO_SUITABLE_SETTING_FOR_AUTO_CONNECT = 0x8041210c,
    SCE_NET_CTL_ERROR_DISCONNECTED_FOR_ADHOC_USE = 0x8041210d,
    SCE_NET_CTL_ERROR_DISCONNECT_REQ = 0x8041210e,
    SCE_NET_CTL_ERROR_INVALID_TYPE = 0x8041210f,
    SCE_NET_CTL_ERROR_AUTO_DISCONNECT = 0x80412110,
    SCE_NET_CTL_ERROR_INVALID_SIZE = 0x80412111,
    SCE_NET_CTL_ERROR_FLIGHT_MODE_ENABLED = 0x80412112,
    SCE_NET_CTL_ERROR_WIFI_DISABLED = 0x80412113,
    SCE_NET_CTL_ERROR_WIFI_IN_ADHOC_USE = 0x80412114,
    SCE_NET_CTL_ERROR_ETHERNET_PLUGOUT = 0x80412115,
    SCE_NET_CTL_ERROR_WIFI_DEAUTHED = 0x80412116,
    SCE_NET_CTL_ERROR_WIFI_BEACON_LOST = 0x80412117,
    SCE_NET_CTL_ERROR_DISCONNECTED_FOR_SUSPEND = 0x80412118,
    SCE_NET_CTL_ERROR_COMMUNICATION_ID_NOT_EXIST = 0x80412119,
    SCE_NET_CTL_ERROR_ADHOC_ALREADY_CONNECTED = 0x8041211a,
    SCE_NET_CTL_ERROR_DHCP_TIMEOUT = 0x8041211b,
    SCE_NET_CTL_ERROR_PPPOE_TIMEOUT = 0x8041211c,
    SCE_NET_CTL_ERROR_INSUFFICIENT_MEMORY = 0x8041211d,
    SCE_NET_CTL_ERROR_PSP_ADHOC_JOIN_TIMEOUT = 0x8041211e,
    SCE_NET_CTL_ERROR_UNKNOWN_DEVICE = 0x80412188
};

enum SceNetCtlInfoType {
    SCE_NETCTL_INFO_GET_CNF_NAME = 1,
    SCE_NETCTL_INFO_GET_DEVICE,
    SCE_NETCTL_INFO_GET_ETHER_ADDR,
    SCE_NETCTL_INFO_GET_MTU,
    SCE_NETCTL_INFO_GET_LINK,
    SCE_NETCTL_INFO_GET_BSSID,
    SCE_NETCTL_INFO_GET_SSID,
    SCE_NETCTL_INFO_GET_WIFI_SECURITY,
    SCE_NETCTL_INFO_GET_RSSI_DBM,
    SCE_NETCTL_INFO_GET_RSSI_PERCENTAGE,
    SCE_NETCTL_INFO_GET_CHANNEL,
    SCE_NETCTL_INFO_GET_IP_CONFIG,
    SCE_NETCTL_INFO_GET_DHCP_HOSTNAME,
    SCE_NETCTL_INFO_GET_PPPOE_AUTH_NAME,
    SCE_NETCTL_INFO_GET_IP_ADDRESS,
    SCE_NETCTL_INFO_GET_NETMASK,
    SCE_NETCTL_INFO_GET_DEFAULT_ROUTE,
    SCE_NETCTL_INFO_GET_PRIMARY_DNS,
    SCE_NETCTL_INFO_GET_SECONDARY_DNS,
    SCE_NETCTL_INFO_GET_HTTP_PROXY_CONFIG,
    SCE_NETCTL_INFO_GET_HTTP_PROXY_SERVER,
    SCE_NETCTL_INFO_GET_HTTP_PROXY_PORT,
};

typedef union SceNetCtlInfo {
    char cnf_name[SCE_NETCTL_INFO_CONFIG_NAME_LEN_MAX + 1];
    unsigned int device;
    SceNetEtherAddr ether_addr;
    unsigned int mtu;
    unsigned int link;
    SceNetEtherAddr bssid;
    char ssid[SCE_NETCTL_INFO_SSID_LEN_MAX + 1];
    unsigned int wifi_security;
    unsigned int rssi_dbm;
    unsigned int rssi_percentage;
    unsigned int channel;
    unsigned int ip_config;
    char dhcp_hostname[256];
    char pppoe_auth_name[128];
    char ip_address[16];
    char netmask[16];
    char default_route[16];
    char primary_dns[16];
    char secondary_dns[16];
    unsigned int http_proxy_config;
    char http_proxy_server[256];
    unsigned int http_proxy_port;
} SceNetCtlInfo;

// The Inet state follows the host's default network (and the network features switch of the emulator).
static host_network::Info sync_inet(EmuEnvState &emuenv) {
    host_network::Info info = host_network::snapshot();
    info.connected = info.connected && emuenv.cfg.http_enable;
    const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    emuenv.netctl.model.set_inet_connected(info.connected);
    return info;
}

static void copy_info_string(char *dst, size_t size, const std::string &value) {
    const size_t n = std::min(size - 1, value.size());
    std::memcpy(dst, value.data(), n);
    dst[n] = '\0';
}

struct SceNetCtlNatInfo {
    SceSize size;
    int stun_status;
    int nat_type;
    SceNetInAddr mapped_addr;
};

struct SceNetCtlIfStat {
    SceSize size;
    SceUInt32 totalSec;
    SceUInt64 txBytes;
    SceUInt64 rxBytes;
    SceRtcTick resetTick;
    SceUInt32 reserved[8];
};

static void adhoc_thread(EmuEnvState &emuenv, int thread_id) {
    LOG_INFO("Adhoc thread started");
    constexpr uint16_t AUTH_RECV_VPORT = 0x8235;
    constexpr uint16_t AUTH_SEND_VPORT = 0x8236;

    const auto handle_error_and_disconnect = [&](int recv_id, int send_id = 0) {
        // Close the sockets if they are valid
        if (recv_id > 0)
            CALL_EXPORT(sceNetSocketClose, recv_id);
        if (send_id > 0)
            CALL_EXPORT(sceNetSocketClose, send_id);

        {
            // Set the adhoc state and event to disconnected and notify the condition variable
            std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
            emuenv.netctl.adhocState = SCE_NET_CTL_STATE_DISCONNECTED;
            emuenv.netctl.model.post_adhoc_event(SCE_NET_CTL_EVENT_TYPE_DISCONNECTED);
            emuenv.netctl.adhocCondVarReady = false;
            emuenv.netctl.adhocCondVar.notify_all();
        }

        {
            // Set the common dialog status to finished with user canceled result
            std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
            if (emuenv.common_dialog.type == NETCHECK_DIALOG && emuenv.common_dialog.status == SCE_COMMON_DIALOG_STATUS_RUNNING) {
                emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
                emuenv.common_dialog.result = SCE_COMMON_DIALOG_RESULT_USER_CANCELED;
            }
        }

        LOG_ERROR("Adhoc thread: error occurred, closing sockets");
    };

    while (emuenv.netctl.adhocThreadRun.load()) {
        {
            std::unique_lock<std::mutex> lock(emuenv.netctl.mutex);
            emuenv.netctl.adhocCondVar.wait(lock, [&emuenv] {
                return emuenv.netctl.adhocCondVarReady || !emuenv.netctl.adhocThreadRun;
            });
            if (!emuenv.netctl.adhocThreadRun)
                break;
        }

        LOG_INFO("Adhoc thread: starting network loop");

        const SceNetSockaddrIn recvBind{
            .sin_len = sizeof(SceNetSockaddrIn),
            .sin_family = AF_INET,
            .sin_port = htons(SCE_NET_ADHOC_PORT),
            .sin_addr{ .s_addr = htonl(INADDR_ANY) },
            .sin_vport = htons(AUTH_RECV_VPORT),
        };

        const auto recv_id = CALL_EXPORT(sceNetSocket, "SceNetAdhocAuthRecv", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM_P2P, SCE_NET_IPPROTO_IP);
        if (recv_id < 0) {
            LOG_ERROR("Failed to create adhoc recv socket: {}", log_hex(recv_id));
            handle_error_and_disconnect(recv_id);
            continue;
        }

        constexpr uint32_t timeout = 100000;
        int32_t res;
        if ((res = CALL_EXPORT(sceNetSetsockopt, recv_id, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &timeout, sizeof(timeout))) < 0) {
            LOG_ERROR("Failed to set recv timeout on adhoc socket: {}", log_hex(res));
            handle_error_and_disconnect(recv_id);
            continue;
        }

        if ((res = CALL_EXPORT(sceNetBind, recv_id, (SceNetSockaddr *)&recvBind, sizeof(recvBind))) < 0) {
            LOG_ERROR("Failed to bind adhoc recv socket: {}", log_hex(res));
            handle_error_and_disconnect(recv_id);
            continue;
        }

        const auto send_id = CALL_EXPORT(sceNetSocket, "SceNetAdhocAuthSend", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM_P2P, SceNetProtocol(0));
        if (send_id < 0) {
            LOG_ERROR("Failed to create adhoc send socket: {}", log_hex(send_id));
            handle_error_and_disconnect(recv_id, send_id);
            continue;
        }

        const auto val = 1;
        if ((res = CALL_EXPORT(sceNetSetsockopt, send_id, SCE_NET_SOL_SOCKET, SCE_NET_SO_BROADCAST, &val, sizeof(val))) < 0) {
            LOG_ERROR("Failed to set broadcast option on adhoc send socket: {}", log_hex(res));
            handle_error_and_disconnect(recv_id, send_id);
            continue;
        }

        SceNetSockaddrIn sendBind{
            .sin_len = sizeof(SceNetSockaddrIn),
            .sin_family = SCE_NET_AF_INET,
            .sin_port = htons(SCE_NET_ADHOC_PORT),
            .sin_addr{ .s_addr = htonl(INADDR_ANY) },
            .sin_vport = htons(AUTH_SEND_VPORT),
        };

        if ((res = CALL_EXPORT(sceNetBind, send_id, (SceNetSockaddr *)&sendBind, sizeof(sendBind))) < 0) {
            LOG_ERROR("Failed to bind adhoc send socket: {}", log_hex(res));
            handle_error_and_disconnect(recv_id, send_id);
            continue;
        }

        const auto snd_sock = lock_and_find(send_id, emuenv.net.socks, emuenv.netctl.mutex);
        if (!snd_sock) {
            LOG_ERROR("Failed to find send socket with ID {} in the list", send_id);
            handle_error_and_disconnect(recv_id, send_id);
            continue;
        }

        const auto rcv_sock = lock_and_find(recv_id, emuenv.net.socks, emuenv.netctl.mutex);
        if (!rcv_sock) {
            LOG_ERROR("Failed to find recv socket with ID {} in the list", recv_id);
            handle_error_and_disconnect(recv_id, send_id);
            continue;
        }

        if (emuenv.cfg.adhoc_addr != emuenv.net.current_addr_index) {
            // If address has changed, reinitialize the network address and broadcast address
            std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
            net_utils::init_address(emuenv.cfg.adhoc_addr, emuenv.net.netAddr, emuenv.net.broadcastAddr);
            emuenv.net.current_addr_index = emuenv.cfg.adhoc_addr;
        }

        const SceNetSockaddrIn to{
            .sin_len = sizeof(SceNetSockaddrIn),
            .sin_family = AF_INET,
            .sin_port = htons(SCE_NET_ADHOC_PORT),
            .sin_addr{ .s_addr = emuenv.net.broadcastAddr },
            .sin_vport = htons(AUTH_RECV_VPORT),
        };

        // Retrieve the app version from the SFO file
        std::string app_ver_string;
        int32_t app_ver = 0x00010000; // Default version 1.00
        if (sfo::get_data_by_key(app_ver_string, emuenv.sfo_handle, "APP_VER")) {
            // Parse version string like "1.05" to uint32_t as 0x00010005
            unsigned major = 0, minor = 0;
            if (sscanf(app_ver_string.c_str(), "%u.%u", &major, &minor) == 2)
                app_ver = (major << 16) | minor;
        }

        SceNetCtlAdhocPeerInfo selfInfo{
            .addr = { .s_addr = emuenv.net.netAddr },
            .lastRecv = 0,
            .appVer = app_ver,
            .isValidNpId = 1,
        };

        std::vector<int8_t> username(SCE_SYSTEM_PARAM_USERNAME_MAXSIZE);
        CALL_EXPORT(sceAppUtilSystemParamGetString, SCE_SYSTEM_PARAM_ID_USER_NAME, username.data(), sizeof(selfInfo.username));
        CALL_EXPORT(sceNpManagerGetNpId, &selfInfo.npId);
        std::strncpy(selfInfo.username, reinterpret_cast<const char *>(username.data()), sizeof(selfInfo.username) - 1);
        selfInfo.username[sizeof(selfInfo.username) - 1] = '\0';

        {
            // Notify the common dialog that the adhoc connection is established
            std::lock_guard<std::recursive_mutex> lock(emuenv.common_dialog.mutex);
            if (emuenv.common_dialog.type == NETCHECK_DIALOG && emuenv.common_dialog.status == SCE_COMMON_DIALOG_STATUS_RUNNING) {
                emuenv.common_dialog.status = SCE_COMMON_DIALOG_STATUS_FINISHED;
                emuenv.common_dialog.result = SCE_COMMON_DIALOG_RESULT_OK;
            }
        }

        {
            // Set the adhoc event and state to indicate that the connection is established
            std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
            emuenv.netctl.adhocState = SCE_NET_CTL_STATE_IPOBTAINED;
            emuenv.netctl.model.post_adhoc_event(SCE_NET_CTL_EVENT_TYPE_IPOBTAINED);
        }

        // Timeout for peer inactivity set to 5 seconds, expressed in microseconds
        constexpr uint64_t TIMEOUT_USEC = 5'000'000;

        // Interval for sending our peer info to the network set to 1 second, expressed in microseconds
        constexpr uint64_t SEND_INTERVAL_USEC = 1'000'000;

        uint64_t lastSendTicks = rtc_get_ticks(emuenv.kernel.base_tick.tick) - emuenv.kernel.process_clock_pause.raw_start() - SEND_INTERVAL_USEC;
        while (emuenv.netctl.adhocCondVarReady.load()) {
            const uint64_t currentTicks = rtc_get_ticks(emuenv.kernel.base_tick.tick) - emuenv.kernel.process_clock_pause.raw_start();
            emuenv.netctl.adhocPeers.erase(
                std::remove_if(
                    emuenv.netctl.adhocPeers.begin(),
                    emuenv.netctl.adhocPeers.end(),
                    [&](const SceNetCtlAdhocPeerInfo &peer) {
                        return currentTicks - peer.lastRecv > TIMEOUT_USEC;
                    }),
                emuenv.netctl.adhocPeers.end());

            // Send the self info to other peers every 1 second
            if ((currentTicks - lastSendTicks) >= SEND_INTERVAL_USEC) {
                snd_sock->send_packet(&selfInfo, sizeof(selfInfo), 0, (SceNetSockaddr *)&to, sizeof(to));
                lastSendTicks = currentTicks;
            }

            // Wait for incoming packets
            SceNetSockaddrIn fromAddr{};
            auto fromlen = uint32_t(sizeof(fromAddr));
            SceNetCtlAdhocPeerInfo peerInfo{};
            const auto res = rcv_sock->recv_packet(&peerInfo, sizeof(SceNetCtlAdhocPeerInfo), 0, (SceNetSockaddr *)&fromAddr, &fromlen);
            if ((res > 0) && (res == sizeof(SceNetCtlAdhocPeerInfo)) && (fromAddr.sin_addr.s_addr != emuenv.net.netAddr)) {
                auto peerIt = std::find_if(
                    emuenv.netctl.adhocPeers.begin(),
                    emuenv.netctl.adhocPeers.end(),
                    [&](const SceNetCtlAdhocPeerInfo &peer) {
                        return peer.addr.s_addr == fromAddr.sin_addr.s_addr;
                    });

                if (peerIt != emuenv.netctl.adhocPeers.end()) {
                    // If the peer is already in the list, update its lastRecv time
                    peerIt->lastRecv = currentTicks;
                } else {
                    // Add the peer info to the list if the packet is a valid peer info packet
                    peerInfo.lastRecv = currentTicks;
                    emuenv.netctl.adhocPeers.push_back(peerInfo);
                }
            }
        }

        // Close the sockets when the loop ends
        CALL_EXPORT(sceNetSocketClose, recv_id);
        CALL_EXPORT(sceNetSocketClose, send_id);

        {
            // Notify the event and update the adhoc state
            std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
            emuenv.netctl.adhocState = SCE_NET_CTL_STATE_DISCONNECTED;
            emuenv.netctl.model.post_adhoc_event(SCE_NET_CTL_EVENT_TYPE_DISCONNECT_REQ_FINISHED);
        }

        LOG_INFO("Adhoc thread: stopping network loop");
    }

    LOG_INFO("Adhoc thread stopped");
}

EXPORT(int, sceNetCtlAdhocDisconnect) {
    TRACY_FUNC(sceNetCtlAdhocDisconnect);
    if (!emuenv.netctl.model.inited())
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);

    const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    emuenv.netctl.adhocPeers.clear();
    emuenv.netctl.adhocCondVarReady = false;
    emuenv.netctl.adhocCondVar.notify_all();

    return STUBBED("Stub");
}

EXPORT(int, sceNetCtlAdhocGetInAddr, SceNetInAddr *inaddr) {
    TRACY_FUNC(sceNetCtlAdhocGetInAddr, inaddr);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    if (!inaddr)
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);

    inaddr->s_addr = emuenv.net.netAddr;

    return 0;
}

EXPORT(int, sceNetCtlAdhocGetPeerList, SceSize *peerInfoNum, SceNetCtlAdhocPeerInfo *peerInfo) {
    TRACY_FUNC(sceNetCtlAdhocGetPeerList, peerInfoNum, peerInfo);
    if (!emuenv.netctl.model.inited())
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);

    if (!peerInfoNum)
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);

    std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    // with an array the number says how much room it has; without one it is asked how many there are
    SceSize count = static_cast<SceSize>(emuenv.netctl.adhocPeers.size());
    if (peerInfo) {
        count = std::min(count, *peerInfoNum);
        memcpy(peerInfo, emuenv.netctl.adhocPeers.data(), count * sizeof(*peerInfo));
    }

    *peerInfoNum = count;

    return 0;
}

EXPORT(int, sceNetCtlAdhocGetResult, int eventType, int *errorCode) {
    TRACY_FUNC(sceNetCtlAdhocGetResult, eventType, errorCode);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    if (!errorCode) {
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);
    }

    *errorCode = 0;
    return 0;
}

EXPORT(int, sceNetCtlAdhocGetState, int *state) {
    TRACY_FUNC(sceNetCtlAdhocGetState, state);
    if (!emuenv.netctl.model.inited())
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);

    if (!state)
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);

    *state = emuenv.netctl.adhocState;
    return 0;
}

EXPORT(int, sceNetCtlAdhocRegisterCallback, Ptr<void> func, Ptr<void> arg, int *cid) {
    TRACY_FUNC(sceNetCtlAdhocRegisterCallback, func, arg, cid);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    if (!func || !cid) {
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);
    }

    const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    const uint32_t res = emuenv.netctl.model.adhoc.add(func.address(), arg.address(), *cid);
    if (res != 0)
        return RET_ERROR(res);
    return 0;
}

EXPORT(int, sceNetCtlAdhocUnregisterCallback, int cid) {
    TRACY_FUNC(sceNetCtlAdhocUnregisterCallback, cid);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    const uint32_t res = emuenv.netctl.model.adhoc.remove(cid);
    if (res != 0)
        return RET_ERROR(res);
    return 0;
}

EXPORT(int, sceNetCtlCheckCallback) {
    TRACY_FUNC(sceNetCtlCheckCallback);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    sync_inet(emuenv);
    std::vector<netctl::Invocation> calls;
    {
        const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
        calls = emuenv.netctl.model.check_callback();
    }
    if (!calls.empty()) {
        const ThreadStatePtr thread = emuenv.kernel.get_thread(thread_id);
        for (const netctl::Invocation &call : calls)
            thread->run_callback(call.pc, { static_cast<uint32_t>(call.event), call.arg });
    }
    return 0;
}

EXPORT(int, sceNetCtlGetIfStat, int device, SceNetCtlIfStat *ifstat) {
    TRACY_FUNC(sceNetCtlGetIfStat, device, ifstat);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    if (!ifstat) {
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);
    }

    if (ifstat->size != sizeof(SceNetCtlIfStat)) {
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_SIZE);
    }

    return UNIMPLEMENTED();
}

EXPORT(int, sceNetCtlGetNatInfo, SceNetCtlNatInfo *natinfo) {
    TRACY_FUNC(sceNetCtlGetNatInfo, natinfo);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    if (!natinfo) {
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);
    }

    if (natinfo->size != sizeof(SceNetCtlNatInfo))
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_SIZE);
    // What a console behind a home router answers
    natinfo->stun_status = 2;
    natinfo->nat_type = 2;
    natinfo->mapped_addr = {};
    return 0;
}

EXPORT(int, sceNetCtlGetPhoneMaxDownloadableSize, SceInt64 *maxDownloadableSize) {
    TRACY_FUNC(sceNetCtlGetPhoneMaxDownloadableSize, maxDownloadableSize);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    if (!maxDownloadableSize) {
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);
    }

    *maxDownloadableSize = 0x7fffffffffffffffLL; // Unlimited
    return STUBBED("maxDownloadableSize = Unlimited");
}

EXPORT(int, sceNetCtlInetGetInfo, int code, SceNetCtlInfo *info) {
    TRACY_FUNC(sceNetCtlInetGetInfo, code, info);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    if (!info) {
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);
    }

    const host_network::Info net = sync_inet(emuenv);
    uint32_t res;
    {
        const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
        res = emuenv.netctl.model.inet_get_info(code);
    }
    if (res != 0)
        return RET_ERROR(res);

    // Facts of the host connection where Android tells them; the radio details the host does not expose
    // (BSSID, security, signal, channel) are provisional fixed answers of a good Wi-Fi link.
    std::memset(info, 0, sizeof(*info));
    switch (code) {
    case SCE_NETCTL_INFO_GET_CNF_NAME: copy_info_string(info->cnf_name, sizeof(info->cnf_name), net.ssid); break;
    case SCE_NETCTL_INFO_GET_DEVICE: info->device = 0; break; // SCE_NET_CTL_DEVICE_WIRELESS
    case SCE_NETCTL_INFO_GET_ETHER_ADDR: break;
    case SCE_NETCTL_INFO_GET_MTU: info->mtu = 1500; break;
    case SCE_NETCTL_INFO_GET_LINK: info->link = 1; break; // SCE_NET_CTL_LINK_CONNECTED
    case SCE_NETCTL_INFO_GET_BSSID: break;
    case SCE_NETCTL_INFO_GET_SSID: copy_info_string(info->ssid, sizeof(info->ssid), net.ssid); break;
    case SCE_NETCTL_INFO_GET_WIFI_SECURITY: info->wifi_security = 4; break; // provisional: WPA2-PSK
    case SCE_NETCTL_INFO_GET_RSSI_DBM: info->rssi_dbm = 50; break; // provisional
    case SCE_NETCTL_INFO_GET_RSSI_PERCENTAGE: info->rssi_percentage = 100; break; // provisional
    case SCE_NETCTL_INFO_GET_CHANNEL: info->channel = 1; break; // provisional
    case SCE_NETCTL_INFO_GET_IP_CONFIG: info->ip_config = 0; break; // SCE_NET_CTL_IP_DHCP
    case SCE_NETCTL_INFO_GET_DHCP_HOSTNAME: break;
    case SCE_NETCTL_INFO_GET_PPPOE_AUTH_NAME: break;
    case SCE_NETCTL_INFO_GET_IP_ADDRESS: copy_info_string(info->ip_address, sizeof(info->ip_address), net.ipv4); break;
    case SCE_NETCTL_INFO_GET_NETMASK: copy_info_string(info->netmask, sizeof(info->netmask), net.netmask); break;
    case SCE_NETCTL_INFO_GET_DEFAULT_ROUTE: copy_info_string(info->default_route, sizeof(info->default_route), net.gateway); break;
    case SCE_NETCTL_INFO_GET_PRIMARY_DNS: copy_info_string(info->primary_dns, sizeof(info->primary_dns), net.dns1); break;
    case SCE_NETCTL_INFO_GET_SECONDARY_DNS: copy_info_string(info->secondary_dns, sizeof(info->secondary_dns), net.dns2); break;
    case SCE_NETCTL_INFO_GET_HTTP_PROXY_CONFIG: info->http_proxy_config = 0; break; // SCE_NET_CTL_HTTP_PROXY_OFF
    default: break;
    }
    return 0;
}

EXPORT(int, sceNetCtlInetGetResult, int eventType, int *errorCode) {
    TRACY_FUNC(sceNetCtlInetGetResult, eventType, errorCode);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    if (!errorCode) {
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);
    }

    *errorCode = 0;
    return 0;
}

EXPORT(int, sceNetCtlInetGetState, int *state) {
    TRACY_FUNC(sceNetCtlInetGetState, state);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    if (!state) {
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);
    }

    sync_inet(emuenv);
    const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    *state = emuenv.netctl.model.inet_state();
    return 0;
}

EXPORT(int, sceNetCtlInetRegisterCallback, Ptr<void> func, Ptr<void> arg, int *cid) {
    TRACY_FUNC(sceNetCtlInetRegisterCallback, func, arg, cid);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    if (!func || !cid) {
        return RET_ERROR(SCE_NET_CTL_ERROR_INVALID_ADDR);
    }

    const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    const uint32_t res = emuenv.netctl.model.inet.add(func.address(), arg.address(), *cid);
    if (res != 0)
        return RET_ERROR(res);
    return 0;
}

EXPORT(int, sceNetCtlInetUnregisterCallback, int cid) {
    TRACY_FUNC(sceNetCtlInetUnregisterCallback, cid);
    if (!emuenv.netctl.model.inited()) {
        return RET_ERROR(SCE_NET_CTL_ERROR_NOT_INITIALIZED);
    }

    const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    const uint32_t res = emuenv.netctl.model.inet.remove(cid);
    if (res != 0)
        return RET_ERROR(res);
    return 0;
}

static void start_adhoc_thread(EmuEnvState &emuenv, SceUID thread_id) {
    emuenv.netctl.adhocThreadRun = true;
    emuenv.netctl.adhocThread = std::thread(adhoc_thread, std::ref(emuenv), thread_id);
}

EXPORT(int, sceNetCtlInit) {
    TRACY_FUNC(sceNetCtlInit);
    sync_inet(emuenv); // the state at init needs no event
    const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    const uint32_t res = emuenv.netctl.model.init();
    if (res != 0)
        return RET_ERROR(res);

    start_adhoc_thread(emuenv, thread_id);
    return 0;
}

void saved_services::set_net_ctl(EmuEnvState &emuenv, const netctl::Model::Saved &saved) {
    emuenv.netctl.deinit(); // a connection of the running game is not one of the state
    sync_inet(emuenv);
    const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    emuenv.netctl.model.restore(saved);
    if (saved.inited)
        start_adhoc_thread(emuenv, emuenv.main_thread_id);
}

EXPORT(void, sceNetCtlTerm) {
    TRACY_FUNC(sceNetCtlTerm);
    {
        const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
        emuenv.netctl.adhocThreadRun = false;
        emuenv.netctl.adhocCondVarReady = false;
        emuenv.netctl.adhocCondVar.notify_all();
    }

    if (emuenv.netctl.adhocThread.joinable())
        emuenv.netctl.adhocThread.join();

    const std::lock_guard<std::mutex> lock(emuenv.netctl.mutex);
    emuenv.netctl.model.term();
    emuenv.netctl.adhocState = SCE_NET_CTL_STATE_DISCONNECTED;
    emuenv.netctl.adhocPeers.clear();
}
