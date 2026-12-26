// SPDX-FileCopyrightText: 2026 EmuCore Team
// EmuCoreV project
// Copyright (C) 2026 EmuCore Team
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

package com.sbro.emucorev.core.vita

import android.content.Context
import android.net.ConnectivityManager
import android.net.LinkProperties
import android.net.Network
import android.net.NetworkCapabilities
import android.util.Log
import java.net.Inet4Address

/** What the guest's SceNetCtl reports about the host network. */
internal data class HostNetworkState(
    val connected: Boolean,
    val ipv4: String = "",
    val netmask: String = "",
    val gateway: String = "",
    val dns1: String = "",
    val dns2: String = "",
    val wifi: Boolean = false,
    /** Always "": reading the SSID needs a location permission the app does not request. */
    val ssid: String = "",
) {
    companion object {
        val DISCONNECTED = HostNetworkState(connected = false)

        /** IPv4 prefix length -> dotted netmask ("24" -> "255.255.255.0"). */
        fun netmaskFor(prefixLength: Int): String {
            val prefix = prefixLength.coerceIn(0, 32)
            val mask = if (prefix == 0) 0L else (0xFFFFFFFFL shl (32 - prefix)) and 0xFFFFFFFFL
            return listOf(24, 16, 8, 0).joinToString(".") { ((mask shr it) and 0xFF).toString() }
        }

        fun from(linkProperties: LinkProperties?, capabilities: NetworkCapabilities?): HostNetworkState {
            if (linkProperties == null) return DISCONNECTED
            val address = linkProperties.linkAddresses.firstOrNull { it.address is Inet4Address }
            val gateway = linkProperties.routes.firstOrNull { it.isDefaultRoute && it.gateway is Inet4Address }
                ?.gateway?.hostAddress.orEmpty()
            val dns = linkProperties.dnsServers.filterIsInstance<Inet4Address>().mapNotNull { it.hostAddress }
            val wifi = capabilities != null && (
                capabilities.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) ||
                    capabilities.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
                )
            return HostNetworkState(
                connected = true,
                ipv4 = address?.address?.hostAddress.orEmpty(),
                netmask = address?.let { netmaskFor(it.prefixLength) }.orEmpty(),
                gateway = gateway,
                dns1 = dns.getOrElse(0) { "" },
                dns2 = dns.getOrElse(1) { "" },
                wifi = wifi,
            )
        }
    }
}

/**
 * Follows the default network and hands every change to [sink]; duplicates are dropped.
 * [start] pushes the current state synchronously before registering the callback.
 */
internal class HostNetworkMonitor(context: Context, private val sink: (HostNetworkState) -> Unit) {
    private val connectivity = context.applicationContext.getSystemService(ConnectivityManager::class.java)
    private var last: HostNetworkState? = null
    private var callback: ConnectivityManager.NetworkCallback? = null

    @Synchronized
    private fun push(state: HostNetworkState) {
        if (state == last) return
        last = state
        try {
            sink(state)
        } catch (error: Throwable) {
            Log.w(TAG, "network push failed", error)
        }
    }

    private fun stateOf(network: Network?, linkProperties: LinkProperties? = null): HostNetworkState {
        val manager = connectivity ?: return HostNetworkState.DISCONNECTED
        network ?: return HostNetworkState.DISCONNECTED
        return try {
            HostNetworkState.from(
                linkProperties ?: manager.getLinkProperties(network),
                manager.getNetworkCapabilities(network)
            )
        } catch (error: Throwable) {
            Log.w(TAG, "network state read failed", error)
            HostNetworkState.DISCONNECTED
        }
    }

    fun start() {
        val manager = connectivity ?: run { push(HostNetworkState.DISCONNECTED); return }
        push(stateOf(runCatching { manager.activeNetwork }.getOrNull()))
        val networkCallback = object : ConnectivityManager.NetworkCallback() {
            override fun onAvailable(network: Network) = push(stateOf(network))
            override fun onLinkPropertiesChanged(network: Network, linkProperties: LinkProperties) =
                push(stateOf(network, linkProperties))
            override fun onCapabilitiesChanged(network: Network, networkCapabilities: NetworkCapabilities) =
                push(stateOf(network))
            override fun onLost(network: Network) = push(HostNetworkState.DISCONNECTED)
        }
        try {
            manager.registerDefaultNetworkCallback(networkCallback)
            callback = networkCallback
        } catch (error: Throwable) {
            Log.w(TAG, "network callback registration failed", error)
        }
    }

    fun stop() {
        val registered = callback ?: return
        callback = null
        val _ = runCatching { connectivity?.unregisterNetworkCallback(registered) }
    }

    private companion object {
        const val TAG = "HostNetworkMonitor"
    }
}
