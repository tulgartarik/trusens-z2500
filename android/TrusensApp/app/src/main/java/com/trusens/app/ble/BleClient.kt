package com.trusens.app.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.os.Build
import android.os.ParcelUuid
import android.util.Log
import com.trusens.app.model.DeviceState
import com.trusens.app.model.DeviceStatus
import com.trusens.app.model.SensorData
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeout

data class ScannedDevice(val address: String, val name: String, val rssi: Int)

/** CONNECTED: baglanti var, PIN girilmedi. READY: PIN dogru, veri ve komut acik. */
enum class BleConn { DISCONNECTED, CONNECTING, CONNECTED, READY }

/**
 * CC2640 BLE istemcisi. GATT islemleri sirayla yapilir (Android ayni anda
 * tek islem kabul eder); her biri bir Mutex ve geri cagirma bekleyicisiyle.
 * Izinler (BLUETOOTH_SCAN / CONNECT) cagirmadan once arayuzde alinmis olmali.
 */
@SuppressLint("MissingPermission")
class BleClient(context: Context) {
    private val tag = "TrusensBle"
    private val app = context.applicationContext
    private val adapter: BluetoothAdapter? =
        (app.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter

    private val _scan = MutableStateFlow<List<ScannedDevice>>(emptyList())
    val scanResults: StateFlow<List<ScannedDevice>> = _scan.asStateFlow()
    private val _scanning = MutableStateFlow(false)
    val scanning: StateFlow<Boolean> = _scanning.asStateFlow()

    private val _conn = MutableStateFlow(BleConn.DISCONNECTED)
    val connection: StateFlow<BleConn> = _conn.asStateFlow()
    private val _sensor = MutableStateFlow<SensorData?>(null)
    val sensor: StateFlow<SensorData?> = _sensor.asStateFlow()
    private val _state = MutableStateFlow<DeviceState?>(null)
    val state: StateFlow<DeviceState?> = _state.asStateFlow()
    private val _status = MutableStateFlow<DeviceStatus?>(null)
    val status: StateFlow<DeviceStatus?> = _status.asStateFlow()
    private val _rssi = MutableStateFlow(0)
    val rssi: StateFlow<Int> = _rssi.asStateFlow()

    /** Bagli olunan (ya da baglanilan) cihaz. */
    val address: String? get() = gatt?.device?.address
    /** connect() ya da PIN islemi basarisizsa kullaniciya gosterilecek neden. */
    var error: String? = null
        private set

    private var gatt: BluetoothGatt? = null
    private val opLock = Mutex()
    private var pending: CompletableDeferred<Pair<Int, ByteArray?>>? = null
    private var connectWaiter: CompletableDeferred<Boolean>? = null

    val isBluetoothOn: Boolean get() = adapter?.isEnabled == true

    // ---------------- tarama ----------------

    private val scanCb = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            // Cihaz adini yayinlamaz (telefonun Bluetooth listesinde gorunmez): servisinden tanin
            val name = result.scanRecord?.let { TrusensGatt.advertName(it) } ?: return
            val d = ScannedDevice(result.device.address, name, result.rssi)
            _scan.update { list -> (list.filterNot { it.address == d.address } + d).sortedByDescending { it.rssi } }
        }

