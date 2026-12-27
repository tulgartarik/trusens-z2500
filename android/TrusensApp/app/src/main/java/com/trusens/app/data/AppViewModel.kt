package com.trusens.app.data

import android.app.Application
import android.os.Build
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.trusens.app.ble.BleClient
import com.trusens.app.ble.BleConn
import com.trusens.app.ble.PinInfo
import com.trusens.app.ble.PinOp
import com.trusens.app.ble.PinResult
import com.trusens.app.ble.TrusensGatt
import com.trusens.app.model.Ctrl
import com.trusens.app.model.Device
import com.trusens.app.model.DeviceState
import com.trusens.app.model.DeviceStatus
import com.trusens.app.model.HistRange
import com.trusens.app.model.HistoryPoint
import com.trusens.app.model.Link
import com.trusens.app.model.PendingUpdate
import com.trusens.app.model.Schedule
import com.trusens.app.model.SensorData
import com.trusens.app.model.Speed
import com.trusens.app.model.UpdateStage
import com.trusens.app.remote.ApiException
import com.trusens.app.remote.RemoteApi
import com.trusens.app.remote.RemoteState
import com.trusens.app.remote.ShareCode
import com.trusens.app.remote.UpdateInfo
import com.trusens.app.remote.parseSensor
import com.trusens.app.remote.parseState
import com.trusens.app.remote.parseUpdates
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import org.json.JSONObject
import java.security.SecureRandom

/** Ekranda PIN istegi. setNew: cihazin sahibi yok, PIN simdi belirlenir. adding: "Cihaz ekle" akisi. */
data class PinPrompt(
    val device: Device, val setNew: Boolean, val adding: Boolean,
    val busy: Boolean = false, val error: String? = null,
)

/**
 * Tek ViewModel: secili cihaz, canli veri, komutlar.
 * Iki yol ayni cihaza ulasir: yakindayken BLE (CC2640), uzaktayken sunucu (HTTPS + SSE).
 * BLE hazirsa o kullanilir; degilse sunucu.
 */
class AppViewModel(app: Application) : AndroidViewModel(app) {
    val ble = BleClient(app)
    private val store = DeviceStore(app)

    private val _devices = MutableStateFlow(listOf(demoDevice()) + store.load())
    val devices: StateFlow<List<Device>> = _devices.asStateFlow()

    private val _current = MutableStateFlow<Device?>(null)
    val current: StateFlow<Device?> = _current.asStateFlow()

    private val _sensor = MutableStateFlow<SensorData?>(null)
    val sensor: StateFlow<SensorData?> = _sensor.asStateFlow()

    /** Cihazdan gelen durum; GD32 STATE gondermiyorsa son gonderilen komutlarla tahmin. */
    private val _state = MutableStateFlow(DeviceState())
    val state: StateFlow<DeviceState> = _state.asStateFlow()
    private val _stateFromDevice = MutableStateFlow(false)
    val stateFromDevice: StateFlow<Boolean> = _stateFromDevice.asStateFlow()

    private val _status = MutableStateFlow<DeviceStatus?>(null)
    val status: StateFlow<DeviceStatus?> = _status.asStateFlow()

    private val _history = MutableStateFlow<List<HistoryPoint>>(emptyList())
    val history: StateFlow<List<HistoryPoint>> = _history.asStateFlow()

    private val _update = MutableStateFlow<PendingUpdate?>(null)
    val update: StateFlow<PendingUpdate?> = _update.asStateFlow()

    private val _message = MutableStateFlow<String?>(null)
    val message: StateFlow<String?> = _message.asStateFlow()

    /** Sunucudan gorunen durum (cihaz cevrim ici mi, uzaktan komut destekleniyor mu). */
    private val _remote = MutableStateFlow<RemoteState?>(null)
    val remote: StateFlow<RemoteState?> = _remote.asStateFlow()

    /** Dugmeler komut gonderebilir mi (demo, BLE hazir ya da uzaktan komut destekli). */
    private val _canControl = MutableStateFlow(false)
    val canControl: StateFlow<Boolean> = _canControl.asStateFlow()

    private val _pinPrompt = MutableStateFlow<PinPrompt?>(null)
    val pinPrompt: StateFlow<PinPrompt?> = _pinPrompt.asStateFlow()

