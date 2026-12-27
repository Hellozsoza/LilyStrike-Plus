package com.lilystrike.plus

import android.util.Base64
import android.webkit.JavascriptInterface
import android.webkit.WebView
import org.json.JSONObject

class WebAppBridge(
    private val bleManager: BleManager,
    private val webViewProvider: () -> WebView
) {
    @JavascriptInterface
    fun isBleReady(): Boolean = bleManager.isReady

    @JavascriptInterface
    fun rpc(msgId: Int, jsonRequest: String): Boolean {
        return bleManager.sendRpcJson(msgId, jsonRequest)
    }

    @JavascriptInterface
    fun sendFastHid(base64Packet: String): Boolean {
        return try {
            val bytes = Base64.decode(base64Packet, Base64.DEFAULT)
            bleManager.sendFastHid(bytes)
        } catch (_: Exception) {
            false
        }
    }

    fun deliverRpcResponse(jsonText: String) {
        val quoted = JSONObject.quote(jsonText)
        webViewProvider().post {
            webViewProvider().evaluateJavascript(
                "window.__lilyBleOnResp && window.__lilyBleOnResp($quoted);",
                null
            )
        }
    }

    fun deliverLiveEvent(jsonText: String) {
        val quoted = JSONObject.quote(jsonText)
        webViewProvider().post {
            webViewProvider().evaluateJavascript(
                "window.__lilyBleOnEvt && window.__lilyBleOnEvt($quoted);",
                null
            )
        }
    }
}
