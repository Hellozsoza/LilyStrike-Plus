package com.lilystrike.plus

import android.Manifest
import android.annotation.SuppressLint
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.webkit.*
import android.widget.*
import androidx.activity.OnBackPressedCallback
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.ContextCompat
import androidx.webkit.WebViewAssetLoader
import java.io.ByteArrayInputStream
import java.nio.charset.StandardCharsets

class MainActivity : AppCompatActivity(), BleManager.Listener {

    private enum class Mode { NONE, BLE, LAN }

    private lateinit var statusDot: View
    private lateinit var tvConnStatus: TextView
    private lateinit var btnToggleConnect: TextView
    private lateinit var webView: WebView
    private lateinit var connectPanel: ScrollView

    private lateinit var tabBle: TextView
    private lateinit var tabLan: TextView
    private lateinit var sectionBle: LinearLayout
    private lateinit var sectionLan: LinearLayout

    private lateinit var btnBleScan: Button
    private lateinit var btnBleDisconnect: Button
    private lateinit var tvBleHint: TextView
    private lateinit var bleDeviceList: LinearLayout

    private lateinit var etLanHost: EditText
    private lateinit var btnLanConnect: Button
    private lateinit var btnPresetHotspot: Button
    private lateinit var btnPresetMdns: Button
    private lateinit var btnLanScan: Button
    private lateinit var tvLanHint: TextView
    private lateinit var lanDeviceList: LinearLayout

    private lateinit var bleManager: BleManager
    private lateinit var lanDiscovery: LanDiscovery
    private lateinit var webBridge: WebAppBridge
    private lateinit var assetLoader: WebViewAssetLoader

    private var activeMode: Mode = Mode.NONE
    private var currentLanUrl: String = ""
    private val bleRows = LinkedHashMap<String, View>()
    private val lanRows = LinkedHashMap<String, View>()

    private var fileUploadCallback: ValueCallback<Array<Uri>>? = null

    private val prefs by lazy { getSharedPreferences("lilystrike_prefs", Context.MODE_PRIVATE) }