    /** Telefonun anahtari cihaza verildi, sunucu henuz tanimiyor (cihaz WiFi'a baglaninca tanir). */
    private val _remoteWaiting = MutableStateFlow(false)
    val remoteWaiting: StateFlow<Boolean> = _remoteWaiting.asStateFlow()

    var aqiAlarm: Int
        get() = store.aqiAlarm
        set(v) {
            store.aqiAlarm = v
            api?.let { a -> viewModelScope.launch { runCatching { a.setPush(v) } } }
        }

    private var feedJob: Job? = null
    private var remoteJobs: List<Job> = emptyList()
    private var api: RemoteApi? = null
    private var approvedSeq: Int? = null
    private var postponedSeq: Int? = null

    init {
        // Bluetooth'tan gelen sicaklik ham: sunucunun kalibrasyon farki burada eklenir (sunucu verisine eklenmez)
        viewModelScope.launch { ble.sensor.collect { s -> if (bleReady() && s != null) onSensor(s.copy(tempC = s.tempC + bleTempOffset(), humidity = bleHum(s.humidity))) } }
        viewModelScope.launch {
            ble.state.collect { st ->
                if (bleReady() && st != null && st.valid) { _state.value = fromDevice(st); _stateFromDevice.value = true }
            }
        }
        viewModelScope.launch { ble.status.collect { if (bleReady()) _status.value = it } }
        viewModelScope.launch {
            ble.connection.collect {
                refreshLink()
                if (it == BleConn.DISCONNECTED) _pinPrompt.value?.let { p -> closePin(p, "Bluetooth bağlantısı kesildi. Yeniden dene.") }
            }
        }
    }

    private fun demoDevice() = Device(DemoDevice.ID, "Demo (Z2500)", Link.DEMO)
    private fun isDemo() = _current.value?.id == DemoDevice.ID
    private fun bleReady() = _current.value?.bleAddress?.let { it == ble.address } == true && ble.connection.value == BleConn.READY
    private fun serverId() = _current.value?.serverId

    fun consumeMessage() { _message.value = null }

    /** Baglanti turunu ve dugmelerin acik olup olmadigini yeniden hesapla. */
    private fun refreshLink() {
        val d = _current.value ?: return
        val r = _remote.value
        val link = when {
            isDemo() -> Link.DEMO
            bleReady() -> Link.NEAR_BLE
            r?.online == true -> Link.REMOTE
            else -> Link.OFFLINE
        }
        _canControl.value = link == Link.DEMO || link == Link.NEAR_BLE || (link == Link.REMOTE && r?.remoteControl == true)
        if (d.link != link) {
            _current.value = d.copy(link = link)
            _devices.update { l -> l.map { if (it.id == d.id) it.copy(link = link) else it } }
        }
    }

    private fun onSensor(s: SensorData) {
        _sensor.value = s
        if (api != null) return            // gecmis sunucudan gelir
        val last = _history.value.lastOrNull()
        if (last == null || s.receivedAtMs - last.timeMs >= 60_000) {
            _history.update { (it + HistoryPoint(s.receivedAtMs, s.aqi, s.pm25, s.tempC, s.humidity.toFloat())).takeLast(24 * 60) }
        }
    }

    fun select(d: Device) {
        feedJob?.cancel()
        remoteJobs.forEach { it.cancel() }
        remoteJobs = emptyList()
        api = null
        _pinPrompt.value = null
        approvedSeq = null
        postponedSeq = null
        _current.value = d
        _remote.value = null
        _sensor.value = null
        _status.value = null
        _stateFromDevice.value = false
        _history.value = emptyList()
        _update.value = null
        if (d.id == DemoDevice.ID) {
            ble.disconnect()
            _state.value = DemoDevice.initialState()
            _stateFromDevice.value = true
            _status.value = DemoDevice.status
            _history.value = DemoDevice.history()
            _update.value = PendingUpdate(
                seq = 27, esp = 4, cc = 103, gd = 31,
                notes = "Gece modunda fan daha sessiz. Filtre ömrü hesabı düzeltildi.",
                stage = UpdateStage.WAITING_APPROVAL,
            )
            feedJob = viewModelScope.launch {
                while (isActive) {
                    _sensor.value = DemoDevice.nextSensor(_sensor.value)
                    delay(1000)
                }
            }
            refreshLink()
            return
        }
        _state.value = DeviceState(power = true)
        val sid = d.serverId
        val token = store.token(d.id)
        _remoteWaiting.value = token != null && store.tokenPending(d.id)
        if (sid != null && token != null) startRemote(RemoteApi(token), sid)
        if (d.bleAddress != null) {
            val addr = d.bleAddress
            viewModelScope.launch {
                val info = ble.connect(addr)
                if (info != null) openWithPin(d, info, adding = false)
                else if (api == null) _message.value = ble.error
            }
            feedJob = viewModelScope.launch {
                while (isActive) {
                    delay(5000)
                    if (bleReady()) {
                        ble.refreshStatus(); ble.readRssi()
                        if (serverId() == null) ble.readPin()?.serverId?.let { setServerId(d.id, it) }
                    }
                }
            }
        } else {
            ble.disconnect()
        }
        refreshLink()
    }

