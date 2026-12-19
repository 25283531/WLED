package ca.cgagnier.wlednativeandroid.service

import ca.cgagnier.wlednativeandroid.model.Branch
import ca.cgagnier.wlednativeandroid.model.Device
import ca.cgagnier.wlednativeandroid.model.wledapi.DeviceStateInfo
import ca.cgagnier.wlednativeandroid.model.wledapi.Segment
import ca.cgagnier.wlednativeandroid.model.wledapi.State
import ca.cgagnier.wlednativeandroid.repository.DeviceStore
import ca.cgagnier.wlednativeandroid.service.update.RepositoryIdResolver
import ca.cgagnier.wlednativeandroid.service.update.UpdateTagResolver
import ca.cgagnier.wlednativeandroid.service.update.getRepositoryFromInfo
import ca.cgagnier.wlednativeandroid.service.websocket.DeviceConnection
import ca.cgagnier.wlednativeandroid.service.websocket.DeviceConnectionFactory
import ca.cgagnier.wlednativeandroid.service.websocket.DeviceWithState
import ca.cgagnier.wlednativeandroid.service.websocket.WebsocketStatus
import ca.cgagnier.wlednativeandroid.shared.SynchronizedObject
import ca.cgagnier.wlednativeandroid.shared.currentTimeMillis
import ca.cgagnier.wlednativeandroid.shared.synchronized
import co.touchlab.kermit.Logger
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.IO
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.getAndUpdate
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

private const val TAG = "DeviceConnectionManager"
private val logger = Logger.withTag(TAG)

const val DEFAULT_BACKGROUND_PAUSE_DELAY_MS = 2_000L
const val DEFAULT_LAST_SEEN_PERSIST_INTERVAL_MS = 30_000L
const val DEFAULT_UPDATE_CHECK_CACHE_TTL_MS = 3_600_000L // 1 hour
const val DEFAULT_UPDATE_CHECK_RETRY_INTERVAL_MS = 60_000L // 1 minute

data class DeviceConnectionManagerConfig(
    val backgroundPauseDelayMs: Long = DEFAULT_BACKGROUND_PAUSE_DELAY_MS,
    val lastSeenPersistIntervalMs: Long = DEFAULT_LAST_SEEN_PERSIST_INTERVAL_MS,
    val updateCheckCacheTtlMs: Long = DEFAULT_UPDATE_CHECK_CACHE_TTL_MS,
    val updateCheckRetryIntervalMs: Long = DEFAULT_UPDATE_CHECK_RETRY_INTERVAL_MS,
)

/**
 * Shared coordinator managing real-time connections, optimistic commands,
 * targeted column persistence, and software update checks for WLED devices.
 */