        override fun onScanFailed(errorCode: Int) {
            Log.w(tag, "tarama hatasi $errorCode")
            _scanning.value = false
        }
    }

    fun startScan() {
        val sc = adapter?.bluetoothLeScanner ?: return
        _scan.value = emptyList()
        val settings = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build()
        sc.startScan(null as List<ScanFilter>?, settings, scanCb)
        _scanning.value = true
    }

    fun stopScan() {
        adapter?.bluetoothLeScanner?.stopScan(scanCb)
        _scanning.value = false
    }

    // ---------------- baglanti ----------------

    private val gattCb = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            Log.d(tag, "baglanti status=$status state=$newState")
            if (newState == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                _conn.value = BleConn.CONNECTED
                g.discoverServices()
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                _conn.value = BleConn.DISCONNECTED
                pending?.complete(-1 to null)
                connectWaiter?.complete(false)
                g.close()
                if (gatt === g) gatt = null
            }
        }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            val ok = status == BluetoothGatt.GATT_SUCCESS && g.getService(TrusensGatt.SERVICE) != null
            connectWaiter?.complete(ok)
        }

        @Deprecated("API 33 oncesi")
        override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            @Suppress("DEPRECATION")
            pending?.complete(status to c.value)
        }

        override fun onCharacteristicRead(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray, status: Int) {
            pending?.complete(status to value)
        }

        override fun onCharacteristicWrite(g: BluetoothGatt, c: BluetoothGattCharacteristic, status: Int) {
            pending?.complete(status to null)
        }

        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) {
            pending?.complete(status to null)
        }

        @Deprecated("API 33 oncesi")
        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic) {
            @Suppress("DEPRECATION")
            onNotify(c.uuid, c.value ?: return)
        }

        override fun onCharacteristicChanged(g: BluetoothGatt, c: BluetoothGattCharacteristic, value: ByteArray) {
            onNotify(c.uuid, value)
        }

        override fun onReadRemoteRssi(g: BluetoothGatt, rssi: Int, status: Int) {
            if (status == BluetoothGatt.GATT_SUCCESS) _rssi.value = rssi
            pending?.complete(status to null)
        }
    }

    private fun onNotify(uuid: java.util.UUID, v: ByteArray) {
        when (uuid) {
            TrusensGatt.SENSOR -> TrusensGatt.parseSensor(v)?.let { _sensor.value = it }
            TrusensGatt.STATE -> TrusensGatt.parseState(v)?.let { _state.value = it }
        }
    }

    /** Baglanir ve PIN durumunu okur; basariliysa cihazin PIN durumu, degilse null (bkz. error). */
    suspend fun connect(address: String): PinInfo? {
        disconnect()
        error = "Cihaza bağlanılamadı. Yakında ve açık mı?"
        val dev: BluetoothDevice = adapter?.getRemoteDevice(address) ?: return null
        _conn.value = BleConn.CONNECTING
        val waiter = CompletableDeferred<Boolean>()
        connectWaiter = waiter
        gatt = dev.connectGatt(app, false, gattCb, BluetoothDevice.TRANSPORT_LE)
        val ok = try { withTimeout(15_000) { waiter.await() } } catch (e: Exception) { false }
        if (!ok) { disconnect(); return null }
        val info = readPin()
        if (info == null) {
            // Telefon, eslesmis cihazin eski servis listesini saklar
            if (ch(TrusensGatt.PIN) == null) error =
                "Cihazda PIN desteği görünmüyor. Telefonun Bluetooth ayarlarında bu cihazın kaydını unut, sonra yeniden dene."
            disconnect()
        }
        return info
    }

    suspend fun readPin(): PinInfo? = read(TrusensGatt.PIN)?.let { TrusensGatt.parsePin(it) }

    /**
     * A006'ya PIN islemi yazar ve sonucunu bekler; null: cihaza ulasilamadi (bkz. error).
     * Yetki alindiysa bildirimleri acar, ilk degerleri okur ve READY olur.
     */
    suspend fun pin(message: ByteArray): PinInfo? {
        error = "PIN cihaza iletilemedi. Yeniden dene; olmazsa telefonun Bluetooth ayarlarında bu cihazın kaydını unut."
        if (!write(TrusensGatt.PIN, message, noResponse = false)) return null
        repeat(25) {
            delay(200)
            val i = readPin() ?: return null
            if (i.result != PinResult.PENDING) {
                if (i.authorized && _conn.value == BleConn.CONNECTED) openValues()
                return i
            }
        }
        return null
    }

    private suspend fun openValues() {
        enableNotify(TrusensGatt.SENSOR)
        enableNotify(TrusensGatt.STATE)
        read(TrusensGatt.SENSOR)?.let { TrusensGatt.parseSensor(it) }?.let { _sensor.value = it }
        read(TrusensGatt.STATE)?.let { TrusensGatt.parseState(it) }?.let { _state.value = it }
        refreshStatus()
        if (_conn.value == BleConn.CONNECTED) _conn.value = BleConn.READY
    }

    fun disconnect() {
        gatt?.let { it.disconnect(); it.close() }
        gatt = null
        _conn.value = BleConn.DISCONNECTED
    }

    suspend fun refreshStatus(): DeviceStatus? =
        read(TrusensGatt.STATUS)?.let { TrusensGatt.parseStatus(it) }?.also { _status.value = it }

    suspend fun readRssi() {
        val g = gatt ?: return
        op { g.readRemoteRssi() }
    }

    /** A004: sifreli yazma; telefon gerekirse eslesme penceresini kendisi acar. */
    suspend fun writeWifi(ssid: String, pass: String): Boolean =
        write(TrusensGatt.WIFI, TrusensGatt.encodeWifi(ssid, pass), noResponse = false)

    /** A005: komut + arg. */
    suspend fun sendCtrl(cmd: Int, arg: Int): Boolean =
        write(TrusensGatt.CTRL, TrusensGatt.encodeCtrl(cmd, arg), noResponse = false)

    // ---------------- dusuk seviye islemler ----------------

    private fun ch(uuid: java.util.UUID): BluetoothGattCharacteristic? =
        gatt?.getService(TrusensGatt.SERVICE)?.getCharacteristic(uuid)

    private suspend fun op(start: () -> Boolean): Pair<Int, ByteArray?>? = opLock.withLock {
        val d = CompletableDeferred<Pair<Int, ByteArray?>>()
        pending = d
        if (!start()) { pending = null; return@withLock null }
        // Eslesme (sifreli yazma) kullanici onayi isteyebilir: uzun zaman asimi
        val r = try { withTimeout(30_000) { d.await() } } catch (e: Exception) { null }
        pending = null
        r
    }

    suspend fun read(uuid: java.util.UUID): ByteArray? {
        val g = gatt ?: return null
        val c = ch(uuid) ?: return null
        val r = op { g.readCharacteristic(c) } ?: return null
        return if (r.first == BluetoothGatt.GATT_SUCCESS) r.second else null
    }

    suspend fun write(uuid: java.util.UUID, value: ByteArray, noResponse: Boolean): Boolean {
        val g = gatt ?: return false
        val c = ch(uuid) ?: return false
        val type = if (noResponse) BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE
        else BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
        val r = op {
            if (Build.VERSION.SDK_INT >= 33) {
                g.writeCharacteristic(c, value, type) == BluetoothGatt.GATT_SUCCESS
            } else {
                @Suppress("DEPRECATION")
                c.writeType = type
                @Suppress("DEPRECATION")
                c.value = value
                @Suppress("DEPRECATION")
                g.writeCharacteristic(c)
            }
        }
        return r?.first == BluetoothGatt.GATT_SUCCESS
    }

    private suspend fun enableNotify(uuid: java.util.UUID): Boolean {
        val g = gatt ?: return false
        val c = ch(uuid) ?: return false
        g.setCharacteristicNotification(c, true)
        val d = c.getDescriptor(TrusensGatt.CCCD) ?: return false
        val v = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
        val r = op {
            if (Build.VERSION.SDK_INT >= 33) {
                g.writeDescriptor(d, v) == BluetoothGatt.GATT_SUCCESS
            } else {
                @Suppress("DEPRECATION")
                d.value = v
                @Suppress("DEPRECATION")
                g.writeDescriptor(d)
            }
        }
        return r?.first == BluetoothGatt.GATT_SUCCESS
    }
}