    fun reconnect() { _current.value?.let { if (it.id != DemoDevice.ID) select(it) } }

    // ---------------- Bluetooth PIN'i ----------------

    private var addDone: ((String?) -> Unit)? = null

    /** "Cihaz ekle": baglan, PIN belirle ya da gir. done(null): cihaz listede ve yetkili; degilse hata metni. */
    fun addDevice(address: String, name: String, done: (String?) -> Unit) {
        val d = Device(address, name, Link.OFFLINE, bleAddress = address,
            serverId = _devices.value.firstOrNull { it.id == address }?.serverId)
        _pinPrompt.value = null
        viewModelScope.launch {
            val info = ble.connect(address)
            if (info == null) { done(ble.error); return@launch }
            addDone = done
            openWithPin(d, info, adding = true)
        }
    }

    /** Kayitli PIN varsa onunla gir, yoksa kullanicidan iste. */
    private suspend fun openWithPin(d: Device, info: PinInfo, adding: Boolean) {
        val p = PinPrompt(d, setNew = !info.claimed, adding = adding)
        val saved = store.pin(d.id)
        if (info.claimed && saved != null) login(p, saved, auto = true)
        else _pinPrompt.value = p
    }

    fun submitPin(pin: String) {
        val p = _pinPrompt.value ?: return
        if (p.busy) return
        _pinPrompt.value = p.copy(busy = true, error = null)
        viewModelScope.launch { login(p, pin, auto = false) }
    }

    fun cancelPin() {
        _pinPrompt.value = null
        addDone = null
        ble.disconnect()
    }

    private fun closePin(p: PinPrompt, error: String?) {
        _pinPrompt.value = null
        if (p.adding) { val f = addDone; addDone = null; f?.invoke(error) }
        else if (error != null) _message.value = error
    }

    private suspend fun login(p: PinPrompt, pin: String, auto: Boolean) {
        val d = p.device
        // Sunucu anahtari taniyana kadar her giriste yeniden verilir
        val old = store.token(d.id)
        val key = if (p.setNew || old == null || store.tokenPending(d.id)) phoneKey(old) else null
        val r = ble.pin(TrusensGatt.encodePin(if (p.setNew) PinOp.CLAIM else PinOp.LOGIN, pin, key, phoneName()))
        when {
            r == null -> if (auto) closePin(p, ble.error) else _pinPrompt.update { it?.copy(busy = false, error = ble.error) }
            r.result == PinResult.OK -> {
                store.setPin(d.id, pin)
                if (key != null) store.setToken(d.id, hex(key), pending = true)
                if (p.adding) addPaired(d)
                if (_current.value?.id == d.id && key != null) _remoteWaiting.value = true
                closePin(p, null)
                learnServerId(d.id)
            }
            else -> {
                if (r.result == PinResult.WRONG) store.setPin(d.id, null)
                _pinPrompt.value = p.copy(setNew = !r.claimed, error = pinError(r, auto))
            }
        }
    }

