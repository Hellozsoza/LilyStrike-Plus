package com.lilystrike.plus

import android.content.Context
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.os.Handler
import android.os.Looper
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicBoolean

class LanDiscovery(
    context: Context,
    private val onServiceFound: (DiscoveredHost) -> Unit,
    private val onScanState: (Boolean) -> Unit
) {
    data class DiscoveredHost(
        val name: String,
        val host: String,
        val port: Int
    )

    private val nsdManager = context.getSystemService(Context.NSD_SERVICE) as NsdManager
    private val mainHandler = Handler(Looper.getMainLooper())
    private val discovering = AtomicBoolean(false)
    private val foundHosts = ConcurrentHashMap<String, DiscoveredHost>()
    private var discoveryListener: NsdManager.DiscoveryListener? = null

    private val stopRunnable = Runnable { stop() }

    fun start(durationMs: Long = 8_000L) {
        if (!discovering.compareAndSet(false, true)) return
        foundHosts.clear()
        mainHandler.post { onScanState(true) }

        val listener = object : NsdManager.DiscoveryListener {
            override fun onStartDiscoveryFailed(serviceType: String, errorCode: Int) {
                stop()
            }

            override fun onStopDiscoveryFailed(serviceType: String, errorCode: Int) {
                discovering.set(false)
                mainHandler.post { onScanState(false) }
            }

            override fun onDiscoveryStarted(serviceType: String) {}
            override fun onDiscoveryStopped(serviceType: String) {
                discovering.set(false)
                mainHandler.post { onScanState(false) }
            }

            override fun onServiceFound(serviceInfo: NsdServiceInfo) {
                @Suppress("DEPRECATION")
                nsdManager.resolveService(serviceInfo, object : NsdManager.ResolveListener {
                    override fun onResolveFailed(si: NsdServiceInfo, errorCode: Int) {}
                    override fun onServiceResolved(si: NsdServiceInfo) {
                        @Suppress("DEPRECATION")
                        val ip = si.host?.hostAddress ?: return
                        val host = DiscoveredHost(
                            name = si.serviceName.ifBlank { ip },
                            host = ip,
                            port = if (si.port > 0) si.port else 80
                        )
                        foundHosts["$ip:${host.port}"] = host
                        mainHandler.post { onServiceFound(host) }
                    }
                })
            }

            override fun onServiceLost(serviceInfo: NsdServiceInfo) {}
        }

        discoveryListener = listener
        try {
            nsdManager.discoverServices("_http._tcp.", NsdManager.PROTOCOL_DNS_SD, listener)
            mainHandler.removeCallbacks(stopRunnable)
            mainHandler.postDelayed(stopRunnable, durationMs)
        } catch (_: Exception) {
            discovering.set(false)
            mainHandler.post { onScanState(false) }
        }
    }

    fun stop() {
        mainHandler.removeCallbacks(stopRunnable)
        val listener = discoveryListener
        discoveryListener = null
        if (listener != null) {
            try {
                nsdManager.stopServiceDiscovery(listener)
            } catch (_: Exception) {}
        }
        discovering.set(false)
        mainHandler.post { onScanState(false) }
    }
}