    private val blePermLauncher = registerForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) { results ->
        val allGranted = results.values.all { it }
        if (allGranted) {
            beginBleScan()
        } else {
            tvBleHint.text = "Bluetooth permissions are required to scan and connect over BLE."
        }
    }

    private val fileChooserLauncher = registerForActivityResult(
        ActivityResultContracts.StartActivityForResult()
    ) { result ->
        val cb = fileUploadCallback
        fileUploadCallback = null
        if (cb == null) return@registerForActivityResult
        if (result.resultCode == RESULT_OK && result.data != null) {
            val data = result.data!!
            val uris = mutableListOf<Uri>()
            val clip = data.clipData
            if (clip != null) {
                for (i in 0 until clip.itemCount) {
                    clip.getItemAt(i).uri?.let { uris.add(it) }
                }
            } else {
                data.data?.let { uris.add(it) }
            }
            cb.onReceiveValue(if (uris.isNotEmpty()) uris.toTypedArray() else null)
        } else {
            cb.onReceiveValue(null)
        }
    }

    @SuppressLint("SetJavaScriptEnabled")
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.activity_main)

        bindViews()

        bleManager = BleManager(this, this)
        lanDiscovery = LanDiscovery(
            this,
            onServiceFound = { host -> addOrUpdateLanRow(host) },
            onScanState = { scanning ->
                btnLanScan.isEnabled = !scanning
                btnLanScan.text = if (scanning) "Scanning..." else "Scan LAN"
                if (scanning) {
                    tvLanHint.text = "Scanning local WiFi for _http._tcp devices..."
                } else if (lanRows.isEmpty()) {
                    tvLanHint.text = "No mDNS devices found. Enter the IP shown on the dongle screen or use Hotspot."
                }
            }
        )
        webBridge = WebAppBridge(bleManager) { webView }
        assetLoader = WebViewAssetLoader.Builder()
            .addPathHandler("/", WebViewAssetLoader.AssetsPathHandler(this))
            .build()

        setupWebView()
        setupUiActions()
        setupBackNavigation()

        val savedHost = prefs.getString("last_lan_host", "192.168.4.1") ?: "192.168.4.1"
        etLanHost.setText(savedHost)
        updateStatusDot(R.color.gb_fg_muted)
    }

    private fun bindViews() {
        statusDot = findViewById(R.id.statusDot)
        tvConnStatus = findViewById(R.id.tvConnStatus)
        btnToggleConnect = findViewById(R.id.btnToggleConnect)
        webView = findViewById(R.id.webView)
        connectPanel = findViewById(R.id.connectPanel)

        tabBle = findViewById(R.id.tabBle)
        tabLan = findViewById(R.id.tabLan)
        sectionBle = findViewById(R.id.sectionBle)
        sectionLan = findViewById(R.id.sectionLan)

        btnBleScan = findViewById(R.id.btnBleScan)
        btnBleDisconnect = findViewById(R.id.btnBleDisconnect)
        tvBleHint = findViewById(R.id.tvBleHint)
        bleDeviceList = findViewById(R.id.bleDeviceList)

        etLanHost = findViewById(R.id.etLanHost)
        btnLanConnect = findViewById(R.id.btnLanConnect)
        btnPresetHotspot = findViewById(R.id.btnPresetHotspot)
        btnPresetMdns = findViewById(R.id.btnPresetMdns)
        btnLanScan = findViewById(R.id.btnLanScan)
        tvLanHint = findViewById(R.id.tvLanHint)
        lanDeviceList = findViewById(R.id.lanDeviceList)
    }

    @SuppressLint("SetJavaScriptEnabled")
    private fun setupWebView() {
        CookieManager.getInstance().setAcceptCookie(true)
        CookieManager.getInstance().setAcceptThirdPartyCookies(webView, true)

        webView.settings.apply {
            javaScriptEnabled = true
            domStorageEnabled = true
            databaseEnabled = true
            allowFileAccess = true
            allowContentAccess = true
            mixedContentMode = WebSettings.MIXED_CONTENT_ALWAYS_ALLOW
            useWideViewPort = true
            loadWithOverviewMode = true
        }
        webView.setBackgroundColor(ContextCompat.getColor(this, R.color.gb_bg0))
        webView.addJavascriptInterface(webBridge, "LilyBle")

        webView.webViewClient = object : WebViewClient() {
            override fun shouldInterceptRequest(
                view: WebView,
                request: WebResourceRequest
            ): WebResourceResponse? {
                val uri = request.url ?: return null
                if (uri.host != "appassets.androidplatform.net") return null

                val path = uri.path ?: "/"
                // Serve bundled www assets and inject ble-bridge.js into HTML pages
                if (path == "/" || path == "/index.html" || path == "/login.html") {
                    val assetName = if (path == "/login.html") "www/login.html" else "www/index.html"
                    return try {
                        val rawHtml = assets.open(assetName).bufferedReader().use { it.readText() }
                        val injected = rawHtml.replaceFirst(
                            "<head>",
                            "<head><script src=\"/ble-bridge.js\"></script>"
                        )
                        WebResourceResponse(
                            "text/html",
                            "utf-8",
                            ByteArrayInputStream(injected.toByteArray(StandardCharsets.UTF_8))
                        )
                    } catch (_: Exception) {
                        null
                    }
                }
                val assetUri = Uri.parse("https://appassets.androidplatform.net/www$path")
                return assetLoader.shouldInterceptRequest(assetUri)
            }

            override fun onReceivedError(
                view: WebView,
                request: WebResourceRequest,
                error: WebResourceError
            ) {
                if (request.isForMainFrame && activeMode == Mode.LAN) {
                    tvConnStatus.text = "LAN unreachable (${error.description})"
                    updateStatusDot(R.color.gb_red)
                }
            }
        }

        webView.webChromeClient = object : WebChromeClient() {
            override fun onShowFileChooser(
                webView: WebView?,
                filePathCallback: ValueCallback<Array<Uri>>?,
                fileChooserParams: FileChooserParams?
            ): Boolean {
                fileUploadCallback?.onReceiveValue(null)
                fileUploadCallback = filePathCallback
                return try {
                    val intent = fileChooserParams?.createIntent() ?: Intent(Intent.ACTION_GET_CONTENT).apply {
                        addCategory(Intent.CATEGORY_OPENABLE)
                        type = "*/*"
                    }
                    fileChooserLauncher.launch(intent)
                    true
                } catch (_: Exception) {
                    fileUploadCallback = null
                    false
                }
            }
        }
    }

    private fun setupUiActions() {
        btnToggleConnect.setOnClickListener {
            if (connectPanel.visibility == View.VISIBLE && activeMode != Mode.NONE) {
                showWebUi()
            } else {
                showConnectPanel()
            }
        }

        tabBle.setOnClickListener { selectModeTab(isBle = true) }
        tabLan.setOnClickListener { selectModeTab(isBle = false) }

        btnBleScan.setOnClickListener { requestBlePermsAndScan() }
        btnBleDisconnect.setOnClickListener {
            bleManager.disconnect()
            if (activeMode == Mode.BLE) {
                activeMode = Mode.NONE
                showConnectPanel()
            }
        }

        btnLanConnect.setOnClickListener {
            val host = etLanHost.text.toString().trim()
            if (host.isEmpty()) {
                Toast.makeText(this, "Enter an IP address or hostname", Toast.LENGTH_SHORT).show()
                return@setOnClickListener
            }
            connectLan(host)
        }

        btnPresetHotspot.setOnClickListener {
            etLanHost.setText("192.168.4.1")
            connectLan("192.168.4.1")
        }

        btnPresetMdns.setOnClickListener {
            etLanHost.setText("lilystrike.local")
            connectLan("lilystrike.local")
        }

        btnLanScan.setOnClickListener {
            lanRows.clear()
            lanDeviceList.removeAllViews()
            lanDiscovery.start()
        }
    }

    private fun setupBackNavigation() {
        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                if (connectPanel.visibility == View.VISIBLE && activeMode != Mode.NONE) {
                    showWebUi()
                } else if (webView.visibility == View.VISIBLE && webView.canGoBack()) {
                    webView.goBack()
                } else {
                    isEnabled = false
                    onBackPressedDispatcher.onBackPressed()
                }
            }
        })
    }

    private fun selectModeTab(isBle: Boolean) {
        sectionBle.visibility = if (isBle) View.VISIBLE else View.GONE
        sectionLan.visibility = if (isBle) View.GONE else View.VISIBLE

        if (isBle) {
            tabBle.setBackgroundResource(R.drawable.bg_btn_primary)
            tabBle.setTextColor(ContextCompat.getColor(this, R.color.gb_bg0_hard))
            tabLan.background = null
            tabLan.setTextColor(ContextCompat.getColor(this, R.color.gb_fg_muted))
        } else {
            tabLan.setBackgroundResource(R.drawable.bg_btn_primary)
            tabLan.setTextColor(ContextCompat.getColor(this, R.color.gb_bg0_hard))
            tabBle.background = null
            tabBle.setTextColor(ContextCompat.getColor(this, R.color.gb_fg_muted))
        }
    }

    private fun showConnectPanel() {
        connectPanel.visibility = View.VISIBLE
        webView.visibility = View.GONE
        btnToggleConnect.text = if (activeMode != Mode.NONE) "Back to UI" else "Connect"
    }

    private fun showWebUi() {
        connectPanel.visibility = View.GONE
        webView.visibility = View.VISIBLE
        btnToggleConnect.text = "Switch"
    }

    private fun updateStatusDot(colorRes: Int) {
        val bg = statusDot.background.mutate()
        if (bg is GradientDrawable) {
            bg.setColor(ContextCompat.getColor(this, colorRes))
        }
    }

    // ---- BLE Flow ----

    private fun requiredBlePermissions(): Array<String> {
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            arrayOf(
                Manifest.permission.BLUETOOTH_SCAN,
                Manifest.permission.BLUETOOTH_CONNECT
            )
        } else {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
        }
    }

    private fun requestBlePermsAndScan() {
        val missing = requiredBlePermissions().filter {
            ContextCompat.checkSelfPermission(this, it) != PackageManager.PERMISSION_GRANTED
        }
        if (missing.isNotEmpty()) {
            blePermLauncher.launch(missing.toTypedArray())
        } else {
            beginBleScan()
        }
    }

    private fun beginBleScan() {
        if (!bleManager.isBluetoothEnabled()) {
            tvBleHint.text = "Bluetooth is turned off. Please enable Bluetooth in Android settings."
            return
        }
        bleRows.clear()
        bleDeviceList.removeAllViews()
        btnBleScan.isEnabled = false
        btnBleScan.text = "Scanning..."
        tvBleHint.text = "Scanning for LilyStrike-Plus BLE dongles..."
        if (!bleManager.startScan()) {
            btnBleScan.isEnabled = true
            btnBleScan.text = "Scan BLE"
            tvBleHint.text = "Unable to start BLE scan on this device."
        }
    }

    override fun onScanResult(device: BleManager.ScannedDevice) {
        val existing = bleRows[device.address]
        val row = existing ?: LayoutInflater.from(this).inflate(R.layout.item_device, bleDeviceList, false).also {
            bleRows[device.address] = it
            bleDeviceList.addView(it)
        }
        row.findViewById<TextView>(R.id.itemTitle).text = device.name
        row.findViewById<TextView>(R.id.itemSub).text = "${device.address}  •  ${device.rssi} dBm"
        row.findViewById<TextView>(R.id.itemBadge).text = "BLE"
        row.setOnClickListener {
            tvBleHint.text = "Connecting to ${device.name}..."
            bleManager.connect(device.address, device.name)
        }
    }

    override fun onScanFinished() {
        btnBleScan.isEnabled = true
        btnBleScan.text = "Scan BLE"
        if (bleRows.isEmpty()) {
            tvBleHint.text = "No LilyStrike-Plus BLE devices found. Make sure the dongle is powered on."
        } else {
            tvBleHint.text = "Found ${bleRows.size} device(s). Tap one to connect."
        }
    }

    override fun onStateChanged(connected: Boolean, ready: Boolean, statusText: String, deviceName: String?) {
        tvConnStatus.text = statusText
        btnBleDisconnect.visibility = if (connected) View.VISIBLE else View.GONE

        if (ready) {
            activeMode = Mode.BLE
            updateStatusDot(R.color.gb_aqua)
            showWebUi()
            webView.loadUrl("https://appassets.androidplatform.net/index.html")
        } else if (connected) {
            updateStatusDot(R.color.gb_yellow)
            tvBleHint.text = statusText
        } else {
            if (activeMode == Mode.BLE) {
                updateStatusDot(R.color.gb_red)
            } else {
                updateStatusDot(R.color.gb_fg_muted)
            }
            tvBleHint.text = statusText
        }
    }

    override fun onRpcResponse(jsonText: String) {
        webBridge.deliverRpcResponse(jsonText)
    }

    override fun onLiveEvent(jsonText: String) {
        webBridge.deliverLiveEvent(jsonText)
    }

    // ---- LAN Flow ----

    private fun connectLan(rawHost: String) {
        bleManager.disconnect()
        lanDiscovery.stop()

        val clean = rawHost.trim().removeSuffix("/")
        val url = if (clean.startsWith("http://") || clean.startsWith("https://")) clean else "http://$clean"
        val hostDisplay = url.removePrefix("http://").removePrefix("https://")

        prefs.edit().putString("last_lan_host", hostDisplay).apply()
        activeMode = Mode.LAN
        currentLanUrl = url

        tvConnStatus.text = "LAN • $hostDisplay"
        updateStatusDot(R.color.gb_green)
        showWebUi()
        webView.loadUrl("$url/")
    }

    private fun addOrUpdateLanRow(host: LanDiscovery.DiscoveredHost) {
        val key = "${host.host}:${host.port}"
        val existing = lanRows[key]
        val row = existing ?: LayoutInflater.from(this).inflate(R.layout.item_device, lanDeviceList, false).also {
            lanRows[key] = it
            lanDeviceList.addView(it)
        }
        val target = if (host.port == 80) host.host else "${host.host}:${host.port}"
        row.findViewById<TextView>(R.id.itemTitle).text = host.name
        row.findViewById<TextView>(R.id.itemSub).text = "http://$target"
        row.findViewById<TextView>(R.id.itemBadge).text = "LAN"
        row.setOnClickListener {
            etLanHost.setText(target)
            connectLan(target)
        }
    }

    override fun onDestroy() {
        lanDiscovery.stop()
        bleManager.stopScan()
        bleManager.disconnect()
        super.onDestroy()
    }
}