    private fun pinError(r: PinInfo, auto: Boolean = false): String = when (r.result) {
        PinResult.WRONG -> when {
            auto -> "Cihazın PIN'i değişmiş. Yeni PIN'i gir."
            r.triesLeft > 0 -> "PIN yanlış. ${r.triesLeft} deneme hakkın kaldı."
            else -> "PIN yanlış. ${r.lockSec} saniye sonra yeniden dene."
        }
        PinResult.LOCKED -> "Çok fazla yanlış deneme yapıldı. ${r.lockSec} saniye sonra yeniden dene."
        PinResult.CLAIMED -> "Bu cihazın PIN'i az önce belirlenmiş. O PIN'i gir."
        PinResult.UNCLAIMED -> "Cihazın PIN'i sıfırlanmış. Yeni bir PIN belirle."
        PinResult.NO_AUTH -> "Önce cihazın PIN'ini girmen gerekiyor."
        PinResult.ESP -> "Cihazın internet birimi yanıt vermiyor. Biraz sonra yeniden dene."
        else -> "Cihaz işlemi yapamadı (hata ${r.result.code})."
    }

    /** Telefonun anahtari: sunucuda Bearer anahtari olarak 32 hane hex. Eldeki bu bicimdeyse o kullanilir. */
    private fun phoneKey(old: String?): ByteArray =
        old?.takeIf { it.length == 2 * TrusensGatt.KEY_LEN && it.all { c -> c in '0'..'9' || c in 'a'..'f' } }
            ?.chunked(2)?.map { it.toInt(16).toByte() }?.toByteArray()
            ?: ByteArray(TrusensGatt.KEY_LEN).also { SecureRandom().nextBytes(it) }

    private fun hex(b: ByteArray) = b.joinToString("") { "%02x".format(it) }

    private fun phoneName() = (Build.MANUFACTURER.replaceFirstChar { it.uppercase() } + " " + Build.MODEL).trim()

    /** Sunucudaki kimligi cihaz Bluetooth'tan, yetkiden hemen sonra bildirir. */
    private fun learnServerId(id: String) {
        viewModelScope.launch {
            repeat(10) {
                delay(500)
                if (ble.address != id || ble.connection.value != BleConn.READY) return@launch
                ble.readPin()?.serverId?.let { setServerId(id, it); return@launch }
            }
        }
    }

    private fun setServerId(id: String, sid: String) {
        val d = _devices.value.firstOrNull { it.id == id } ?: return
        if (d.serverId != sid) {
            store.save(d.copy(serverId = sid))
            _devices.update { l -> l.map { if (it.id == id) it.copy(serverId = sid) else it } }
            _current.update { if (it?.id == id) it.copy(serverId = sid) else it }
        }
        val token = store.token(id)
        if (_current.value?.id == id && api == null && token != null) startRemote(RemoteApi(token), sid)
    }

    /** PIN'i degistir: diger telefonlar yeni PIN'i girene kadar cihaza (uzaktan da) ulasamaz. */
    fun changePin(pin: String, done: (String?) -> Unit) {
        val d = _current.value ?: return
        viewModelScope.launch {
            val old = store.token(d.id)
            val key = phoneKey(old)
            val r = ble.pin(TrusensGatt.encodePin(PinOp.CHANGE, pin, key, phoneName()))
            if (r?.result != PinResult.OK) { done(if (r == null) ble.error else pinError(r)); return@launch }
            store.setPin(d.id, pin)
            if (hex(key) != old) {
                store.setToken(d.id, hex(key), pending = true)
                remoteJobs.forEach { it.cancel() }
                api = null
                learnServerId(d.id)
            }
            _message.value = "PIN değişti. Diğer telefonlar yeni PIN'i girmeli."
            done(null)
        }
    }

    fun pinNeedsBluetooth() { _message.value = "PIN yalnız cihazın yanındayken, Bluetooth ile bağlıyken değiştirilebilir." }

    /** PIN'i sil: cihaz sahipsiz kalir, butun telefonlarin uzaktan erisimi biter. WiFi ayari kalir. */
    fun resetPin(done: (String?) -> Unit) {
        val d = _current.value ?: return
        viewModelScope.launch {
            val r = ble.pin(TrusensGatt.encodePinReset())
            if (r?.result != PinResult.OK) { done(if (r == null) ble.error else pinError(r)); return@launch }
            removeDevice(d.id)
            _message.value = "PIN sıfırlandı. Cihazı yeniden sahiplenmek için \"Cihaz ekle\"ye dokun."
            done(null)
        }
    }

    // ---------------- uzaktan (sunucu) ----------------

