package ca.cgagnier.wlednativeandroid.ui.device

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import ca.cgagnier.wlednativeandroid.model.Device
import ca.cgagnier.wlednativeandroid.model.FavoriteEffect
import ca.cgagnier.wlednativeandroid.model.wledapi.BootConfig
import ca.cgagnier.wlednativeandroid.model.wledapi.JsonPost
import ca.cgagnier.wlednativeandroid.model.wledapi.Nightlight
import ca.cgagnier.wlednativeandroid.model.wledapi.Segment
import ca.cgagnier.wlednativeandroid.model.wledapi.State
import ca.cgagnier.wlednativeandroid.model.wledapi.WledConfig
import ca.cgagnier.wlednativeandroid.repository.FavoriteEffectDao
import ca.cgagnier.wlednativeandroid.service.DeviceConnectionManager
import ca.cgagnier.wlednativeandroid.service.api.DeviceApiFactory
import ca.cgagnier.wlednativeandroid.service.websocket.DeviceWithState
import ca.cgagnier.wlednativeandroid.ui.create.CustomGraphicFavorite
import ca.cgagnier.wlednativeandroid.ui.create.CustomGraphicStore
import ca.cgagnier.wlednativeandroid.ui.create.customGraphicFileName
import ca.cgagnier.wlednativeandroid.ui.create.graphicSpeedFraction
import ca.cgagnier.wlednativeandroid.ui.effects.AudioSpiral
import ca.cgagnier.wlednativeandroid.ui.effects.CUSTOM_PALETTE_ID_BASE
import ca.cgagnier.wlednativeandroid.ui.effects.EffectCatalog
import ca.cgagnier.wlednativeandroid.ui.effects.EffectInfo
import ca.cgagnier.wlednativeandroid.ui.effects.EffectMood
import ca.cgagnier.wlednativeandroid.ui.effects.FourColorPalette
import ca.cgagnier.wlednativeandroid.ui.effects.FrequencyPixels
import ca.cgagnier.wlednativeandroid.ui.effects.PaletteCatalog
import ca.cgagnier.wlednativeandroid.ui.effects.PaletteTemplate
import ca.cgagnier.wlednativeandroid.ui.effects.PaletteTemplateStore
import ca.cgagnier.wlednativeandroid.ui.effects.SonicPulse
import ca.cgagnier.wlednativeandroid.ui.effects.SpectrumLamp
import ca.cgagnier.wlednativeandroid.ui.effects.StageLight
import ca.cgagnier.wlednativeandroid.ui.effects.TriBreath
import ca.cgagnier.wlednativeandroid.ui.effects.TriColorPalette
import ca.cgagnier.wlednativeandroid.ui.effects.buildEffectSegment
import ca.cgagnier.wlednativeandroid.ui.effects.buildPaletteFileJson
import ca.cgagnier.wlednativeandroid.ui.effects.packRgb
import ca.cgagnier.wlednativeandroid.ui.effects.unpackRgb
import ca.cgagnier.wlednativeandroid.ui.isle.SelectedDeviceStore
import ca.cgagnier.wlednativeandroid.util.CHANNEL_MAX
import ca.cgagnier.wlednativeandroid.util.normalizedToBrightnessChannel
import ca.cgagnier.wlednativeandroid.util.normalizedToChannel
import co.touchlab.kermit.Logger
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.async
import kotlinx.coroutines.awaitAll
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asSharedFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.supervisorScope
import kotlinx.coroutines.withContext

private const val TAG = "DeviceHomeViewModel"
private val logger = Logger.withTag(TAG)

private const val FAVORITES_SUBSCRIPTION_TIMEOUT_MS = 5_000L
private const val NIGHTLIGHT_MODE_FADE = 1
private const val NIGHTLIGHT_TARGET_BRIGHTNESS_OFF = 0

/** 自定义参数 c3 的取值上限（固件 metadata 里 c3 只有 0..31，其余通道 0..255）。 */
private const val CUSTOM3_MAX = 31

/** 保存开机预设前等固件应用段落补丁的间隔。 */
private const val BOOT_PRESET_APPLY_DELAY_MS = 500L

/** 百分比换算成 0..1 比例的除数。 */
private const val PERCENT_DIVISOR = 100f

/**
 * 睡眠夜灯配方：纯色 + 暖黄 + 低亮度。
 *
 * 「睡眠夜灯」不再是灯效分类，只是一个一键参数组合，所以效果与调色板按名字反查，
 * 不写死 id。
 */
private const val SLEEP_LIGHT_EFFECT_NAME = "Solid"
private const val SLEEP_LIGHT_PALETTE_NAME = "Default"
private const val SLEEP_LIGHT_COLOR = 0xFFB46B