@Suppress("LongParameterList")
class DeviceConnectionManager(
    private val store: DeviceStore,
    private val connectionFactory: DeviceConnectionFactory,
    private val connectivity: NetworkConnectivityManager,
    private val updateTagResolver: UpdateTagResolver,
    private val repositoryIdResolver: RepositoryIdResolver,
    coroutineScope: CoroutineScope,
    private val timeProvider: () -> Long = ::currentTimeMillis,
    backgroundDispatcher: CoroutineDispatcher = Dispatchers.Default,
    private val ioDispatcher: CoroutineDispatcher = Dispatchers.IO,
    private val config: DeviceConnectionManagerConfig = DeviceConnectionManagerConfig(),
) {
    private val managerScope = CoroutineScope(
        coroutineScope.coroutineContext +
            SupervisorJob(coroutineScope.coroutineContext[Job]) +
            backgroundDispatcher,
    )

    private val _allDevicesWithState = MutableStateFlow<List<DeviceWithState>>(emptyList())
    val allDevicesWithState: StateFlow<List<DeviceWithState>> = _allDevicesWithState.asStateFlow()

    private val _isPaused = MutableStateFlow(false)
    val isPaused: StateFlow<Boolean> = _isPaused.asStateFlow()

    private val lock = SynchronizedObject()
    private val sessions = mutableMapOf<String, DeviceSession>()

    /**
     * 每台设备的指令串行锁，按 MAC 登记、与 Session 生命周期解耦。
     * sendSegmentPatch 是读-改-写（读当前段落→算 diff→乐观更新→
     * 发送），并发两条不同字段的补丁会互相覆盖乐观状态、diff 也
     * 基于过期段落。锁若挂在 Session 上，设备删除又重加会换新锁，
     * 旧任务执行期间新任务持新锁并发、两把锁同时控制新连接；
     * 按 MAC 常驻则 Session 怎么换都是同一把。不同设备各用各的
     * 锁互不阻塞。条目不回收：数量以见过的 MAC 数为界，每条只
     * 是一个 Mutex，回收反而重开上述竞态窗。
     */
    private val sendMutexes = mutableMapOf<String, Mutex>()
    private val resolvedRepositoryIds = mutableMapOf<String, Long>()

    private var pauseJob: Job? = null

    init {
        managerScope.launch {
            store.allDevices.collect { devices ->
                syncDevices(devices)
            }
        }

        managerScope.launch {
            var wasConnected = connectivity.isConnected.value
            connectivity.isConnected.collect { isConnected ->
                if (isConnected && !wasConnected) {
                    refreshOfflineDevices()
                }
                wasConnected = isConnected
            }
        }
    }

    private suspend fun syncDevices(newDeviceList: List<Device>) {
        val newDeviceMap = newDeviceList.associateBy { it.macAddress }
        val previousStateMap = _allDevicesWithState.value.associateBy { it.device.macAddress }

        removeDeletedConnections(newDeviceMap.keys)
        val toConnect = createOrUpdateConnections(newDeviceMap)
        mergeDeviceListState(newDeviceList)
        toConnect.forEach { it.connect() }
        recheckModifiedDevicesAsync(newDeviceList, previousStateMap)
    }

    private fun removeTrackedDeviceLocked(mac: String): DeviceConnection? =
        sessions.remove(mac)?.also { it.cancelJobs() }?.connection

    private fun removeDeletedConnections(newMacs: Set<String>) {
        val toDestroy = synchronized(lock) {
            val removedMacs = sessions.keys - newMacs
            removedMacs.mapNotNull { mac -> removeTrackedDeviceLocked(mac) }
        }
        toDestroy.forEach { it.destroy() }
    }

    private fun createOrUpdateConnections(newDeviceMap: Map<String, Device>): List<DeviceConnection> {
        val toConnect = mutableListOf<DeviceConnection>()
        val toDestroy = mutableListOf<DeviceConnection>()
        val toObserve = mutableListOf<Pair<String, DeviceConnection>>()

        synchronized(lock) {
            for ((mac, device) in newDeviceMap) {
                val existing = sessions[mac]
                if (existing == null || existing.address != device.address) {
                    val newConn = connectionFactory.createConnection(device.address, managerScope)
                    if (existing != null) {
                        logger.d { "Address changed for $mac to ${device.address}; reconnecting" }
                        existing.connectionJob?.cancel()
                        existing.connectionJob = null
                        toDestroy.add(existing.connection)
                        existing.address = device.address
                        existing.connection = newConn
                    } else {
                        sessions[mac] = DeviceSession(
                            address = device.address,
                            connection = newConn,
                            lastSeenPersisted = device.lastSeen,
                        )
                    }
                    toObserve.add(mac to newConn)
                    if (!_isPaused.value) {
                        toConnect.add(newConn)
                    }
                }
            }
        }

        toDestroy.forEach { it.destroy() }
        toObserve.forEach { (mac, conn) -> startObservingConnection(mac, conn) }
        return toConnect
    }

    private fun mergeDeviceListState(newDeviceList: List<Device>) {
        val statusByMac = synchronized(lock) {
            for (device in newDeviceList) {
                val session = sessions[device.macAddress] ?: continue
                if (device.lastSeen > session.lastSeenPersisted) {
                    session.lastSeenPersisted = device.lastSeen
                }
            }
            sessions.mapValues { (_, session) -> session.connection.status.value }
        }
        _allDevicesWithState.update { currentList ->
            val currentMap = currentList.associateBy { it.device.macAddress }
            newDeviceList.map { device ->
                val current = currentMap[device.macAddress]
                val currentStatus = statusByMac[device.macAddress] ?: WebsocketStatus.DISCONNECTED

                if (current != null) {
                    val effectiveLastSeen = maxOf(current.device.lastSeen, device.lastSeen)
                    val effectiveDevice = device.copy(lastSeen = effectiveLastSeen)
                    val updateTag = if (effectiveDevice.skipUpdateTag.isNotEmpty() &&
                        effectiveDevice.skipUpdateTag == current.updateVersionTag
                    ) {
                        null
                    } else {
                        current.updateVersionTag
                    }

                    current.copy(
                        device = effectiveDevice,
                        websocketStatus = currentStatus,
                        updateVersionTag = updateTag,
                    )
                } else {
                    DeviceWithState(
                        device = device,
                        stateInfo = null,
                        websocketStatus = currentStatus,
                    )
                }
            }
        }
    }

    private fun recheckModifiedDevicesAsync(
        newDeviceList: List<Device>,
        previousStateMap: Map<String, DeviceWithState>,
    ) {
        for (device in newDeviceList) {
            val previous = previousStateMap[device.macAddress]
            val stateInfo = previous?.stateInfo
            if (previous == null || stateInfo == null) {
                continue
            }
            val mac = device.macAddress

            val branchChanged = device.branch != previous.device.branch
            val unskipped = device.skipUpdateTag.isEmpty() && previous.device.skipUpdateTag.isNotEmpty()
            if (branchChanged || unskipped) {
                scheduleModifiedUpdateCheck(mac, device, previous, stateInfo)
            }
        }
    }

    private fun scheduleModifiedUpdateCheck(
        mac: String,
        device: Device,
        previous: DeviceWithState,
        stateInfo: DeviceStateInfo,
    ) {
        synchronized(lock) {
            val session = sessions[mac] ?: return
            session.nextUpdateCheckAt = 0L
            session.updateCheckJob?.cancel()
            val connection = session.connection
            session.updateCheckJob = managerScope.launch {
                val self = currentCoroutineContext()[Job]
                val newTag = determineUpdateTag(
                    current = previous,
                    deviceToUse = device,
                    stateInfo = stateInfo,
                    mac = mac,
                    session = session,
                    connection = connection,
                    now = timeProvider(),
                )
                val tag = if (device.skipUpdateTag.isNotEmpty() && device.skipUpdateTag == newTag) {
                    null
                } else {
                    newTag
                }
                // 被更新的检查取消后，旧任务若不响应取消仍会跑完：
                // 身份校验与写入必须同一临界区——只先校验再写，
                // 新任务可在两步之间登记，旧结果仍覆盖新结果。
                // scheduleModifiedUpdateCheck 登记新任务也持同一把锁，
                // 两者互斥后提交即原子。
                synchronized(lock) {
                    // 地址变更换 connection 后旧检查结果同样作废
                    if (sessions[mac]?.updateCheckJob === self &&
                        sessions[mac]?.connection === connection
                    ) {
                        updateDevice(mac) { current ->
                            current.copy(updateVersionTag = tag)
                        }
                    }
                }
            }
        }
    }

    private fun startObservingConnection(mac: String, connection: DeviceConnection) {
        val job = managerScope.launch {
            launch {
                connection.status.collect { status ->
                    onConnectionStatusChanged(mac, connection, status)
                }
            }
            launch {
                connection.incomingStateInfo.collect { stateInfo ->
                    runCatchingNonCancellation({ "Error processing frame for $mac" }) {
                        onIncomingStateInfo(mac, connection, stateInfo)
                    }
                }
            }
        }
        synchronized(lock) {
            val session = sessions[mac]
            if (session != null && session.connection === connection) {
                session.connectionJob?.cancel()
                session.connectionJob = job
            } else {
                job.cancel()
            }
        }
    }

    private inline fun updateDevice(mac: String, crossinline transform: (DeviceWithState) -> DeviceWithState) {
        _allDevicesWithState.update { list ->
            list.map { if (it.device.macAddress == mac) transform(it) else it }
        }
    }

    private fun onConnectionStatusChanged(mac: String, connection: DeviceConnection, status: WebsocketStatus) {
        if (synchronized(lock) { sessions[mac]?.connection !== connection }) return
        updateDevice(mac) { it.copy(websocketStatus = status) }
    }

    /** 本帧的 Session/connection 是否仍是当前登记的（删除重加或地址变更换 connection 后为 false）。 */
    private fun isCurrentFrame(mac: String, session: DeviceSession, connection: DeviceConnection): Boolean =
        synchronized(lock) { sessions[mac] === session && session.connection === connection }

    private suspend fun onIncomingStateInfo(mac: String, connection: DeviceConnection, stateInfo: DeviceStateInfo) {
        val session = synchronized(lock) {
            sessions[mac]?.takeIf { it.connection === connection }
        } ?: return
        val now = timeProvider()
        val current = _allDevicesWithState.value.firstOrNull { it.device.macAddress == mac } ?: return
        val currentDevice = current.device

        // 1. Targeted column writes if metadata changed
        // 固件默认名 "WLED" 没有信息量，改用型号（product，如 C01），否则多台灯无法区分。
        val name = resolveDisplayName(stateInfo.info.name, stateInfo.info.product)
        val branch = inferBranch(currentDevice.branch, stateInfo.info.version)
        val repoStr = getRepositoryFromInfo(stateInfo.info)

        // 入帧先落内存、再做任何挂起操作：resolveRepositoryIdSafe
        // 内部查 DB 会挂起，挂起期间用户补丁的乐观状态已写入，
        // 恢复后再整份写入这一帧的旧 stateInfo 就会把乐观值覆盖
        // 闪回。repositoryId 不在此写，等解析完只合并该字段到
        // 最新状态上（见下），不碰 stateInfo 与 updateVersionTag。
        val deviceBeforeRepo = currentDevice.copy(
            originalName = if (name.isNotBlank()) name else currentDevice.originalName,
            branch = branch,
            lastSeen = now,
        )
        // 序号递增与落内存同一临界区：tag 提交时在同一把锁内核对
        // 序号，新帧不可能插进「核对完、还没写」之间。本地乐观补丁
        // 不递增序号，不会误跳本帧 tag。落内存前在同一临界区复核
        // Session 与 connection 身份：取得 Session 后到此处之间
        // 设备可能已删除重加（或地址变更换了 connection），旧帧
        // 按 MAC 落内存会污染新设备状态，身份不符整帧丢弃。
        val frameRevision = synchronized(lock) {
            if (sessions[mac] !== session || session.connection !== connection) return
            session.incomingFrameRevision += 1
            val revision = session.incomingFrameRevision
            updateInMemoryState(mac, deviceBeforeRepo, stateInfo)
            revision
        }

        val repoId = resolveRepositoryIdSafe(repoStr, currentDevice.repositoryId)
        // 解析挂起期间 Session 可能已被替换：身份核对与 repositoryId
        // 合并同一临界区，旧帧不写新设备的 repositoryId；身份已变
        // 整帧作废，后续元数据持久化与 tag 检查也不再执行。
        if (!mergeRepositoryId(mac, session, connection, currentDevice.repositoryId, repoId)) return
        val updatedDevice = deviceBeforeRepo.copy(repositoryId = repoId)

        // 元数据持久化前再复核身份：repositoryId 合并后到此处之间
        // 地址可能已变更，旧帧的 originalName/branch/repositoryId
        // 不应再写 DB。persistMetadataChanges 内部每次写前还会
        // 逐项复核，缩小挂起期间身份变化的窗口。
        if (!isCurrentFrame(mac, session, connection)) return
        persistMetadataChanges(mac, session, connection, currentDevice, name, branch, repoId)
        persistThrottledLastSeen(mac, session, connection, now)

        val updateTag = determineUpdateTag(current, updatedDevice, stateInfo, mac, session, connection, now)
        // determineUpdateTag 挂起期间若已有更新帧落内存（序号已变），
        // 本帧的 tag 已过期，跳过写入免覆盖新帧的结果，新帧自己的
        // 检查会写最终 tag。序号核对与写入同一临界区，与入帧落
        // 内存互斥；Session 已被替换（删除重加）同样跳过，防旧
        // Session 的序号与新 Session 撞号误提交。地址变更时
        // Session 不变、只换 connection，须一并核对 connection，
        // 否则旧连接帧的 tag 仍会写入当前设备。
        commitUpdateTag(mac, session, connection, frameRevision, updateTag)
    }

    /**
     * 身份核对与 repositoryId 合并同一临界区；身份已变返回 false，
     * 调用方整帧作废（旧帧不写新设备的 repositoryId）。
     */
    private fun mergeRepositoryId(
        mac: String,
        session: DeviceSession,
        connection: DeviceConnection,
        currentRepositoryId: Long,
        repoId: Long,
    ): Boolean = synchronized(lock) {
        if (sessions[mac] !== session || session.connection !== connection) return false
        if (repoId != currentRepositoryId) {
            updateDevice(mac) { item ->
                item.copy(device = item.device.copy(repositoryId = repoId))
            }
        }
        true
    }

    /** 序号+身份核对与 tag 写入同一临界区（理由见 onIncomingStateInfo 调用处）。 */
    private fun commitUpdateTag(
        mac: String,
        session: DeviceSession,
        connection: DeviceConnection,
        frameRevision: Long,
        updateTag: String?,
    ) {
        synchronized(lock) {
            if (sessions[mac] === session && session.connection === connection &&
                session.incomingFrameRevision == frameRevision
            ) {
                updateDevice(mac) { item ->
                    val finalTag = if (item.device.skipUpdateTag.isNotEmpty() &&
                        item.device.skipUpdateTag == updateTag
                    ) {
                        null
                    } else {
                        updateTag
                    }
                    item.copy(updateVersionTag = finalTag)
                }
            }
        }
    }

    private suspend fun resolveRepositoryIdSafe(repoStr: String, fallback: Long): Long {
        synchronized(lock) { resolvedRepositoryIds[repoStr] }?.let { return it }
        return runCatchingNonCancellation({ "Failed to resolve repository ID for $repoStr" }) {
            val resolved = repositoryIdResolver.getOrCreateRepositoryId(repoStr)
            synchronized(lock) {
                resolvedRepositoryIds[repoStr] = resolved
            }
            resolved
        } ?: fallback
    }

    private suspend fun persistMetadataChanges(
        mac: String,
        session: DeviceSession,
        connection: DeviceConnection,
        currentDevice: Device,
        name: String,
        branch: Branch,
        repoId: Long,
    ) {
        // 每次写 DB 前复核本帧身份：写操作会挂起，挂起期间地址
        // 变更后旧帧的后续字段不应再落库。单次写本身与身份变化
        // 仍非原子（需带版本条件的持久化才能严格保证），此处把
        // 窗口压到单字段写入时长。
        if (!isCurrentFrame(mac, session, connection)) return
        if (name.isNotBlank() && name != currentDevice.originalName) {
            runCatchingNonCancellation({ "Failed to update originalName for $mac" }) {
                store.updateOriginalName(mac, name)
            }
        }

        if (!isCurrentFrame(mac, session, connection)) return
        if (branch != currentDevice.branch) {
            runCatchingNonCancellation({ "Failed to update branch for $mac" }) {
                store.updateBranch(mac, branch)
            }
        }

        if (!isCurrentFrame(mac, session, connection)) return
        if (repoId != currentDevice.repositoryId) {
            runCatchingNonCancellation({ "Failed to update repositoryId for $mac" }) {
                store.updateRepositoryId(mac, repoId)
            }
        }
    }

    private suspend fun persistThrottledLastSeen(
        mac: String,
        session: DeviceSession,
        connection: DeviceConnection,
        now: Long,
    ) {
        val shouldPersist = synchronized(lock) {
            if (sessions[mac] !== session || session.connection !== connection) return
            if (now - session.lastSeenPersisted >= config.lastSeenPersistIntervalMs) {
                session.lastSeenPersisted = now
                true
            } else {
                false
            }
        }
        if (shouldPersist) {
            runCatchingNonCancellation({ "Failed to update lastSeen for $mac" }) {
                store.updateLastSeen(mac, now)
            }
        }
    }

    /**
     * 把入帧合并到最新状态上：device 元数据逐字段合并（不整份替换，
     * 防覆盖挂起期间的本地修改），stateInfo 用本帧，
     * updateVersionTag 保留最新值（本帧的 tag 检查完成后再写）。
     * repositoryId 需挂起解析，不在此处理，由调用方解析后单独合并。
     */
    private fun updateInMemoryState(mac: String, updatedDevice: Device, stateInfo: DeviceStateInfo) {
        updateDevice(mac) { item ->
            val mergedDevice = item.device.copy(
                originalName = updatedDevice.originalName,
                branch = if (item.device.branch == Branch.UNKNOWN) updatedDevice.branch else item.device.branch,
                lastSeen = maxOf(item.device.lastSeen, updatedDevice.lastSeen),
            )
            item.copy(
                device = mergedDevice,
                stateInfo = stateInfo,
            )
        }
    }

    private suspend fun determineUpdateTag(
        current: DeviceWithState,
        deviceToUse: Device,
        stateInfo: DeviceStateInfo,
        mac: String,
        session: DeviceSession,
        connection: DeviceConnection,
        now: Long,
    ): String? {
        val metadataChanged = hasMetadataChanged(current, deviceToUse, stateInfo)
        val shouldSkipCheck = synchronized(lock) {
            // 身份已变（删除重加/地址变更换 connection）则不读不写
            // nextUpdateCheckAt：旧连接的检查不能改新连接共用的
            // 缓存时间，否则新连接的更新检查会被误跳过。
            if (sessions[mac] !== session || session.connection !== connection) {
                return current.updateVersionTag
            }
            if (!metadataChanged && now < session.nextUpdateCheckAt) {
                true
            } else {
                session.nextUpdateCheckAt = now + config.updateCheckRetryIntervalMs
                false
            }
        }

        if (shouldSkipCheck) {
            return current.updateVersionTag
        }

        var checkSucceeded = false
        val resolvedTag = runCatchingNonCancellation({ "Failed to check update for $mac" }) {
            val tag = updateTagResolver.checkForUpdate(deviceToUse, stateInfo)
            synchronized(lock) {
                if (sessions[mac] === session && session.connection === connection) {
                    session.nextUpdateCheckAt = now + config.updateCheckCacheTtlMs
                }
            }
            checkSucceeded = true
            tag
        }
        return if (checkSucceeded) resolvedTag else current.updateVersionTag
    }

    fun refreshOfflineDevices() {
        if (_isPaused.value) return
        val offline = synchronized(lock) {
            sessions.values.map { it.connection }.filter { it.status.value == WebsocketStatus.DISCONNECTED }
        }
        offline.forEach { it.connect() }
    }

    /**
     * Invalidates cached update-check timestamps and re-evaluates update availability
     * for all devices that currently have state info.
     *
     * Call this after refreshing release metadata from GitHub so connected devices
     * immediately reflect newly downloaded releases.
     */
    fun recheckUpdates() {
        val currentDevices = _allDevicesWithState.value
        for (item in currentDevices) {
            val stateInfo = item.stateInfo ?: continue
            scheduleModifiedUpdateCheck(
                mac = item.device.macAddress,
                device = item.device,
                previous = item,
                stateInfo = stateInfo,
            )
        }
    }

    fun onBackground() {
        managerScope.launch(ioDispatcher) {
            flushLastSeen()
        }
        synchronized(lock) {
            pauseJob?.cancel()
            pauseJob = managerScope.launch {
                delay(config.backgroundPauseDelayMs)
                val connections = synchronized(lock) {
                    if (!isActive) return@launch
                    _isPaused.value = true
                    sessions.values.map { it.connection }
                }
                connections.forEach { it.pause() }
            }
        }
    }

    fun onForeground() {
        val connectionsToResume = synchronized(lock) {
            pauseJob?.cancel()
            pauseJob = null
            if (_isPaused.value) {
                _isPaused.value = false
                sessions.values.map { it.connection }
            } else {
                emptyList()
            }
        }
        connectionsToResume.forEach { it.resume() }
    }

    fun onPause() = onBackground()

    fun onResume() = onForeground()

    suspend fun flushLastSeen() {
        val currentDevices = _allDevicesWithState.value
        val toPersist: List<Pair<String, Long>> = synchronized(lock) {
            currentDevices.mapNotNull { item ->
                val mac = item.device.macAddress
                val session = sessions[mac] ?: return@mapNotNull null
                val currentLastSeen = item.device.lastSeen
                if (currentLastSeen > session.lastSeenPersisted) {
                    session.lastSeenPersisted = currentLastSeen
                    mac to currentLastSeen
                } else {
                    null
                }
            }
        }
        for ((mac, lastSeen) in toPersist) {
            runCatchingNonCancellation({ "Failed to flush lastSeen for $mac" }) {
                store.updateLastSeen(mac, lastSeen)
            }
        }
    }

    suspend fun deleteDevice(device: Device) {
        val connection = synchronized(lock) {
            removeTrackedDeviceLocked(device.macAddress)
        }
        connection?.destroy()
        store.delete(device)
    }

    fun updateDeviceState(deviceWithState: DeviceWithState) {
        updateDevice(deviceWithState.device.macAddress) { deviceWithState }
    }

    /**
     * Updates the cached [DeviceStateInfo] version and clears the pending [DeviceWithState.updateVersionTag]
     * for [macAddress] immediately after a successful OTA firmware installation, before the device
     * finishes rebooting and reconnects over WebSocket.
     */
    fun markUpdateInstalled(macAddress: String, installedVersionTag: String) {
        val cleanedVersion = installedVersionTag.removePrefix("v")
        synchronized(lock) {
            sessions[macAddress]?.let { session ->
                session.nextUpdateCheckAt = 0L
                session.updateCheckJob?.cancel()
                session.updateCheckJob = null
            }
        }
        updateDevice(macAddress) { current ->
            val updatedStateInfo = current.stateInfo?.let { stateInfo ->
                stateInfo.copy(info = stateInfo.info.copy(version = cleanedVersion))
            }
            current.copy(
                stateInfo = updatedStateInfo,
                updateVersionTag = null,
            )
        }
    }

    suspend fun setBrightness(macAddress: String, brightness: Int): Boolean =
        sendState(macAddress, State(brightness = brightness))

    suspend fun setPower(macAddress: String, isOn: Boolean): Boolean = sendState(macAddress, State(isOn = isOn))

    /**
     * Applies [transform] to one segment and sends only the changed fields.
     *
     * WLED treats each entry of `seg` as a patch for the segment with that `id`, so the wire
     * payload only needs `id` plus the fields that actually changed. Sending the whole segment
     * made the lamp re-apply every field (colors, palette, geometry) on each effect tap, which
     * added visible delay on single-core lamps. The local optimistic state still uses the full
     * updated segment list.
     *
     * Returns false when the device state is not known yet or the send failed.
     */
    suspend fun sendSegmentPatch(macAddress: String, segmentId: Int = 0, transform: (Segment) -> Segment): Boolean =
        withDeviceSendMutex(macAddress) { session ->
            sendSegmentPatchLocked(macAddress, session, segmentId, transform)
        }

    /**
     * 在该 MAC 的常驻 sendMutex 内执行 [block]（见 [sendMutexes]）。
     *
     * 锁不随 Session 替换而更换：旧任务执行期间设备删除又重加，
     * 新任务排在同一把锁后，不会出现两把锁同时控制新连接。
     * 设备当前未登记（已删除）直接返回 false 不执行。
     *
     * 拿到锁时捕获 Session 身份并传给 [block] 绑定整个发送流程：
     * 只查「MAC 是否仍登记」不够——执行期间删除重加后按 MAC 重读
     * connection，会把删除前排队的旧指令发到新 Session 上。
     */
    private suspend fun withDeviceSendMutex(macAddress: String, block: suspend (DeviceSession) -> Boolean): Boolean {
        val mutex = synchronized(lock) { sendMutexes.getOrPut(macAddress) { Mutex() } }
        return mutex.withLock {
            val session = synchronized(lock) { sessions[macAddress] } ?: return@withLock false
            block(session)
        }
    }

    private suspend fun sendSegmentPatchLocked(
        macAddress: String,
        session: DeviceSession,
        segmentId: Int,
        transform: (Segment) -> Segment,
    ): Boolean {
        // 读段落前复核身份：Session 已被替换时读到的是新设备段落，
        // 基于它算的 diff 不应由旧任务发出。
        if (synchronized(lock) { sessions[macAddress] !== session }) return false
        val currentState = _allDevicesWithState.value
            .firstOrNull { it.device.macAddress == macAddress }
            ?.stateInfo
            ?.state
            ?: return false
        val segments = currentState.segment.orEmpty()
        val index = segments.indexOfFirst { (it.id ?: 0) == segmentId }
        val before = if (index >= 0) segments[index] else Segment(id = segmentId)
        val after = transform(before)
        val updated = if (index >= 0) {
            segments.toMutableList().apply { this[index] = after }
        } else {
            segments + after
        }
        return sendStateLocked(
            macAddress,
            session,
            patch = State(segment = updated),
            wirePatch = State(segment = listOf(diffSegment(before, after))),
        )
    }

    suspend fun sendState(macAddress: String, patch: State, wirePatch: State = patch): Boolean =
        withDeviceSendMutex(macAddress) { session -> sendStateLocked(macAddress, session, patch, wirePatch) }

    private suspend fun sendStateLocked(
        macAddress: String,
        session: DeviceSession,
        patch: State,
        wirePatch: State,
    ): Boolean {
        // 身份核对、取 connection 与乐观更新同一临界区（Session
        // 移除/替换也持 lock）：核对通过后 connection 即绑定本
        // Session，执行期间删除重加也只会发到旧 connection（已
        // 销毁则发送失败），不会误发新 Session；乐观更新也不会
        // 落到新设备条目上。
        val (connection, previousList) = synchronized(lock) {
            if (sessions[macAddress] !== session) return false
            val previous = _allDevicesWithState.getAndUpdate { list ->
                list.map { item ->
                    if (item.device.macAddress == macAddress && item.stateInfo != null) {
                        item.copy(stateInfo = item.stateInfo.copy(state = applyPatch(item.stateInfo.state, patch)))
                    } else {
                        item
                    }
                }
            }
            session.connection to previous
        }
        val previousItem = previousList.firstOrNull { it.device.macAddress == macAddress } ?: return false
        val previousState = previousItem.stateInfo?.state

        val success = connection.sendState(wirePatch)
        if (!success && previousState != null) {
            // 回滚前复核身份：Session 已替换时当前条目是新设备的，
            // 旧补丁的回滚不应碰它。
            synchronized(lock) {
                if (sessions[macAddress] === session) {
                    updateDevice(macAddress) { item ->
                        item.stateInfo?.let { info ->
                            item.copy(stateInfo = info.copy(state = rollbackPatch(info.state, patch, previousState)))
                        } ?: item
                    }
                }
            }
        }
        return success
    }

    fun destroy() {
        managerScope.cancel()
        val toDestroy = synchronized(lock) {
            pauseJob = null
            resolvedRepositoryIds.clear()
            val connections = sessions.values.map { it.connection }
            sessions.clear()
            connections
        }
        toDestroy.forEach { it.destroy() }
    }
}