    private fun startRemote(a: RemoteApi, sid: String) {
        api = a
        val id = _current.value?.id ?: return
        val token = store.token(id)
        _remoteWaiting.value = store.tokenPending(id)
        if (!store.tokenPending(id)) { openRemote(a, sid, id, token); return }
        // Telefonun anahtari cihazdan sunucuya ulasana kadar bekle (cihaz once WiFi'a baglanip kaydolur)
        remoteJobs = listOf(viewModelScope.launch {
            while (isActive) {
                val ok = try { a.state(sid); true } catch (e: ApiException) { false }
                if (ok) {
                    if (token != null) store.setToken(id, token)
                    _remoteWaiting.value = false
                    openRemote(a, sid, id, token)
                    try { a.setPush(store.aqiAlarm) } catch (e: ApiException) { /* esik sonra da kaydedilir */ }
                    return@launch
                }
                delay(5_000)
            }
        })
    }

    private fun openRemote(a: RemoteApi, sid: String, id: String, token: String?) {
        val poll = viewModelScope.launch {
            while (isActive) {
                try {
                    applyRemote(a.state(sid))
                    applyUpdates(a.updates(sid))      // canli akis kopunca kacan yayin da gorunsun
                } catch (e: CancellationException) { throw e
                } catch (e: ApiException) {
                    _remote.update { it?.copy(online = false) ?: RemoteState() }
                    refreshLink()
                    if (e.code == 401) {
                        // PIN degisti ya da sifirlandi: sonraki Bluetooth girisi yeni anahtar verir
                        if (store.token(id) == token) store.clearToken(id)
                        if (api === a) api = null
                        _message.value = e.message
                        return@launch
                    }
                }
                delay(20_000)
            }
        }
        val live = viewModelScope.launch {
            while (isActive) {
                try {
                    a.live(sid).collect { (type, data) -> onLive(type, data) }
                } catch (e: CancellationException) { throw e
                } catch (e: ApiException) {
                    if (e.code == 401) return@launch
                } catch (e: Exception) { /* yeniden dene */ }
                delay(5_000)
            }
        }
        val hist = viewModelScope.launch { loadHistory() }
        remoteJobs = remoteJobs + listOf(poll, live, hist)
    }

    private fun bleTempOffset(): Float = _current.value?.let { store.tempOffset(it.id) } ?: 0f
    private fun bleHumOffset(): Float = _current.value?.let { store.humOffset(it.id) } ?: 0f

    /**
     * Bluetooth ham nemini sunucuyla ayni sekilde duzelt: egri varsa y = a2*x^2 + a1*x + a0, x egrinin
     * tepesinde sabitlenir (tepeden sonra dusmesin); yoksa ham + humOffset. Sonuc 0-100.
     */
    private fun bleHum(raw: Int): Int {
        val poly = _current.value?.let { store.humPoly(it.id) }
        val y = if (poly != null) {
            val (a2, a1, a0) = poly
            val x = if (a2 < 0) minOf(raw.toDouble(), -a1 / (2 * a2)) else raw.toDouble()
            a2 * x * x + a1 * x + a0
        } else (raw + bleHumOffset()).toDouble()
        return kotlin.math.round(y).toInt().coerceIn(0, 100)
    }

    private fun applyRemote(r: RemoteState) {
        _remote.value = r
        r.tempOffset?.let { off -> _current.value?.let { store.setTempOffset(it.id, off) } }
        r.humOffset?.let { off -> _current.value?.let { store.setHumOffset(it.id, off) } }
        if (r.tempOffset != null || r.humOffset != null || r.humPoly != null) _current.value?.let { store.setHumPoly(it.id, r.humPoly) }
        if (!bleReady()) {
            r.sensor?.let { if (_sensor.value == null) _sensor.value = it }
            r.status?.let { _status.value = it }
        }
        r.state?.let { if (!(bleReady() && _stateFromDevice.value)) { _state.value = fromDevice(it); _stateFromDevice.value = true } }
        refreshLink()
    }

    private fun onLive(type: String, data: String) {
        val o = runCatching { JSONObject(data) }.getOrNull() ?: return
        when (type) {
            "sensor" -> {
                if (_remote.value?.online != true) { _remote.update { (it ?: RemoteState()).copy(online = true) }; refreshLink() }
                if (!bleReady()) onSensor(parseSensor(o))
            }
            "state" -> { _state.value = fromDevice(parseState(o)); _stateFromDevice.value = true }
            "update" -> applyUpdates(parseUpdates(o))
            "command" -> if (o.optString("status") == "failed") _message.value = "Cihaz komutu uygulayamadı."
        }
    }