/**
 * 睡眠夜灯的目标亮度（滑杆比例）。
 *
 * 亮度滑杆走感知曲线（见 `normalizedToBrightnessChannel`），25% 约等于 `bri 12`，
 * 比原来的线性 51 暗得多，符合「夜灯要足够暗」的预期。
 */
private const val SLEEP_LIGHT_BRIGHTNESS_NORMALIZED = 0.25f

/** 定时关灯的一次操作结果，用于给用户明确反馈。 */
sealed interface NightlightEvent {
    data class Started(val minutes: Int) : NightlightEvent

    data object Cancelled : NightlightEvent

    /** 指令没写进连接（设备离线或 WebSocket 未连上）。 */
    data object Failed : NightlightEvent

    /**
     * 指令已发出，但灯是关闭状态。
     *
     * 固件在 `bri == tbri` 时会立刻清掉夜灯，所以灯关着时设定时不会生效 —— 必须如实告知用户。
     */
    data object LightOff : NightlightEvent
}

/** 调用手机里保存的多色模板的结果。 */
sealed interface PaletteTemplateEvent {
    data class Applied(val name: String) : PaletteTemplateEvent

    /** 模板色标没能写进设备（离线、上传被关闭或段落补丁失败）。 */
    data object Failed : PaletteTemplateEvent
}

/** 设置「开机默认灯效」的结果。 */
sealed interface BootEffectEvent {
    data class Saved(val name: String) : BootEffectEvent

    /** [detail] 是失败细节（HTTP 码或异常类型），界面拼在提示后便于定位。 */
    data class Failed(val detail: String? = null) : BootEffectEvent
}

/** WLED 颜色槽位数量（主色 / 次色 / 第三色）。 */
private const val COLOR_SLOT_COUNT = 3

/**
 * 首页快捷卡片的一项。
 *
 * 普通灯效带 [FavoriteEffect] 快照；「动态字幕」下则是本地收藏的自定义图文。
 */
sealed interface QuickCardItem {
    data class EffectCard(val effect: EffectInfo, val favorite: FavoriteEffect?) : QuickCardItem

    data class GraphicCard(val graphic: CustomGraphicFavorite) : QuickCardItem
}

/**
 * 首页（设备）：电源、亮度、三个律动模式 + 睡眠夜灯、快捷卡片、多灯同步、定时关灯。
 *
 * 所有下发都走 WebSocket 的 [`seg` 补丁]，不会覆盖其它段落。
 */