// ---- 文件级纯逻辑 ----
// 以下均为不持有协调器状态的纯函数/会话载体，从 DeviceConnectionManager 中抽出，
// 让协调器只保留持锁的状态编排；调用点与行为不变。

private class DeviceSession(
    var address: String,
    var connection: DeviceConnection,
    var connectionJob: Job? = null,
    var lastSeenPersisted: Long = 0L,
) {
    var updateCheckJob: Job? = null
    var nextUpdateCheckAt: Long = 0L

    /**
     * 入帧序号：每落内存一帧递增。更新检查完成时只有序号未变
     * 才提交 tag——不能用 stateInfo 对象身份判断，本地乐观补丁
     * 也会 copy 出新 stateInfo，会把本帧有效的 tag 误跳过。
     * 只在 lock 内读写。
     */
    var incomingFrameRevision: Long = 0L

    fun cancelJobs() {
        connectionJob?.cancel()
        updateCheckJob?.cancel()
    }
}

private inline fun <T> runCatchingNonCancellation(errorMessage: () -> String, block: () -> T): T? = try {
    block()
} catch (e: CancellationException) {
    throw e
} catch (@Suppress("TooGenericExceptionCaught") e: Exception) {
    logger.e(e) { errorMessage() }
    null
}

/**
 * 设备显示名：优先用户/固件自定义名称，默认的 "WLED" 改为型号。
 *
 * 与 [DeviceFirstContactService] 的首次添加逻辑保持一致，否则设备连上 WebSocket 后
 * 会把已经修正成 C01 的名称又覆盖回 "WLED"。
 */