    private fun applyUpdates(u: UpdateInfo) {
        val cur = u.current
        _update.value = u.pending?.takeIf { it.seq != postponedSeq }
            ?: cur?.takeIf { it.stage != UpdateStage.DONE || it.seq == approvedSeq }
    }

    /** Son 24 saat, 5 dakikalik ortalamalar. */
    // ---------------- haftalik program ----------------

    private val _schedule = MutableStateFlow(Schedule())
    val schedule: StateFlow<Schedule> = _schedule.asStateFlow()
    private val _scheduleOn = MutableStateFlow(false)
    val scheduleOn: StateFlow<Boolean> = _scheduleOn.asStateFlow()
    /** Sunucuya gore cihaz kayitli programi aldi mi; null = bilinmiyor (sunucu yok). */
    private val _scheduleApplied = MutableStateFlow<Boolean?>(null)
    val scheduleApplied: StateFlow<Boolean?> = _scheduleApplied.asStateFlow()
    private val _scheduleTz = MutableStateFlow(java.util.TimeZone.getDefault().id)
    /** Programin uygulandigi saat dilimi: cihazin bulundugu yer. */
    val scheduleTz: StateFlow<String> = _scheduleTz.asStateFlow()

    /** Once telefondaki kopya, sonra (varsa) sunucudaki. */
    fun loadSchedule() {
        val d = _current.value ?: return
        val (hex, on) = store.schedule(d.id)
        _schedule.value = Schedule.fromHex(hex, store.scheduleModes(d.id))
        _scheduleOn.value = on
        _scheduleApplied.value = null
        _scheduleTz.value = store.timeZone(d.id)
        val a = api; val sid = serverId() ?: return
        if (a == null) return
        viewModelScope.launch {
            try {
                val r = a.getSchedule(sid)
                _scheduleApplied.value = r.applied
                r.tz?.let { _scheduleTz.value = it; store.setTimeZone(d.id, it) }
                if (r.week.isNotEmpty()) {
                    _schedule.value = Schedule.fromHex(r.week, r.modes); _scheduleOn.value = r.enabled
                    store.setSchedule(d.id, r.week, r.enabled, _schedule.value.modesHex())
                }
            } catch (e: ApiException) { /* sunucuda henuz yok */ }
        }
    }

    fun saveSchedule(s: Schedule, on: Boolean, tz: String, done: () -> Unit) {
        val d = _current.value ?: run { done(); return }
        store.setSchedule(d.id, s.toHex(), on, s.modesHex())
        store.setTimeZone(d.id, tz)
        _scheduleTz.value = tz
        _schedule.value = s
        _scheduleOn.value = on
        val a = api; val sid = serverId()
        if (isDemo() || a == null || sid == null) {
            _message.value = if (isDemo()) "Program kaydedildi (demo)." else "Program telefona kaydedildi. Cihaza iletmek için uzaktan erişim gerekli."
            done(); return
        }
        viewModelScope.launch {
            try {
                a.putSchedule(sid, s.toHex(), s.modesHex(), on, tz)
                _scheduleApplied.value = false
                _message.value = "Program kaydedildi, cihaza iletilecek."
            } catch (e: ApiException) {
                _message.value = if (e.code == 404 || e.code == 405)
                    "Program telefona kaydedildi. Cihaza iletme henüz hazır değil (sunucu ve cihaz yazılımı bekleniyor)."
                else e.message
            }
            done()
        }
    }

    /** Ay ve Yil gorunumu icin sunucudan gelen noktalar (Gun icin _history). */
    private val _historyLong = MutableStateFlow<Pair<HistRange, List<HistoryPoint>>?>(null)
    val historyLong: StateFlow<Pair<HistRange, List<HistoryPoint>>?> = _historyLong.asStateFlow()
    private val _historyBusy = MutableStateFlow(false)
    val historyBusy: StateFlow<Boolean> = _historyBusy.asStateFlow()

    /** Gruplama (gun/ay sinirlari) cihazin bulundugu yerin saat dilimiyle yapilir. */
    fun deviceTz(): String = _current.value?.let { store.timeZone(it.id) } ?: java.util.TimeZone.getDefault().id