class DeviceHomeViewModel(
    private val deviceConnectionManager: DeviceConnectionManager,
    private val favoriteEffectDao: FavoriteEffectDao,
    private val selectedDeviceStore: SelectedDeviceStore,
    private val deviceApiFactory: DeviceApiFactory,
    private val paletteTemplateStore: PaletteTemplateStore,
    private val customGraphicStore: CustomGraphicStore,
) : ViewModel() {

    val devices: StateFlow<List<DeviceWithState>> = deviceConnectionManager.allDevicesWithState

    val selectedMacAddress: StateFlow<String?> = selectedDeviceStore.macAddress

    val favorites: StateFlow<List<FavoriteEffect>> = favoriteEffectDao.observeAll()
        .stateIn(
            scope = viewModelScope,
            started = SharingStarted.WhileSubscribed(FAVORITES_SUBSCRIPTION_TIMEOUT_MS),
            initialValue = emptyList(),
        )

    private val _mood = MutableStateFlow(EffectMood.AURORA)
    val mood: StateFlow<EffectMood> = _mood.asStateFlow()

    /**
     * 「睡眠夜灯」胶囊的选中态。
     *
     * 夜灯不是 [EffectMood] 的一种（它下发的是纯色 + 暖光参数），
     * 单独记一个布尔值，点其它胶囊或快捷灯效时清除。
     */
    private val _sleepLightSelected = MutableStateFlow(false)
    val sleepLightSelected: StateFlow<Boolean> = _sleepLightSelected.asStateFlow()

    /**
     * 多灯同步开关。
     *
     * 存在 [SelectedDeviceStore] 里而不是本 ViewModel 的私有状态 —— 它是设备级偏好，
     * 「灯效库」点灯效时也要跟随，否则开了同步却只有当前这台灯在变。
     */
    val syncEnabled: StateFlow<Boolean> = selectedDeviceStore.syncEnabled

    private val _nightlightEvents = MutableSharedFlow<NightlightEvent>(extraBufferCapacity = 4)

    /** 定时关灯的操作结果，界面用它弹 Toast，避免「点完什么都没发生」。 */
    val nightlightEvents: SharedFlow<NightlightEvent> = _nightlightEvents.asSharedFlow()

    /** 手机本地保存的多色模板，设备页调色板里预览、调用。 */
    val paletteTemplates: StateFlow<List<PaletteTemplate>> = paletteTemplateStore.templates

    /** 手机本地收藏的自定义图文，「动态字幕」胶囊下作为快捷卡片展示。 */
    val customGraphics: StateFlow<List<CustomGraphicFavorite>> = customGraphicStore.favorites

    /** 每台设备分配到的模板槽位（用于判断哪个模板当前被选中）。 */
    val paletteSlots: StateFlow<Map<String, Map<String, Int>>> = paletteTemplateStore.slots

    private val _paletteEvents = MutableSharedFlow<PaletteTemplateEvent>(extraBufferCapacity = 4)

    /** 调用多色模板的结果，界面用它弹 Toast。 */
    val paletteEvents: SharedFlow<PaletteTemplateEvent> = _paletteEvents.asSharedFlow()

    private val _bootEffectEvents = MutableSharedFlow<BootEffectEvent>(extraBufferCapacity = 4)

    /** 设置开机默认灯效的结果，界面用它弹 Toast。 */
    val bootEffectEvents: SharedFlow<BootEffectEvent> = _bootEffectEvents.asSharedFlow()

    fun selectDevice(macAddress: String?) = selectedDeviceStore.select(macAddress)

    fun deleteDevice(device: Device) {
        if (selectedDeviceStore.macAddress.value == device.macAddress) {
            selectedDeviceStore.select(null)
        }
        viewModelScope.launch { deviceConnectionManager.deleteDevice(device) }
    }

    fun selectMood(mood: EffectMood) {
        _sleepLightSelected.value = false
        _mood.value = mood
    }

    /**
     * 让律动模式跟随设备当前灯效。
     *
     * 固件没有 mood 概念，分类由 [EffectCatalog] 决定；从灯效库或快捷卡片切到
     * 音律灯效时，设备页的律动胶囊要同步高亮「音乐律动」，而不是停在幻彩极光。
     */
    fun syncMoodWithEffect(effectId: Int?) {
        val target = effectId?.let { EffectCatalog.find(it)?.mood } ?: return
        if (_mood.value != target) _mood.value = target
    }

    fun setSyncEnabled(enabled: Boolean) {
        selectedDeviceStore.setSyncEnabled(enabled)
    }

    fun setPower(device: DeviceWithState, isOn: Boolean) = broadcast(device) { mac ->
        deviceConnectionManager.setPower(mac, isOn)
    }

    fun setBrightness(device: DeviceWithState, brightness: Int) = broadcast(device) { mac ->
        deviceConnectionManager.setBrightness(mac, brightness.coerceIn(0, CHANNEL_MAX))
    }

    /** 灯效速度（`seg.sx`）。 */
    fun setSpeed(device: DeviceWithState, speed: Int) = broadcast(device) { mac ->
        deviceConnectionManager.sendSegmentPatch(mac) {
            it.copy(effectSpeed = speed.coerceIn(0, CHANNEL_MAX))
        }
    }

    /** 自定义参数 c1/c2/c3（index 0/1/2）。 */
    fun setCustom(device: DeviceWithState, index: Int, value: Int) = broadcast(device) { mac ->
        deviceConnectionManager.sendSegmentPatch(mac) {
            when (index) {
                0 -> it.copy(custom1 = value.coerceIn(0, CHANNEL_MAX))
                1 -> it.copy(custom2 = value.coerceIn(0, CHANNEL_MAX))
                else -> it.copy(custom3 = value.coerceIn(0, CUSTOM3_MAX))
            }
        }
    }

    /** 开关参数 o1/o2/o3（index 0/1/2）。 */
    fun setCheck(device: DeviceWithState, index: Int, value: Boolean) = broadcast(device) { mac ->
        deviceConnectionManager.sendSegmentPatch(mac) {
            when (index) {
                0 -> it.copy(check1 = value)
                1 -> it.copy(check2 = value)
                else -> it.copy(check3 = value)
            }
        }
    }

    /** 灯效强度（`seg.ix`）。 */
    fun setIntensity(device: DeviceWithState, intensity: Int) = broadcast(device) { mac ->
        deviceConnectionManager.sendSegmentPatch(mac) {
            it.copy(effectIntensity = intensity.coerceIn(0, CHANNEL_MAX))
        }
    }

    /**
     * 调色板（`seg.pal`）。
     *
     * id 取自 [ca.cgagnier.wlednativeandroid.ui.effects.PaletteCatalog]，
     * 不在业务代码里写死 —— 固件插一个调色板，后面所有 id 都会前移。
     */
    fun setPalette(device: DeviceWithState, palette: Int) = broadcast(device) { mac ->
        deviceConnectionManager.sendSegmentPatch(mac) {
            it.copy(palette = palette.coerceIn(0, CHANNEL_MAX))
        }
    }

    /**
     * 调用手机本地保存的多色模板。
     *
     * 模板不存在设备里：先把色标上传成这台设备的自定义调色板（`/paletteN.json`），
     * 再把 `seg.pal` 指到对应 id。槽位按「设备 + 模板」记忆，同一模板重复点用不会
     * 反复占用新的调色板槽位。
     */
    fun applyPaletteTemplate(device: DeviceWithState, template: PaletteTemplate) {
        viewModelScope.launch {
            val payload = buildPaletteFileJson(template.colors).toByteArray()
            val applied = targets(device).map { mac ->
                val target = devices.value.firstOrNull { it.device.macAddress == mac } ?: device
                val slot = paletteTemplateStore.allocateSlot(
                    macAddress = mac,
                    templateId = template.id,
                    deviceCustomPaletteCount = target.stateInfo?.info?.customPaletteCount,
                )
                val uploaded = withContext(Dispatchers.IO) {
                    runCatching {
                        val api = deviceApiFactory.create(target.device)
                        api.uploadFile(payload, "palette$slot.json")
                    }.getOrNull()?.let { it.code in 200..299 } == true
                }
                if (!uploaded) return@map false
                deviceConnectionManager.sendSegmentPatch(mac) {
                    it.copy(palette = (CUSTOM_PALETTE_ID_BASE - slot).coerceAtLeast(0))
                }
            }
            _paletteEvents.emit(
                if (applied.any { it }) {
                    PaletteTemplateEvent.Applied(template.name)
                } else {
                    PaletteTemplateEvent.Failed
                },
            )
        }
    }

    /**
     * 设置主色，保留次色与第三色。
     *
     * WLED 的颜色是 `[[r,g,b], ...]`，这里始终补齐成三个槽位，
     * 避免设备端沿用上一次的旧值。
     */
    fun setPrimaryColor(device: DeviceWithState, packedRgb: Int) {
        val current = currentSegment(device)?.colors.orEmpty()
        val rebuilt = buildList {
            add(packedRgb.unpackRgb())
            for (slot in 1 until COLOR_SLOT_COUNT) {
                add(current.getOrNull(slot) ?: listOf(0, 0, 0))
            }
        }
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) { it.copy(colors = rebuilt) }
        }
    }

    /**
     * 频谱像素：设置第 [band] 个频段的颜色。
     *
     * 前 3 个频段写入 `col[0..2]`；第 4 个频段写入 `c1/c2/c3`（RGB777），
     * 与固件 `mode_freqpixels()` 的解包约定保持一致。
     */
    fun setFrequencyColor(device: DeviceWithState, band: Int, packedRgb: Int) {
        if (band !in 0 until FrequencyPixels.BAND_COUNT) return
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) { segment ->
                if (band >= COLOR_SLOT_COUNT) {
                    val (c1, c2, c3) = FrequencyPixels.packBand4(packedRgb)
                    segment.copy(custom1 = c1, custom2 = c2, custom3 = c3)
                } else {
                    val colors = List(COLOR_SLOT_COUNT) { slot ->
                        if (slot == band) {
                            packedRgb.unpackRgb()
                        } else {
                            segment.colors?.getOrNull(slot) ?: listOf(0, 0, 0)
                        }
                    }
                    segment.copy(colors = colors)
                }
            }
        }
    }

    /** 频谱像素：应用一套四色模板。 */
    fun applyFrequencyPalette(device: DeviceWithState, palette: FourColorPalette) {
        if (palette.colors.size != FrequencyPixels.BAND_COUNT) return
        val colors = palette.colors.take(COLOR_SLOT_COUNT).map { it.unpackRgb() }
        val (c1, c2, c3) = FrequencyPixels.packBand4(palette.colors[FrequencyPixels.BAND_COUNT - 1])
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) {
                it.copy(colors = colors, custom1 = c1, custom2 = c2, custom3 = c3)
            }
        }
    }

    /**
     * 三频呼吸：设置第 [band] 个频段（0=低频，1=中频，2=高频）的颜色。
     *
     * 颜色写入 `col[0..2]`，与固件 `mode_tribreath()` 的取色顺序一致。
     */
    fun setTriBreathColor(device: DeviceWithState, band: Int, packedRgb: Int) {
        if (band !in 0 until TriBreath.BAND_COUNT) return
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) { segment ->
                val colors = List(COLOR_SLOT_COUNT) { slot ->
                    if (slot == band) {
                        packedRgb.unpackRgb()
                    } else {
                        segment.colors?.getOrNull(slot) ?: listOf(0, 0, 0)
                    }
                }
                segment.copy(colors = colors)
            }
        }
    }

    /** 三频呼吸：应用一套三色模板。 */
    fun applyTriBreathPalette(device: DeviceWithState, palette: TriColorPalette) {
        if (palette.colors.size != TriBreath.BAND_COUNT) return
        val colors = palette.colors.map { it.unpackRgb() }
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) {
                it.copy(colors = colors)
            }
        }
    }

    /**
     * 舞台灯：设置关联的频段掩码（`custom1` 的 bit0..2，至少保留一个频段）。
     *
     * 固件按掩码逐频段触发爆闪，掩码为 0 时回落到默认低频。
     */
    fun setStageBands(device: DeviceWithState, mask: Int) {
        val normalized = mask and StageLight.ALL_BANDS_MASK
        if (normalized == 0) return
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) {
                it.copy(custom1 = normalized)
            }
        }
    }

    /**
     * 舞台灯：设置第 [band] 个频段（0=低频，1=中频，2=高频）的爆闪颜色。
     *
     * 颜色写入 `col[0..2]`，与固件 `mode_stagelight()` 的取色顺序一致。
     */
    fun setStageBandColor(device: DeviceWithState, band: Int, packedRgb: Int) {
        if (band !in 0 until StageLight.BAND_COUNT) return
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) { segment ->
                val colors = List(COLOR_SLOT_COUNT) { slot ->
                    if (slot == band) {
                        packedRgb.unpackRgb()
                    } else {
                        segment.colors?.getOrNull(slot) ?: listOf(0, 0, 0)
                    }
                }
                segment.copy(colors = colors)
            }
        }
    }

    /**
     * 声波脉冲：设置关联的频段掩码（`custom1` 的 bit0..2，至少保留一个频段）。
     *
     * 固件只对已关联频段做波峰检测，掩码为 0 时回落为默认低频。
     */
    fun setSonicBands(device: DeviceWithState, mask: Int) {
        val normalized = mask and SonicPulse.ALL_BANDS_MASK
        if (normalized == 0) return
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) {
                it.copy(custom1 = normalized)
            }
        }
    }

    /**
     * 声波脉冲：设置第 [band] 个频段（0=低频，1=中频，2=高频）的声波颜色。
     *
     * 颜色写入 `col[0..2]`，与固件 `mode_sonicpulse()` 的取色顺序一致。
     */
    fun setSonicBandColor(device: DeviceWithState, band: Int, packedRgb: Int) {
        if (band !in 0 until SonicPulse.BAND_COUNT) return
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) { segment ->
                val colors = List(COLOR_SLOT_COUNT) { slot ->
                    if (slot == band) {
                        packedRgb.unpackRgb()
                    } else {
                        segment.colors?.getOrNull(slot) ?: listOf(0, 0, 0)
                    }
                }
                segment.copy(colors = colors)
            }
        }
    }

    /**
     * 音频螺旋：设置第 [chain] 条主链（0=A，1=B）的颜色。
     *
     * 颜色写入 `col[0..1]`，与固件 `mode_audiospiral()` 的取色顺序一致。
     */
    fun setAudioSpiralColor(device: DeviceWithState, chain: Int, packedRgb: Int) {
        if (chain !in 0 until AudioSpiral.CHAIN_COUNT) return
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) { segment ->
                val colors = List(COLOR_SLOT_COUNT) { slot ->
                    if (slot == chain) {
                        packedRgb.unpackRgb()
                    } else {
                        segment.colors?.getOrNull(slot) ?: listOf(0, 0, 0)
                    }
                }
                segment.copy(colors = colors)
            }
        }
    }

    /**
     * 频谱灯：设置第 [band] 个频段（0=低频，1=中频，2=高频）的颜色。
     *
     * 颜色写入 `col[0..2]`，与固件 `mode_spectrumlamp()` 的取色顺序一致。
     */
    fun setSpectrumLampColor(device: DeviceWithState, band: Int, packedRgb: Int) {
        if (band !in 0 until SpectrumLamp.BAND_COUNT) return
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) { segment ->
                val colors = List(COLOR_SLOT_COUNT) { slot ->
                    if (slot == band) {
                        packedRgb.unpackRgb()
                    } else {
                        segment.colors?.getOrNull(slot) ?: listOf(0, 0, 0)
                    }
                }
                segment.copy(colors = colors)
            }
        }
    }

    /**
     * 应用灯效。
     *
     * 参数来源的优先级由 [buildEffectSegment] 统一决定：收藏快照 > 精选配方 > 设备当前值。
     * [favorite] 非空时是这张卡片的收藏记录，会**连同收藏时存下的速度、强度、
     * 调色板与三色一起恢复** —— 否则收藏就只是个书签，调不出收藏当时的观感。
     */
    fun applyEffect(device: DeviceWithState, effectId: Int, favorite: FavoriteEffect? = null) {
        _sleepLightSelected.value = false
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) { segment ->
                buildEffectSegment(segment, effectId, favorite)
            }
        }
    }

    /**
     * 把某个灯效设为「开机默认灯效」。
     *
     * 固件的 `def.ps` 只认预设编号，所以这里先把当前段落的灯效/参数写进设备，
     * 再用 `psave` 固化成 [BOOT_PRESET_ID] 号预设，最后把 `def.ps` 指向它。
     * 写配置时 `rb=false`：开机预设只在下次上电时生效，不需要立刻重启设备。
     */
    fun setBootEffect(device: DeviceWithState, effectId: Int, favorite: FavoriteEffect?) {
        viewModelScope.launch {
            val target = devices.value.firstOrNull { it.device.macAddress == device.device.macAddress } ?: device
            val mac = target.device.macAddress
            val name = favorite?.effectName
                ?: EffectCatalog.find(effectId)?.nameZh
                ?: target.device.displayNameForBoot()
            val applied = deviceConnectionManager.sendSegmentPatch(mac) { segment ->
                buildEffectSegment(segment, effectId, favorite)
            }
            if (!applied) {
                _bootEffectEvents.emit(BootEffectEvent.Failed("offline"))
                return@launch
            }
            // 给固件一点时间把段落补丁应用到运行状态，再保存预设
            delay(BOOT_PRESET_APPLY_DELAY_MS)
            val api = deviceApiFactory.create(target.device)
            val saveResult = runCatching {
                api.postJson(JsonPost(savePresetId = BOOT_PRESET_ID, presetName = name, verbose = false))
            }
            if (saveResult.getOrNull()?.code !in 200..299) {
                _bootEffectEvents.emit(BootEffectEvent.Failed(saveResult.failureDetail()))
                return@launch
            }
            val configResult = runCatching {
                api.postConfig(
                    WledConfig(
                        def = BootConfig(presetId = BOOT_PRESET_ID),
                        rb = false,
                    ),
                )
            }
            _bootEffectEvents.emit(
                if (configResult.getOrNull()?.code in 200..299) {
                    BootEffectEvent.Saved(name)
                } else {
                    BootEffectEvent.Failed(configResult.failureDetail())
                },
            )
        }
    }

    private fun ca.cgagnier.wlednativeandroid.model.Device.displayNameForBoot(): String =
        customName.ifBlank { originalName }.ifBlank { "WLED" }

    /**
     * 调用一条本地收藏的自定义图文：先把 GIF 上传到目标设备，再切到 `Image` 播放。
     *
     * 上传文件名由 GIF 内容推导（与创作页投送一致），因此同一份收藏在任何设备上
     * 都落到同一个文件名，重复调用也能触发固件重新加载。
     */
    fun applyCustomGraphic(device: DeviceWithState, graphic: CustomGraphicFavorite) {
        _sleepLightSelected.value = false
        _mood.value = EffectMood.TEXT
        viewModelScope.launch {
            val bytes = withContext(Dispatchers.IO) { customGraphicStore.readGif(graphic) } ?: return@launch
            val imageId = EffectCatalog.byName("Image")?.id ?: return@launch
            val fileName = customGraphicFileName(bytes)
            val speed = normalizedToChannel(graphicSpeedFraction(graphic.speedPercent / PERCENT_DIVISOR))
            // 并行上传：串行时一台慢/离线灯堵住其余灯的图文切换。
            supervisorScope {
                targets(device).map { mac ->
                    async {
                        // 单台完整流程兜底：只包上传时 sendSegmentPatch
                        // 抛异常仍会让 awaitAll 抛、整批结果丢失。
                        // supervisorScope 只隔离取消，不吞 Deferred 异常。
                        // 失败记日志（MAC+阶段+异常），不静默吞掉。
                        var stage = "find target"
                        try {
                            val target = devices.value
                                .firstOrNull { it.device.macAddress == mac }
                            if (target == null) {
                                logger.w { "Skip custom graphic for $mac: target device not found" }
                                return@async
                            }
                            stage = "upload"
                            val uploaded = deviceApiFactory.create(target.device)
                                .uploadFile(bytes, fileName)
                            if (uploaded.code !in 200..299) {
                                // HTTP 非 2xx 不抛异常，不记日志就无据可查
                                logger.e {
                                    "Failed to apply custom graphic to $mac at stage: upload, HTTP ${uploaded.code}"
                                }
                            } else {
                                stage = "switch effect"
                                deviceConnectionManager.sendSegmentPatch(mac) { segment ->
                                    segment.copy(
                                        effect = imageId,
                                        name = fileName,
                                        effectSpeed = speed,
                                        // 同创作页投送：清段落方向标志，防图文上下颠倒
                                        isReversed = false,
                                        isMirrored = false,
                                        isReversedY = false,
                                        isMirroredY = false,
                                        isTransposed = false,
                                    )
                                }
                            }
                        } catch (e: CancellationException) {
                            throw e
                        } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
                            // 单台失败不影响其余灯，与上传失败同等对待
                            logger.e(e) { "Failed to apply custom graphic to $mac at stage: $stage" }
                        }
                    }
                }.awaitAll()
            }
        }
    }

    /** 从收藏里移除一条自定义图文（快捷卡片上的星标）。 */
    fun removeCustomGraphic(graphic: CustomGraphicFavorite) {
        customGraphicStore.remove(graphic.id)
    }

    /**
     * 收藏 / 取消收藏。收藏时连当前段落的速度、强度、调色板、三色一起存，
     * 以后调出来才能复现同一套观感，而不只是同一个效果 id。
     */
    fun toggleFavorite(device: DeviceWithState, effect: EffectInfo) {
        viewModelScope.launch {
            val existing = favoriteEffectDao.findByEffectId(effect.id)
            if (existing != null) {
                favoriteEffectDao.delete(existing)
                return@launch
            }
            val segment = currentSegment(device)
            favoriteEffectDao.insert(
                FavoriteEffect(
                    effectId = effect.id,
                    effectName = effect.nameZh,
                    speed = segment?.effectSpeed,
                    intensity = segment?.effectIntensity,
                    palette = segment?.palette,
                    color1 = segment?.colors?.getOrNull(0)?.packRgb(),
                    color2 = segment?.colors?.getOrNull(1)?.packRgb(),
                    color3 = segment?.colors?.getOrNull(2)?.packRgb(),
                ),
            )
        }
    }

    /**
     * 睡眠夜灯：一键切到低亮度温馨暖光。
     *
     * 只下发一组参数（纯色 + 暖黄 + 低亮度），之后亮度滑杆与色板仍然可调，
     * 不需要为它单独做一个灯效分类。
     */
    fun startSleepLight(device: DeviceWithState) {
        _sleepLightSelected.value = true
        val solid = EffectCatalog.byName(SLEEP_LIGHT_EFFECT_NAME)
        val palette = PaletteCatalog.byName(SLEEP_LIGHT_PALETTE_NAME)
        val colors = listOf(
            SLEEP_LIGHT_COLOR.unpackRgb(),
        ) + List(COLOR_SLOT_COUNT - 1) { listOf(0, 0, 0) }
        broadcast(device) { mac ->
            deviceConnectionManager.sendSegmentPatch(mac) { segment ->
                segment.copy(
                    effect = solid?.id ?: segment.effect,
                    palette = palette?.id ?: segment.palette,
                    colors = colors,
                )
            }
            deviceConnectionManager.setBrightness(
                mac,
                normalizedToBrightnessChannel(SLEEP_LIGHT_BRIGHTNESS_NORMALIZED),
            )
            deviceConnectionManager.setPower(mac, true)
        }
    }

    /** 定时关灯：[minutes] 分钟后淡出熄灭。 */
    fun startNightlight(device: DeviceWithState, minutes: Int) {
        // 灯关着时固件会立刻清掉夜灯（bri 与目标亮度相等），此时必须先告知用户，
        // 否则又是一次「点了没反应」。
        val lightWasOn = device.stateInfo?.state?.isOn == true
        viewModelScope.launch {
            // supervisorScope + 逐台兜底：一台抛异常不能取消其余
            // 灯的下发，也不能让整批结果丢失。
            val delivered = supervisorScope {
                targets(device).map { mac ->
                    async { runCatchingNonCancellation { sendNightlight(mac, minutes) } }
                }.awaitAll()
            }
            _nightlightEvents.emit(
                when {
                    delivered.isEmpty() || delivered.any { !it } -> NightlightEvent.Failed
                    !lightWasOn -> NightlightEvent.LightOff
                    else -> NightlightEvent.Started(minutes)
                },
            )
        }
    }

    fun cancelNightlight(device: DeviceWithState) {
        viewModelScope.launch {
            // 与 startNightlight 一致并行下发：串行时一台等重连
            // 会堵住其余灯的取消，同步观感错拍。
            val delivered = supervisorScope {
                targets(device).map { mac ->
                    async {
                        runCatchingNonCancellation {
                            deviceConnectionManager.sendState(
                                mac,
                                State(nightlight = Nightlight(isOn = false)),
                            )
                        }
                    }
                }.awaitAll()
            }
            _nightlightEvents.emit(
                if (delivered.isEmpty() || delivered.any { !it }) {
                    NightlightEvent.Failed
                } else {
                    NightlightEvent.Cancelled
                },
            )
        }
    }

    private suspend fun sendNightlight(mac: String, minutes: Int): Boolean = deviceConnectionManager.sendState(
        mac,
        State(
            nightlight = Nightlight(
                isOn = true,
                duration = minutes,
                fade = true,
                mode = NIGHTLIGHT_MODE_FADE,
                targetBrightness = NIGHTLIGHT_TARGET_BRIGHTNESS_OFF,
            ),
        ),
    )

    /** 单台下发兜底：异常记为失败，取消必须重抛。 */
    private suspend fun runCatchingNonCancellation(block: suspend () -> Boolean): Boolean = try {
        block()
    } catch (e: CancellationException) {
        throw e
    } catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
        // 单台下发失败记日志，不静默吞掉；调用方仍按失败汇总结果
        logger.e(e) { "Device command failed" }
        false
    }

    private fun broadcast(device: DeviceWithState, action: suspend (String) -> Boolean) {
        viewModelScope.launch {
            // 并行下发：一台灯等重连（sendState 最长等 2 秒）不应
            // 堵住其余灯，同步指令要同拍到达。
            supervisorScope {
                targets(device).map { mac ->
                    async { runCatchingNonCancellation { action(mac) } }
                }.awaitAll()
            }
        }
    }

    private fun targets(device: DeviceWithState): List<String> = if (selectedDeviceStore.syncEnabled.value) {
        // 当前设备即使暂时离线也要包含（sendState 会触发重连），
        // 旧写法只取在线设备会静默丢弃给当前灯的指令。
        (
            listOf(device.device.macAddress) +
                devices.value.filter { it.isOnline }.map { it.device.macAddress }
            ).distinct()
    } else {
        listOf(device.device.macAddress)
    }

    private fun currentSegment(device: DeviceWithState): Segment? = device.stateInfo?.state?.segment?.firstOrNull()

    /**
     * 首页 2×2 快捷卡片：先放该律动模式下已收藏的，不够四张再用该模式下最常用的补齐。
     * 这样首页永远只有 4 张，且优先呈现用户自己的选择。
     *
     * 收藏项带上收藏记录本身，点下去才能连参数一起恢复。
     */
    fun quickCards(
        favorites: List<FavoriteEffect>,
        mood: EffectMood,
        customGraphics: List<CustomGraphicFavorite> = emptyList(),
    ): List<QuickCardItem> {
        // 「动态字幕」没有灯效可补，只展示用户收藏的自定义图文。
        if (mood == EffectMood.TEXT) {
            return customGraphics.take(QUICK_CARD_COUNT).map { QuickCardItem.GraphicCard(it) }
        }
        val favoriteById = favorites.associateBy { it.effectId }
        val inMood = favorites.mapNotNull { fav ->
            EffectCatalog.find(fav.effectId)?.takeIf { !it.hidden }
                ?.let { QuickCardItem.EffectCard(it, fav) }
        }.filter { it.effect.mood == mood }
        if (inMood.size >= QUICK_CARD_COUNT) return inMood.take(QUICK_CARD_COUNT)
        val takenIds = inMood.map { it.effect.id }.toSet()
        val fillers = EffectCatalog.byMood(mood)
            .filter { it.isPopular && it.id !in takenIds }
            .ifEmpty { EffectCatalog.byMood(mood).filter { it.id !in takenIds } }
        return (inMood + fillers.map { QuickCardItem.EffectCard(it, favoriteById[it.id]) })
            .distinctBy { it.effect.id }
            .take(QUICK_CARD_COUNT)
    }

    companion object {
        private const val QUICK_CARD_COUNT = 4

        /** App 专用开机预设槽位，避免和用户手存的预设冲突。 */
        const val BOOT_PRESET_ID = 250
    }
}

/** 把写入失败整理成一句可展示的细节：HTTP 码优先，其次异常类型。 */
private fun <T> Result<ca.cgagnier.wlednativeandroid.service.api.ApiResponse<T>>.failureDetail(): String? {
    val response = getOrNull()
    if (response != null) return "HTTP ${response.code}"
    return exceptionOrNull()?.let { it::class.simpleName }
}