private fun resolveDisplayName(name: String, product: String?): String {
    val trimmedName = name.trim()
    val trimmedProduct = product?.trim().orEmpty()
    return when {
        trimmedName.isEmpty() -> trimmedProduct
        trimmedName.equals("WLED", ignoreCase = true) && trimmedProduct.isNotEmpty() -> trimmedProduct
        else -> trimmedName
    }
}

private fun hasMetadataChanged(current: DeviceWithState, deviceToUse: Device, stateInfo: DeviceStateInfo): Boolean {
    val oldStateInfo = current.stateInfo ?: return true
    val info = stateInfo.info
    val oldInfo = oldStateInfo.info

    val firmwareChanged = oldInfo.version != info.version ||
        oldInfo.options != info.options ||
        oldInfo.repository != info.repository
    val hardwareChanged = oldInfo.brand != info.brand ||
        oldInfo.product != info.product
    val settingsChanged = current.device.branch != deviceToUse.branch ||
        current.device.skipUpdateTag != deviceToUse.skipUpdateTag

    return firmwareChanged || hardwareChanged || settingsChanged
}

private fun inferBranch(currentBranch: Branch, version: String?): Branch {
    if (currentBranch != Branch.UNKNOWN || version.isNullOrBlank()) {
        return currentBranch
    }
    return if (version.contains("-b")) Branch.BETA else Branch.STABLE
}