    fun loadHistory(range: HistRange = HistRange.DAY) {
        if (isDemo() && range != HistRange.DAY) {
            _historyLong.value = range to DemoDevice.history(range); return
        }
        val a = api ?: return
        val sid = serverId() ?: return
        viewModelScope.launch {
            val now = System.currentTimeMillis() / 1000
            _historyBusy.value = true
            try {
                val pts = a.telemetry(sid, now - range.spanSec, now, range.stepSec)
                if (range == HistRange.DAY) _history.value = pts else _historyLong.value = range to pts
            } catch (e: ApiException) { if (e.code != 0) _message.value = e.message }
            _historyBusy.value = false
        }
    }

    /** Paylasilan QR/davet kodunu kullan. */
    fun redeem(code: String, done: (Boolean, String) -> Unit) {
        viewModelScope.launch {
            try {
                val r = RemoteApi.redeem(code, phoneName())
                val existing = _devices.value.firstOrNull { it.serverId == r.deviceId }
                val d = existing?.copy(serverId = r.deviceId)
                    ?: Device("srv:${r.deviceId}", r.deviceName, Link.OFFLINE, serverId = r.deviceId)
                store.save(d)
                store.setToken(d.id, r.token)
                _devices.update { l -> l.filterNot { it.id == d.id } + d }
                runCatching { RemoteApi(r.token).setPush(store.aqiAlarm) }
                if (_current.value?.id == d.id) select(d)
                done(true, "${d.name} uzaktan erişime eklendi.")
            } catch (e: ApiException) {
                done(false, e.message ?: "Hata")
            }
        }
    }

    fun createShare(done: (ShareCode?, String?) -> Unit) {
        val a = api; val sid = serverId()
        if (a == null || sid == null) { done(null, "Uzaktan erişim henüz hazır değil. Cihaz WiFi'a bağlanınca kendiliğinden açılır."); return }
        viewModelScope.launch {
            try { done(a.share(sid), null) } catch (e: ApiException) { done(null, e.message) }
        }
    }

    // ---------------- cihaz listesi ----------------

    private fun addPaired(d: Device) {
        store.save(d)
        _devices.update { l -> l.filterNot { it.id == d.id } + d }
    }

    fun removeDevice(id: String) {
        if (id == DemoDevice.ID) return
        store.remove(id)
        _devices.update { l -> l.filterNot { it.id == id } }
        if (_current.value?.id == id) {
            ble.disconnect()
            remoteJobs.forEach { it.cancel() }
            api = null
            _current.value = null
        }
    }

    // ---------------- komutlar ----------------

    /**
     * Art arda basista cihazdan gecikmeli gelen eski durum secimi geri atlatmasin:
     * son 2 sn icindeki yerel degisiklikler gelen durumun ustune yeniden uygulanir.
     */
    private val recentLocal = ArrayDeque<Pair<Long, (DeviceState) -> DeviceState>>()

    private fun fromDevice(st: DeviceState): DeviceState {
        val now = System.currentTimeMillis()
        while (recentLocal.isNotEmpty() && now - recentLocal.first().first > 2_000) recentLocal.removeFirst()
        return recentLocal.fold(st) { acc, (_, f) -> f(acc) }
    }

    private fun applyLocal(local: (DeviceState) -> DeviceState) {
        recentLocal.addLast(System.currentTimeMillis() to local)
        _state.update(local)
    }

    private fun send(ctrl: Ctrl, arg: Int, local: (DeviceState) -> DeviceState) {
        if (isDemo()) { _state.update(local); return }
        val a = api; val sid = serverId()
        when {
            bleReady() -> {
                applyLocal(local)             // iyimser; cihaz durumu gelince duzelir
                viewModelScope.launch {
                    if (!ble.sendCtrl(ctrl.code, arg)) _message.value = "Komut gönderilemedi (Bluetooth)."
                }
            }
            a != null && sid != null && _remote.value?.online == true -> {
                if (_remote.value?.remoteControl != true) {
                    _message.value = "Cihaz yazılımı uzaktan komutu henüz desteklemiyor. Yakındayken Bluetooth ile kullanabilirsin."
                    return
                }
                applyLocal(local)
                viewModelScope.launch {
                    try { a.command(sid, ctrl.code, arg) } catch (e: ApiException) { _message.value = e.message }
                }
            }
            else -> _message.value = "Cihaza bağlı değil."
        }
    }

