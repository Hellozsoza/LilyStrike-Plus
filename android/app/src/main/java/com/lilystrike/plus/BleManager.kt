package com.lilystrike.plus

import android.annotation.SuppressLint
import android.bluetooth.*
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.ParcelUuid
import java.io.ByteArrayOutputStream
import java.nio.charset.StandardCharsets
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger

@SuppressLint("MissingPermission")
class BleManager(
    private val context: Context,
    private val listener: Listener
) {
    companion object {
        val SERVICE_UUID: UUID = UUID.fromString("7c4a0001-5b3e-4e8a-9c2d-8f1a2b3c4d00")
        val RX_UUID: UUID      = UUID.fromString("7c4a0002-5b3e-4e8a-9c2d-8f1a2b3c4d00")
        val TX_UUID: UUID      = UUID.fromString("7c4a0003-5b3e-4e8a-9c2d-8f1a2b3c4d00")
        val EVT_UUID: UUID     = UUID.fromString("7c4a0004-5b3e-4e8a-9c2d-8f1a2b3c4d00")
        val HID_UUID: UUID     = UUID.fromString("7c4a0005-5b3e-4e8a-9c2d-8f1a2b3c4d00")
        val INFO_UUID: UUID    = UUID.fromString("7c4a0006-5b3e-4e8a-9c2d-8f1a2b3c4d00")
        val CCCD_UUID: UUID    = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")

        private const val FLAG_START: Int = 0x01
        private const val FLAG_END: Int   = 0x02
    }

    data class ScannedDevice(
        val name: String,
        val address: String,
        val rssi: Int
    )

    interface Listener {
        fun onScanResult(device: ScannedDevice)
        fun onScanFinished()
        fun onStateChanged(connected: Boolean, ready: Boolean, statusText: String, deviceName: String?)
        fun onRpcResponse(jsonText: String)
        fun onLiveEvent(jsonText: String)
    }

    private val mainHandler = Handler(Looper.getMainLooper())
    private val btManager = context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager
    private val adapter: BluetoothAdapter? get() = btManager.adapter

    private var gatt: BluetoothGatt? = null
    private var rxChar: BluetoothGattCharacteristic? = null
    private var txChar: BluetoothGattCharacteristic? = null
    private var evtChar: BluetoothGattCharacteristic? = null
    private var hidChar: BluetoothGattCharacteristic? = null

    @Volatile var isReady: Boolean = false
        private set
    @Volatile var connectedName: String? = null
        private set
    @Volatile private var negotiatedMtu: Int = 23

    private val scanning = AtomicBoolean(false)
    private val msgIdCounter = AtomicInteger(1)

    // Serialized write queue so Android BLE never drops concurrent characteristic writes
    private data class WriteOp(val char: BluetoothGattCharacteristic, val data: ByteArray, val noResp: Boolean)
    private val writeQueue = LinkedBlockingQueue<WriteOp>()
    private val writeBusy = AtomicBoolean(false)

    // Chunk reassembly buffers keyed by characteristic UUID
    private class Reassembly {
        var active = false
        var msgId = 0
        val buf = ByteArrayOutputStream()
    }
    private val txReasm = Reassembly()
    private val evtReasm = Reassembly()

    private val seenDevices = ConcurrentHashMap<String, ScannedDevice>()

    private val stopScanRunnable = Runnable { stopScan() }

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            val dev = result.device ?: return
            val name = result.scanRecord?.deviceName ?: dev.name ?: ""
            val hasSvc = result.scanRecord?.serviceUuids?.any { it.uuid == SERVICE_UUID } == true
            if (!hasSvc && !name.contains("LilyStrike", ignoreCase = true)) return
            val entry = ScannedDevice(
                name = name.ifBlank { "LilyStrike-Plus" },
                address = dev.address,
                rssi = result.rssi
            )
            seenDevices[dev.address] = entry
            mainHandler.post { listener.onScanResult(entry) }
        }

        override fun onScanFailed(errorCode: Int) {
            scanning.set(false)
            mainHandler.post { listener.onScanFinished() }
        }
    }

    fun isBluetoothEnabled(): Boolean = adapter?.isEnabled == true

    fun startScan(durationMs: Long = 10_000L): Boolean {
        val scanner = adapter?.bluetoothLeScanner ?: return false
        if (!scanning.compareAndSet(false, true)) return true
        seenDevices.clear()
        val settings = ScanSettings.Builder()
            .setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)
            .build()
        // Use empty filter list + software filter so devices with partial scan response still appear
        val filters = listOf(
            ScanFilter.Builder().setServiceUuid(ParcelUuid(SERVICE_UUID)).build()
        )
        try {
            scanner.startScan(filters, settings, scanCallback)
        } catch (_: Exception) {
            try {
                scanner.startScan(null, settings, scanCallback)
            } catch (_: Exception) {
                scanning.set(false)
                return false
            }
        }
        mainHandler.removeCallbacks(stopScanRunnable)
        mainHandler.postDelayed(stopScanRunnable, durationMs)
        return true
    }

    fun stopScan() {
        mainHandler.removeCallbacks(stopScanRunnable)
        if (scanning.compareAndSet(true, false)) {
            try {
                adapter?.bluetoothLeScanner?.stopScan(scanCallback)
            } catch (_: Exception) {}
            mainHandler.post { listener.onScanFinished() }
        }
    }

    fun connect(address: String, displayName: String? = null) {
        stopScan()
        disconnect()
        val dev = adapter?.getRemoteDevice(address) ?: run {
            postState(false, false, "Bluetooth device not found", null)
            return
        }
        connectedName = displayName ?: dev.name ?: "LilyStrike-Plus"
        postState(false, false, "Connecting to $connectedName...", connectedName)
        gatt = dev.connectGatt(context, false, gattCallback, BluetoothDevice.TRANSPORT_LE)
    }

    fun disconnect() {
        isReady = false
        writeQueue.clear()
        writeBusy.set(false)
        txReasm.active = false
        evtReasm.active = false
        rxChar = null
        txChar = null
        evtChar = null
        hidChar = null
        try {
            gatt?.disconnect()
            gatt?.close()
        } catch (_: Exception) {}
        gatt = null
        connectedName = null
        postState(false, false, "Disconnected", null)
    }

    fun nextMsgId(): Int = (msgIdCounter.getAndIncrement() and 0x7FFF).coerceAtLeast(1)

    fun sendRpcJson(msgId: Int, jsonText: String): Boolean {
        val ch = rxChar ?: return false
        if (!isReady) return false
        val payload = jsonText.toByteArray(StandardCharsets.UTF_8)
        val maxPacket = (negotiatedMtu - 3).coerceIn(20, 512)
        val maxChunk = (maxPacket - 4).coerceAtLeast(16)
        var offset = 0
        var seq = 0
        while (offset < payload.size || (payload.isEmpty() && offset == 0)) {
            val end = (offset + maxChunk).coerceAtMost(payload.size)
            val sliceLen = end - offset
            var flags = 0
            if (offset == 0) flags = flags or FLAG_START
            if (end >= payload.size) flags = flags or FLAG_END
            val frame = ByteArray(4 + sliceLen)
            frame[0] = flags.toByte()
            frame[1] = (seq and 0xFF).toByte()
            frame[2] = (msgId and 0xFF).toByte()
            frame[3] = ((msgId shr 8) and 0xFF).toByte()
            if (sliceLen > 0) System.arraycopy(payload, offset, frame, 4, sliceLen)
            // Use WRITE_NO_RESPONSE for fast streaming when supported, else WRITE
            val useNoResp = (ch.properties and BluetoothGattCharacteristic.PROPERTY_WRITE_NO_RESPONSE) != 0
            enqueueWrite(WriteOp(ch, frame, useNoResp))
            offset = end
            seq++
            if (payload.isEmpty()) break
        }
        return true
    }

    fun sendFastHid(packet: ByteArray): Boolean {
        val ch = hidChar ?: return false
        if (!isReady || packet.isEmpty()) return false
        // Drop backlog if queue already has >16 frames so touchpad stays zero-lag
        if (writeQueue.size > 16) return false
        enqueueWrite(WriteOp(ch, packet, true))
        return true
    }

    private fun enqueueWrite(op: WriteOp) {
        writeQueue.offer(op)
        drainWriteQueue()
    }

    private fun drainWriteQueue() {
        val g = gatt ?: return
        if (!writeBusy.compareAndSet(false, true)) return
        val op = writeQueue.poll()
        if (op == null) {
            writeBusy.set(false)
            return
        }
        val writeType = if (op.noResp) {
            BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
        } else {
            BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
        }
        val ok = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            g.writeCharacteristic(op.char, op.data, writeType) == BluetoothStatusCodes.SUCCESS
        } else {
            @Suppress("DEPRECATION")
            op.char.writeType = writeType
            @Suppress("DEPRECATION")
            op.char.value = op.data
            @Suppress("DEPRECATION")
            g.writeCharacteristic(op.char)
        }
        if (!ok) {
            writeBusy.set(false)
            mainHandler.postDelayed({ drainWriteQueue() }, 15)
        }
    }

    private fun enableNotify(g: BluetoothGatt, ch: BluetoothGattCharacteristic): Boolean {
        g.setCharacteristicNotification(ch, true)
        val cccd = ch.getDescriptor(CCCD_UUID) ?: return false
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            g.writeDescriptor(cccd, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) == BluetoothStatusCodes.SUCCESS
        } else {
            @Suppress("DEPRECATION")
            cccd.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
            @Suppress("DEPRECATION")
            g.writeDescriptor(cccd)
        }
    }

    private fun handleChunk(reasm: Reassembly, data: ByteArray, onComplete: (String) -> Unit) {
        if (data.size < 4) return
        val flags = data[0].toInt() and 0xFF
        val msgId = (data[2].toInt() and 0xFF) or ((data[3].toInt() and 0xFF) shl 8)
        if ((flags and FLAG_START) != 0) {
            reasm.buf.reset()
            reasm.msgId = msgId
            reasm.active = true
        }
        if (!reasm.active) return
        if (data.size > 4) {
            reasm.buf.write(data, 4, data.size - 4)
        }
        if ((flags and FLAG_END) != 0) {
            val text = String(reasm.buf.toByteArray(), StandardCharsets.UTF_8)
            reasm.buf.reset()
            reasm.active = false
            mainHandler.post { onComplete(text) }
        }
    }

    private fun postState(connected: Boolean, ready: Boolean, status: String, name: String?) {
        mainHandler.post { listener.onStateChanged(connected, ready, status, name) }
    }

    private var subscribeStep = 0

    private val gattCallback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            if (newState == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                negotiatedMtu = 23
                subscribeStep = 0
                postState(true, false, "Negotiating MTU...", connectedName)
                if (!g.requestMtu(517)) {
                    g.discoverServices()
                }
            } else {
                isReady = false
                writeQueue.clear()
                writeBusy.set(false)
                try { g.close() } catch (_: Exception) {}
                if (gatt === g) gatt = null
                postState(false, false, "BLE disconnected (status $status)", null)
            }
        }

        override fun onMtuChanged(g: BluetoothGatt, mtu: Int, status: Int) {
            negotiatedMtu = if (status == BluetoothGatt.GATT_SUCCESS) mtu else 23
            postState(true, false, "Discovering services (MTU $negotiatedMtu)...", connectedName)
            g.discoverServices()
        }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                postState(false, false, "Service discovery failed ($status)", null)
                disconnect()
                return
            }
            val svc = g.getService(SERVICE_UUID)
            if (svc == null) {
                postState(false, false, "LilyStrike-Plus GATT service not found", null)
                disconnect()
                return
            }
            rxChar = svc.getCharacteristic(RX_UUID)
            txChar = svc.getCharacteristic(TX_UUID)
            evtChar = svc.getCharacteristic(EVT_UUID)
            hidChar = svc.getCharacteristic(HID_UUID)
            if (rxChar == null || txChar == null) {
                postState(false, false, "Missing RX/TX characteristics", null)
                disconnect()
                return
            }
            subscribeStep = 1
            enableNotify(g, txChar!!)
        }

        override fun onDescriptorWrite(g: BluetoothGatt, descriptor: BluetoothGattDescriptor, status: Int) {
            if (subscribeStep == 1) {
                subscribeStep = 2
                val evt = evtChar
                if (evt != null && enableNotify(g, evt)) {
                    return
                }
            }
            subscribeStep = 3
            isReady = true
            postState(true, true, "BLE • ${connectedName ?: "LilyStrike-Plus"} (MTU $negotiatedMtu)", connectedName)
        }

        override fun onCharacteristicWrite(
            g: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int
        ) {
            writeBusy.set(false)
            drainWriteQueue()
        }

        @Deprecated("Deprecated in API 33")
        override fun onCharacteristicChanged(
            g: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic
        ) {
            @Suppress("DEPRECATION")
            val data = characteristic.value ?: return
            dispatchNotification(characteristic.uuid, data)
        }

        override fun onCharacteristicChanged(
            g: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray
        ) {
            dispatchNotification(characteristic.uuid, value)
        }

        private fun dispatchNotification(uuid: UUID, data: ByteArray) {
            when (uuid) {
                TX_UUID  -> handleChunk(txReasm, data) { listener.onRpcResponse(it) }
                EVT_UUID -> handleChunk(evtReasm, data) { listener.onLiveEvent(it) }
            }
        }
    }
}