/** Fields of [after] that differ from [before], plus the segment id. */
private fun diffSegment(before: Segment, after: Segment): Segment = Segment(
    id = after.id ?: before.id,
    start = after.start.takeIf { it != before.start },
    stop = after.stop.takeIf { it != before.stop },
    length = after.length.takeIf { it != before.length },
    grouping = after.grouping.takeIf { it != before.grouping },
    spacing = after.spacing.takeIf { it != before.spacing },
    isOn = after.isOn.takeIf { it != before.isOn },
    brightness = after.brightness.takeIf { it != before.brightness },
    colors = after.colors.takeIf { it != before.colors },
    effect = after.effect.takeIf { it != before.effect },
    effectSpeed = after.effectSpeed.takeIf { it != before.effectSpeed },
    effectIntensity = after.effectIntensity.takeIf { it != before.effectIntensity },
    palette = after.palette.takeIf { it != before.palette },
    isSelected = after.isSelected.takeIf { it != before.isSelected },
    isReversed = after.isReversed.takeIf { it != before.isReversed },
    isMirrored = after.isMirrored.takeIf { it != before.isMirrored },
    isReversedY = after.isReversedY.takeIf { it != before.isReversedY },
    isMirroredY = after.isMirroredY.takeIf { it != before.isMirroredY },
    isTransposed = after.isTransposed.takeIf { it != before.isTransposed },
    name = after.name.takeIf { it != before.name },
    custom1 = after.custom1.takeIf { it != before.custom1 },
    custom2 = after.custom2.takeIf { it != before.custom2 },
    custom3 = after.custom3.takeIf { it != before.custom3 },
    check1 = after.check1.takeIf { it != before.check1 },
    check2 = after.check2.takeIf { it != before.check2 },
    check3 = after.check3.takeIf { it != before.check3 },
)