    fun setPower(on: Boolean) = send(Ctrl.POWER, if (on) 1 else 0) { it.copy(power = on) }
    fun setSpeed(s: Speed) = send(Ctrl.SPEED, s.code) { it.copy(speed = s) }   // gece modu acik kalir
    fun setNight(on: Boolean) = send(Ctrl.NIGHT, if (on) 1 else 0) {
        // Geceye girince cihaz WHISPER olur; cikista hizi cihazdan gelen durum belirler
        if (on) it.copy(night = true, speed = Speed.WHISPER) else it.copy(night = false)
    }
    fun setLock(on: Boolean) = send(Ctrl.LOCK, if (on) 1 else 0) { it.copy(keyLock = on) }
    fun setUv(on: Boolean) = send(Ctrl.UV, if (on) 1 else 0) { it.copy(uvOn = on) }
    fun setTimer(h: Int) = send(Ctrl.TIMER, h) { it.copy(timerHours = h, timerLeftMin = h * 60) }
    fun resetFilter(carbon: Boolean, hepa: Boolean, uv: Boolean) {
        val arg = (if (carbon) 1 else 0) or (if (hepa) 2 else 0) or (if (uv) 4 else 0)
        send(Ctrl.FILTER_RESET, arg) {
            it.copy(
                carbonPct = if (carbon) 100 else it.carbonPct,
                hepaPct = if (hepa) 100 else it.hepaPct,
                uvPct = if (uv) 100 else it.uvPct,
                uvExpired = if (uv) false else it.uvExpired,
            )
        }
    }

    fun sendWifi(ssid: String, pass: String, done: (Boolean, String) -> Unit) {
        viewModelScope.launch {
            val ok = try { ble.writeWifi(ssid, pass) } catch (e: IllegalArgumentException) {
                done(false, e.message ?: "Geçersiz bilgi"); return@launch
            }
            if (!ok) { done(false, "WiFi bilgisi cihaza yazılamadı."); return@launch }
            // ESP baglanmayi dener; sonucu A003[13] ve WiFi bayragi gosterir
            repeat(20) {
                delay(1500)
                val st = ble.refreshStatus()
                if (st != null && st.lastWifiResult != 0xFF) {
                    if (st.lastWifiResult == 0) { done(true, "Cihaz WiFi bilgisini aldı."); return@launch }
                    done(false, "ESP hata kodu ${st.lastWifiResult}"); return@launch
                }
            }
            done(true, "Bilgi gönderildi; cihazın bağlanması biraz sürebilir.")
        }
    }

    // ---------------- guncelleme onayi ----------------

    fun approveUpdate() {
        val u = _update.value ?: return
        val a = api; val sid = serverId()
        if (isDemo() || a == null || sid == null) {
            if (!isDemo()) { _message.value = "Güncelleme onayı için uzaktan erişim gerekli. Cihaz WiFi'a bağlanınca kendiliğinden açılır."; return }
            viewModelScope.launch {
                for (st in listOf(UpdateStage.APPROVED, UpdateStage.DOWNLOADING, UpdateStage.INSTALLING_CC, UpdateStage.INSTALLING_GD, UpdateStage.DONE)) {
                    _update.value = u.copy(stage = st)
                    delay(1800)
                }
            }
            return
        }
        viewModelScope.launch {
            try {
                val now = a.approve(sid, u.seq)
                approvedSeq = u.seq
                _update.value = u.copy(stage = UpdateStage.APPROVED)
                _message.value = if (now) "Onaylandı. Cihaz şimdi indirmeye başlıyor."
                else "Onaylandı. Cihaz en geç bir saat içinde indirir (ya da yeniden açılınca)."
                applyUpdates(a.updates(sid))
            } catch (e: ApiException) { _message.value = e.message }
        }
    }

    fun postponeUpdate() {
        val u = _update.value ?: return
        val a = api; val sid = serverId()
        if (a == null || sid == null) {
            _message.value = "Güncelleme 24 saat ertelendi."
            _update.value = null
            return
        }
        viewModelScope.launch {
            try {
                a.postpone(sid, u.seq)
                postponedSeq = u.seq
                _update.value = null
                _message.value = "Güncelleme 24 saat ertelendi."
            } catch (e: ApiException) { _message.value = e.message }
        }
    }
}