private fun applyPatch(original: State, patch: State): State = original.copy(
    isOn = patch.isOn ?: original.isOn,
    brightness = patch.brightness ?: original.brightness,
    transition = patch.transition ?: original.transition,
    selectedPresetId = patch.selectedPresetId ?: original.selectedPresetId,
    selectedPlaylistId = patch.selectedPlaylistId ?: original.selectedPlaylistId,
    nightlight = patch.nightlight ?: original.nightlight,
    liveDataOverride = patch.liveDataOverride ?: original.liveDataOverride,
    mainSegment = patch.mainSegment ?: original.mainSegment,
    segment = patch.segment ?: original.segment,
)

private fun <T> rollbackField(current: T?, patch: T?, previous: T?): T? =
    if (patch != null && current == patch) previous else current

private fun rollbackPatch(current: State, patch: State, previous: State): State = current.copy(
    isOn = rollbackField(current.isOn, patch.isOn, previous.isOn),
    brightness = rollbackField(current.brightness, patch.brightness, previous.brightness),
    transition = rollbackField(current.transition, patch.transition, previous.transition),
    selectedPresetId = rollbackField(current.selectedPresetId, patch.selectedPresetId, previous.selectedPresetId),
    selectedPlaylistId = rollbackField(
        current.selectedPlaylistId,
        patch.selectedPlaylistId,
        previous.selectedPlaylistId,
    ),
    nightlight = rollbackField(current.nightlight, patch.nightlight, previous.nightlight),
    liveDataOverride = rollbackField(current.liveDataOverride, patch.liveDataOverride, previous.liveDataOverride),
    mainSegment = rollbackField(current.mainSegment, patch.mainSegment, previous.mainSegment),
    segment = rollbackField(current.segment, patch.segment, previous.segment),
)
