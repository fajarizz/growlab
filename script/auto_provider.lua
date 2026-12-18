_G.AUTO_PROVIDER_GEN = (_G.AUTO_PROVIDER_GEN or 0) + 1
local SCRIPT_GENERATION = _G.AUTO_PROVIDER_GEN

local PROVIDER_TYPE = 38
local SCRIPT_VERSION = "v3.1"

local PATH_DELAY_MS = 400
local HIT_DELAY_MS = 400
local RESCAN_DELAY_MS = 1200

local MAX_ATTEMPTS_PER_PROVIDER = 4
local TOP_BLOCK_ROWS = 3
local VERTICAL_REACH = 2
local GRAVITY_POLL_MS = 200
local GRAVITY_STALL_TIMEOUT_MS = 4000
local PATH_ARRIVE_TIMEOUT_MS = 3000

local DROP_POLL_MS = 100
local DROP_PATH_DELAY_MS = 250
local DROP_ARRIVE_TIMEOUT_MS = 2500
local DROP_ACTION_DELAY_MS = 10000
local DROP_DIALOG_DELAY_MS = 700
local DROP_FACE_TIMEOUT_MS = 1500
local DROP_CONFIRM_TIMEOUT_MS = 5000
local DROP_CONFIRM_POLL_MS = 100
local MAX_DROP_ATTEMPTS = 2
local MAX_MOVE_ATTEMPTS = 2
local DEFAULT_DROP_THRESHOLD = 200
local MIN_DROP_THRESHOLD = 1
local MAX_DROP_THRESHOLD = 99999
local MAX_TILE_COORDINATE = 9999
local MAX_GUI_DEBUG_LINES = 8
local DEFAULT_COLLECT_RADIUS = 5
local MIN_COLLECT_RADIUS = 1
local MAX_COLLECT_RADIUS = 11
local BUILTIN_COLLECT_DELAY_MS = 200
local BUILTIN_COLLECT_FASTER = false
local COLLECT_SAFE_MARGIN = 1
local BUILTIN_AUTO_COLLECT_ALIAS = "autocollectstart"
local BUILTIN_COLLECT_MODE_ALIAS = "auto_collect_mode"
local BUILTIN_COLLECT_RADIUS_ALIAS = "auto_collect_radius"
local BUILTIN_COLLECT_DELAY_ALIAS = "auto_collect_delay"
local BUILTIN_COLLECT_FASTER_ALIAS = "auto_collect_faster"

local SHOW_GUI_ON_LOAD = true
local COMMAND_OPEN = "/provider"
local CONFIG_FILE = "zayn_auto_provider.json"

local TRACKED_ITEMS = {
    { id = 914, name = "Chemical G" },
    { id = 916, name = "Chemical R" },
    { id = 924, name = "Chemical Y" },
    { id = 920, name = "Chemical B" },
    { id = 918, name = "Chemical P" }
}

local TRACKED_ITEM_BY_ID = {}
for _, item in ipairs(TRACKED_ITEMS) do
    TRACKED_ITEM_BY_ID[item.id] = item
end

local autoCollectEnabled = true
local collectRadius = DEFAULT_COLLECT_RADIUS
local autoDropEnabled = true
local dropThreshold = DEFAULT_DROP_THRESHOLD
local dropTile = { x = 0, y = 0, configured = false }
local dropFacing = "right"
local guiVisible = SHOW_GUI_ON_LOAD
local preferences = nil
local preferencesError = nil
local configSaveErrorReported = false
local guiErrorReported = false

local isRunning = false
local stopRequested = false
local statusText = "Menunggu"
local currentWorld = "-"
local detectedCount = 0
local harvestedCount = 0
local punchCount = 0
local retryCount = 0
local missedCount = 0
local scanRound = 0
local missedCoordinates = {}
local collectedThisRun = 0
local droppedThisRun = 0
local dropTrips = 0
local creditedCounts = {}
local lastObservedCounts = {}
local dropWarningNotified = false
local dropRetryBlockedTotal = nil
local builtinCollectSupported = false
local builtinCollectDesired = false
local builtinCollectPausedForDrop = false
local builtinCollectWarningShown = false
local guiDebugLines = {}
local inventoryReadErrorReported = false

local function debugLog(message)
    local line = tostring(message)
    LogToConsole("`2[Auto Provider]`o " .. line .. " `6| By: Zayn")
    guiDebugLines[#guiDebugLines + 1] = line
    while #guiDebugLines > MAX_GUI_DEBUG_LINES do
        table.remove(guiDebugLines, 1)
    end
end

local function notify(message)
    debugLog(message)
end

local function clampInteger(value, minValue, maxValue)
    local number = tonumber(value)
    if not number or number ~= number or number == math.huge or number == -math.huge then
        return nil
    end
    return math.max(minValue, math.min(maxValue, math.floor(number)))
end

local function loadPreferences()
    local ok, module = pcall(require, "preferences")
    if not ok then
        preferencesError = tostring(module)
        return
    end
    if type(module) ~= "table" or type(module.new) ~= "function" then
        preferencesError = "Module preferences tidak tersedia"
        return
    end
    local createdOk, instance = pcall(function()
        return module:new(CONFIG_FILE)
    end)
    if createdOk and type(instance) == "table" then
        preferences = instance
    else
        preferencesError = tostring(instance)
    end
end

local function readSaved(key, default, expectedType)
    if not preferences then
        return default
    end
    local ok, value = pcall(function()
        return preferences:get(key, default)
    end)
    if not ok then
        LogToConsole("`4[Auto Provider]`o Gagal membaca config " .. tostring(key) .. ": " .. tostring(value))
        return default
    end
    if type(value) ~= expectedType then
        return default
    end
    return value
end

local function saveConfig()
    if not preferences then
        if not configSaveErrorReported then
            configSaveErrorReported = true
            notify("Config tidak tersedia: " .. tostring(preferencesError or "preferences module tidak ditemukan"))
        end
        return false
    end
    local ok, err = pcall(function()
        preferences:set("use_builtin_autocollect", autoCollectEnabled)
        preferences:set("collect_radius_v2", collectRadius)
        preferences:set("auto_drop", autoDropEnabled)
        preferences:set("drop_threshold", dropThreshold)
        preferences:set("drop_face", dropFacing)
        if dropTile.configured then
            preferences:set("drop_x", dropTile.x)
            preferences:set("drop_y", dropTile.y)
        end
        preferences:save()
    end)
    if not ok then
        LogToConsole("`4[Auto Provider]`o Gagal menyimpan config: " .. tostring(err))
        if not configSaveErrorReported then
            configSaveErrorReported = true
            notify("Gagal menyimpan config: " .. tostring(err))
        end
        return false
    end
    return true
end

loadPreferences()
if preferencesError then
    LogToConsole("`4[Auto Provider]`o Config tidak dimuat: " .. tostring(preferencesError))
end
autoCollectEnabled = readSaved("use_builtin_autocollect", autoCollectEnabled, "boolean")
collectRadius = clampInteger(readSaved("collect_radius_v2", collectRadius, "number"), MIN_COLLECT_RADIUS, MAX_COLLECT_RADIUS)
    or DEFAULT_COLLECT_RADIUS
autoDropEnabled = readSaved("auto_drop", autoDropEnabled, "boolean")
dropThreshold = clampInteger(readSaved("drop_threshold", dropThreshold, "number"), MIN_DROP_THRESHOLD, MAX_DROP_THRESHOLD)
    or DEFAULT_DROP_THRESHOLD
local savedDropFacing = readSaved("drop_face", dropFacing, "string")
if savedDropFacing == "left" or savedDropFacing == "right" then
    dropFacing = savedDropFacing
end
local savedDropX = readSaved("drop_x", nil, "number")
local savedDropY = readSaved("drop_y", nil, "number")
if savedDropX ~= nil and savedDropY ~= nil then
    local normalizedX = clampInteger(savedDropX, 0, MAX_TILE_COORDINATE)
    local normalizedY = clampInteger(savedDropY, 0, MAX_TILE_COORDINATE)
    if normalizedX ~= nil and normalizedY ~= nil then
        dropTile.x = normalizedX
        dropTile.y = normalizedY
        dropTile.configured = true
    end
end

local function getCurrentTile()
    local player = GetLocal()
    if not player then
        return nil, nil, "Player tidak ditemukan"
    end
    if player.posX == nil or player.posY == nil then
        return nil, nil, "Posisi player tidak tersedia"
    end
    return math.floor(player.posX / 32), math.floor(player.posY / 32), nil
end

local function isPlayerOnTile(tileX, tileY)
    local currentX, currentY = getCurrentTile()
    return currentX ~= nil and currentX == tileX and currentY == tileY
end

local function getDropLandingTile()
    local direction = dropFacing == "left" and -1 or 1
    return dropTile.x + direction, dropTile.y, direction
end

local function getBuiltinBoolValue(name)
    if type(getValue) ~= "function" then
        return nil
    end
    local ok, value = pcall(getValue, 0, name)
    if not ok or type(value) ~= "boolean" then
        return nil
    end
    return value
end

local function getBuiltinNumberValue(name, default)
    if type(getValue) ~= "function" then
        return default
    end
    local ok, value = pcall(getValue, 1, name)
    if ok and type(value) == "number" then
        return value
    end
    return default
end

local function editBuiltinValue(name, value)
    local editor = editValue or editToggle or EditToggle
    if type(editor) ~= "function" then
        return false, "editValue tidak tersedia"
    end
    local ok, err = pcall(editor, name, value)
    if not ok then
        return false, tostring(err)
    end
    return true
end

local function getBuiltinAutoCollectState()
    return getBuiltinBoolValue(BUILTIN_AUTO_COLLECT_ALIAS)
end

local function setBuiltinAutoCollect(enabled)
    local editOk, editErr = editBuiltinValue(BUILTIN_AUTO_COLLECT_ALIAS, enabled)
    if not editOk then
        return false, editErr
    end
    local state = getBuiltinAutoCollectState()
    if state ~= nil then
        return state == enabled
    end
    return true
end

local function getEffectiveCollectRadius()
    local value = getBuiltinNumberValue(BUILTIN_COLLECT_RADIUS_ALIAS, collectRadius)
    return clampInteger(value, MIN_COLLECT_RADIUS, MAX_COLLECT_RADIUS) or collectRadius
end

local function configureBuiltinAutoCollect()
    local modeOk, modeErr = editBuiltinValue(BUILTIN_COLLECT_MODE_ALIAS, 0)
    if not modeOk then
        return false, modeErr
    end
    local radiusOk, radiusErr = editBuiltinValue(BUILTIN_COLLECT_RADIUS_ALIAS, collectRadius)
    if not radiusOk then
        return false, radiusErr
    end
    local delayOk, delayErr = editBuiltinValue(BUILTIN_COLLECT_DELAY_ALIAS, BUILTIN_COLLECT_DELAY_MS)
    if not delayOk then
        return false, delayErr
    end
    local fasterOk, fasterErr = editBuiltinValue(BUILTIN_COLLECT_FASTER_ALIAS, BUILTIN_COLLECT_FASTER)
    if not fasterOk then
        return false, fasterErr
    end
    return true
end

local function isSafeDistanceFromDropPile()
    if not dropTile.configured then
        return true
    end
    local currentX, currentY = getCurrentTile()
    if currentX == nil or currentY == nil then
        return false
    end
    local radius = getEffectiveCollectRadius()
    local landingX, landingY = getDropLandingTile()
    local distance = math.max(math.abs(currentX - landingX), math.abs(currentY - landingY))
    return distance > radius + COLLECT_SAFE_MARGIN
end

local function warnBuiltinCollectOnce(message)
    if builtinCollectWarningShown then
        return
    end
    builtinCollectWarningShown = true
    notify(message)
end

local function syncBuiltinAutoCollect()
    if not builtinCollectSupported then
        return
    end
    local current = getBuiltinAutoCollectState()
    if current == nil then
        return
    end
    if not autoCollectEnabled then
        if builtinCollectPausedForDrop then
            builtinCollectDesired = true
        elseif current == true and not builtinCollectDesired then
            builtinCollectDesired = true
        elseif current == false and builtinCollectDesired then
            builtinCollectDesired = false
        end
    end
    local safe = isSafeDistanceFromDropPile()
    local wantOn = builtinCollectDesired and safe
    if current ~= wantOn then
        local ok, err = setBuiltinAutoCollect(wantOn)
        if not ok then
            warnBuiltinCollectOnce("Gagal mengubah built-in Auto collect: " .. tostring(err))
            return
        end
        debugLog("Built-in collect " .. (wantOn and "ON" or "OFF") .. " (radius " .. getEffectiveCollectRadius() .. ")")
        if not wantOn and current then
            builtinCollectPausedForDrop = true
        end
    end
    if wantOn then
        builtinCollectPausedForDrop = false
    end
end

local function prepareBuiltinAutoCollectForRun()
    builtinCollectWarningShown = false
    builtinCollectPausedForDrop = false
    builtinCollectSupported = getBuiltinAutoCollectState() ~= nil
    debugLog("Run start. Toggle collect=" .. tostring(autoCollectEnabled) .. ", built-in=" .. tostring(builtinCollectSupported) .. ", radius=" .. collectRadius)
    if autoCollectEnabled then
        builtinCollectDesired = true
        if not builtinCollectSupported then
            warnBuiltinCollectOnce("Built-in Auto collect tidak tersedia di GrowLauncher ini.")
            return
        end
        local configured, configErr = configureBuiltinAutoCollect()
        if not configured then
            warnBuiltinCollectOnce("Gagal mengatur built-in Auto collect: " .. tostring(configErr))
        end
    else
        builtinCollectDesired = builtinCollectSupported and getBuiltinAutoCollectState() == true
    end
    syncBuiltinAutoCollect()
end

local function pauseBuiltinAutoCollectForDrop()
    if not builtinCollectSupported then
        return
    end
    local current = getBuiltinAutoCollectState()
    if current ~= true then
        return
    end
    builtinCollectDesired = true
    local ok = setBuiltinAutoCollect(false)
    if ok then
        builtinCollectPausedForDrop = true
        debugLog("Built-in collect dijeda untuk drop")
    end
end

local function resetDropFailureState()
    dropWarningNotified = false
    dropRetryBlockedTotal = nil
end

local function forEachEntry(list, visit)
    if type(list) == "table" then
        for _, value in pairs(list) do
            visit(value)
        end
        return true
    end
    if type(list) == "userdata" then
        local ok = pcall(function()
            for index = 1, #list do
                visit(list[index])
            end
        end)
        return ok
    end
    return false
end

local function readTrackedInventoryCounts()
    local counts = {}
    for _, item in ipairs(TRACKED_ITEMS) do
        counts[item.id] = 0
    end
    local ok, inventory = pcall(GetInventory)
    if not ok or inventory == nil then
        if not inventoryReadErrorReported then
            inventoryReadErrorReported = true
            debugLog("Gagal membaca inventory: " .. tostring(inventory))
        end
        return counts
    end
    forEachEntry(inventory, function(slot)
        if not slot then
            return
        end
        local id = tonumber(slot.id)
        if id and TRACKED_ITEM_BY_ID[id] then
            local amount = tonumber(slot.amount or slot.count or 0) or 0
            if amount > 0 then
                counts[id] = counts[id] + amount
            end
        end
    end)
    return counts
end

local function resetInventoryTracking()
    creditedCounts = {}
    for _, item in ipairs(TRACKED_ITEMS) do
        creditedCounts[item.id] = 0
    end
    lastObservedCounts = readTrackedInventoryCounts()
end

local function refreshInventoryTracking()
    local counts = readTrackedInventoryCounts()
    local gained = 0
    for _, item in ipairs(TRACKED_ITEMS) do
        local id = item.id
        local current = counts[id] or 0
        local previous = lastObservedCounts[id] or 0
        if current > previous then
            local delta = current - previous
            creditedCounts[id] = (creditedCounts[id] or 0) + delta
            gained = gained + delta
        end
        lastObservedCounts[id] = current
        if (creditedCounts[id] or 0) > current then
            creditedCounts[id] = current
        end
    end
    if gained > 0 then
        collectedThisRun = collectedThisRun + gained
    end
    return gained, counts
end

local function buildDropEntries()
    local entries = {}
    local total = 0
    local maxSingle = 0
    for _, item in ipairs(TRACKED_ITEMS) do
        local amount = math.floor(lastObservedCounts[item.id] or 0)
        if amount > 0 then
            entries[#entries + 1] = { item = item, amount = amount }
            total = total + amount
            if amount > maxSingle then
                maxSingle = amount
            end
        end
    end
    return entries, total, maxSingle
end

local function isReadyProvider(tile)
    if not tile or not tile.fg or tile.fg == 0 or tile.readyharvest ~= true then
        return false
    end
    local info = GetItemInfoByID(tile.fg)
    return info ~= nil and info.type == PROVIDER_TYPE
end

local function isSameReadyProvider(target)
    local tile = GetTile(target.x, target.y)
    return tile ~= nil and tile.fg == target.id and isReadyProvider(tile)
end

local function scanReadyProviders()
    local ready = {}
    local tiles = GetTiles()
    if not tiles then
        return ready
    end
    for _, tile in pairs(tiles) do
        if isReadyProvider(tile) and tile.x ~= nil and tile.y ~= nil then
            ready[#ready + 1] = {
                x = tile.x,
                y = tile.y,
                id = tile.fg
            }
        end
    end
    return ready
end

local function punchTile(x, y)
    SendPacketRaw(false, {
        type = 3,
        value = 18,
        px = x,
        py = y,
        x = x * 32,
        y = y * 32
    })
end

local function canContinue(worldName)
    if _G.AUTO_PROVIDER_GEN ~= SCRIPT_GENERATION then
        stopRequested = true
        return false
    end
    if stopRequested then
        statusText = "Dihentikan pengguna"
        return false
    end
    if not GetLocal() then
        statusText = "Player terputus / tidak ditemukan"
        return false
    end
    if GetWorldName() ~= worldName then
        statusText = "World berubah, proses dihentikan"
        return false
    end
    return true
end

local function moveToTile(worldName, targetX, targetY, timeoutMs, label)
    if isPlayerOnTile(targetX, targetY) then
        return true
    end
    local lastReturn = "nil"
    for attempt = 1, MAX_MOVE_ATTEMPTS do
        if not canContinue(worldName) then
            return false
        end
        local pathOk, pathResult = pcall(FindPath, targetX, targetY)
        if not pathOk then
            debugLog(label .. " FindPath error: " .. tostring(pathResult))
            return false
        end
        lastReturn = tostring(pathResult)
        Sleep(DROP_PATH_DELAY_MS)
        local waited = DROP_PATH_DELAY_MS
        while not isPlayerOnTile(targetX, targetY) and waited < timeoutMs do
            if not canContinue(worldName) then
                return false
            end
            Sleep(DROP_POLL_MS)
            waited = waited + DROP_POLL_MS
        end
        if isPlayerOnTile(targetX, targetY) then
            return true
        end
        local currentX, currentY = getCurrentTile()
        debugLog(label .. " attempt " .. attempt .. " timeout target " .. targetX .. "," .. targetY .. " posisi " .. tostring(currentX) .. "," .. tostring(currentY) .. " ret=" .. lastReturn)
        Sleep(DROP_POLL_MS)
    end
    return false
end

local function faceDropDirection(worldName)
    local direction = dropFacing == "left" and -1 or 1
    local standX = dropTile.x
    local standY = dropTile.y
    local landingX = standX + direction
    local behindX = standX - direction
    debugLog("Facing " .. dropFacing .. ": belakang " .. behindX .. "," .. standY .. " lalu stand " .. standX .. "," .. standY)
    if not moveToTile(worldName, behindX, standY, DROP_FACE_TIMEOUT_MS, "Facing belakang") then
        debugLog("Tile belakang " .. behindX .. "," .. standY .. " gagal. Ganti arah atau pindah spot drop.")
        return false
    end
    if not moveToTile(worldName, standX, standY, DROP_ARRIVE_TIMEOUT_MS, "Kembali ke drop stand") then
        debugLog("Gagal kembali ke standing tile setelah facing.")
        return false
    end
    debugLog("Posisi facing siap. Drop ke X:" .. landingX .. " Y:" .. standY)
    return true
end

local function sendDropPackets(itemId, amount)
    local sender = SendPacket or sendPacket
    if type(sender) ~= "function" then
        if type(growtopia) == "table" and type(growtopia.confirmDropItem) == "function" then
            return pcall(growtopia.confirmDropItem, itemId, amount)
        end
        return false, "sendPacket tidak tersedia"
    end
    local openOk, openErr = pcall(sender, 2, "action|drop\n|itemID|" .. itemId .. "\n")
    if not openOk then
        return false, tostring(openErr)
    end
    Sleep(DROP_DIALOG_DELAY_MS)
    local confirmOk, confirmErr = pcall(
        sender,
        2,
        "action|dialog_return\ndialog_name|drop_end\n|itemID|" .. itemId .. "\ndrop_count|" .. amount .. "\n"
    )
    if not confirmOk then
        return false, tostring(confirmErr)
    end
    return true
end

local function performAutoDrop(worldName)
    refreshInventoryTracking()
    local _, plannedTotal, maxSingle = buildDropEntries()
    if plannedTotal == 0 or maxSingle < dropThreshold then
        return false
    end
    if not canContinue(worldName) then
        return false
    end
    local standX = dropTile.x
    local standY = dropTile.y
    local landingX, landingY = getDropLandingTile()
    statusText = "Auto drop " .. plannedTotal .. " chemical ke X:" .. landingX .. " Y:" .. landingY
    debugLog("Drop dipicu: satu chemical " .. maxSingle .. " >= " .. dropThreshold .. ". Drop semua " .. plannedTotal .. " chemical")
    debugLog("Auto drop mulai: stand " .. standX .. "," .. standY .. " face " .. dropFacing .. " -> " .. landingX .. "," .. landingY)
    pauseBuiltinAutoCollectForDrop()
    if not isPlayerOnTile(standX, standY) then
        if not moveToTile(worldName, standX, standY, DROP_ARRIVE_TIMEOUT_MS, "Drop stand") then
            statusText = "Gagal mencapai tile drop X:" .. standX .. " Y:" .. standY
            notify(statusText)
            return false
        end
    end
    if not canContinue(worldName) then
        return false
    end
    if not faceDropDirection(worldName) then
        statusText = "Gagal menghadap arah drop"
        notify(statusText)
        return false
    end
    if not canContinue(worldName) then
        return false
    end
    local hasDropSender = type(SendPacket) == "function" or type(sendPacket) == "function"
        or (type(growtopia) == "table" and type(growtopia.confirmDropItem) == "function")
    if not hasDropSender then
        statusText = "Pengirim drop tidak tersedia"
        notify(statusText)
        return false
    end
    refreshInventoryTracking()
    local entries, totalToDrop = buildDropEntries()
    if totalToDrop == 0 then
        return false
    end
    local confirmedTotal = 0
    for _, entry in ipairs(entries) do
        if not canContinue(worldName) then
            break
        end
        local itemId = entry.item.id
        local available = readTrackedInventoryCounts()[itemId] or 0
        local remaining = math.min(entry.amount, available)
        local attempts = 0
        local entryConfirmed = 0
        while remaining > 0 and attempts < MAX_DROP_ATTEMPTS do
            if not canContinue(worldName) then
                break
            end
            attempts = attempts + 1
            local beforeCount = readTrackedInventoryCounts()[itemId] or 0
            remaining = math.min(remaining, beforeCount)
            if remaining <= 0 then
                break
            end
            statusText = "Auto drop " .. entry.item.name .. " x" .. remaining
            debugLog("Drop " .. entry.item.name .. " x" .. remaining .. " attempt " .. attempts)
            local callOk, callErr = sendDropPackets(itemId, remaining)
            if not callOk then
                debugLog("Drop packet error: " .. tostring(callErr))
                break
            end
            local confirmed = 0
            local waited = 0
            repeat
                Sleep(DROP_CONFIRM_POLL_MS)
                waited = waited + DROP_CONFIRM_POLL_MS
                local afterCount = readTrackedInventoryCounts()[itemId] or 0
                confirmed = math.max(0, math.min(remaining, beforeCount - afterCount))
            until confirmed > 0 or waited >= DROP_CONFIRM_TIMEOUT_MS or not canContinue(worldName)
            if confirmed > 0 then
                debugLog("Drop " .. entry.item.name .. " confirmed x" .. confirmed)
                creditedCounts[itemId] = math.max(0, (creditedCounts[itemId] or 0) - confirmed)
                droppedThisRun = droppedThisRun + confirmed
                confirmedTotal = confirmedTotal + confirmed
                entryConfirmed = entryConfirmed + confirmed
                remaining = remaining - confirmed
            else
                debugLog("Drop " .. entry.item.name .. " belum terkonfirmasi (inventory " .. beforeCount .. ")")
            end
        end
        if entryConfirmed > 0 then
            statusText = "Jeda " .. math.floor(DROP_ACTION_DELAY_MS / 1000) .. " detik setelah " .. entry.item.name
            debugLog("Jeda " .. math.floor(DROP_ACTION_DELAY_MS / 1000) .. " detik setelah " .. entry.item.name)
            Sleep(DROP_ACTION_DELAY_MS)
        end
    end
    refreshInventoryTracking()
    if confirmedTotal > 0 then
        dropTrips = dropTrips + 1
        statusText = "Auto drop selesai x" .. confirmedTotal
        debugLog("Auto drop selesai, total confirmed " .. confirmedTotal)
        return true
    end
    statusText = "Auto drop gagal: inventory tidak berubah"
    debugLog(statusText)
    return false
end

local function tryAutoDrop(worldName)
    if not autoDropEnabled then
        return false
    end
    if stopRequested then
        return false
    end
    refreshInventoryTracking()
    local _, pendingTotal, maxSingle = buildDropEntries()
    if maxSingle < dropThreshold then
        return false
    end
    if not dropTile.configured then
        if not dropWarningNotified then
            dropWarningNotified = true
            notify("Tile drop belum diatur. Buka GUI Auto Provider lalu tekan Capture My Tile.")
        end
        return false
    end
    if dropRetryBlockedTotal == pendingTotal then
        return false
    end
    debugLog("Watcher: satu chemical " .. maxSingle .. " >= " .. dropThreshold .. " (total inventory " .. pendingTotal .. ")")
    local dropped = performAutoDrop(worldName)
    if not dropped then
        dropRetryBlockedTotal = pendingTotal
    else
        dropRetryBlockedTotal = nil
    end
    return dropped
end

local function harvestProcess()
    local ok, err = pcall(function()
        local player = GetLocal()
        if not player then
            statusText = "Masuk ke world terlebih dahulu"
            notify(statusText)
            return
        end
        local worldName = GetWorldName()
        if not worldName or worldName == "" then
            statusText = "World tidak terdeteksi"
            notify(statusText)
            return
        end
        currentWorld = worldName
        harvestedCount = 0
        punchCount = 0
        retryCount = 0
        missedCount = 0
        scanRound = 0
        missedCoordinates = {}
        collectedThisRun = 0
        droppedThisRun = 0
        dropTrips = 0
        resetDropFailureState()
        resetInventoryTracking()
        prepareBuiltinAutoCollectForRun()
        statusText = "Memindai provider..."
        local initial = scanReadyProviders()
        detectedCount = #initial
        notify("Ditemukan " .. detectedCount .. " provider siap panen di " .. worldName .. ".")
        if detectedCount == 0 then
            statusText = "Tidak ada provider siap panen"
            return
        end
        local attemptsByCoordinate = {}

        local function targetKey(target)
            return tostring(target.x) .. ":" .. tostring(target.y) .. ":" .. tostring(target.id)
        end

        local function pruneTargets(list)
            local kept = {}
            for _, target in ipairs(list) do
                local attempts = attemptsByCoordinate[targetKey(target)] or 0
                if isSameReadyProvider(target) and attempts < MAX_ATTEMPTS_PER_PROVIDER then
                    kept[#kept + 1] = target
                end
            end
            return kept
        end

        local function punchVerified(target)
            local key = targetKey(target)
            local droppedAny = false
            while (attemptsByCoordinate[key] or 0) < MAX_ATTEMPTS_PER_PROVIDER and isSameReadyProvider(target) do
                if not canContinue(worldName) then
                    break
                end
                attemptsByCoordinate[key] = (attemptsByCoordinate[key] or 0) + 1
                if attemptsByCoordinate[key] > 1 then
                    retryCount = retryCount + 1
                end
                statusText = "Memanen X:" .. target.x .. " Y:" .. target.y
                punchTile(target.x, target.y)
                punchCount = punchCount + 1
                Sleep(HIT_DELAY_MS)
                refreshInventoryTracking()
                if tryAutoDrop(worldName) then
                    droppedAny = true
                end
                if not isSameReadyProvider(target) then
                    harvestedCount = math.min(detectedCount, harvestedCount + 1)
                    return true, droppedAny
                end
                debugLog("Checker miss X:" .. target.x .. " Y:" .. target.y .. ", pathfind ke tile")
                if not canContinue(worldName) then
                    break
                end
                moveToTile(worldName, target.x, target.y, PATH_ARRIVE_TIMEOUT_MS, "Miss target")
                Sleep(PATH_DELAY_MS)
                syncBuiltinAutoCollect()
            end
            return not isSameReadyProvider(target), droppedAny
        end

        local function processTopGroup(targets)
            local anchor = targets[1]
            if not anchor then
                return
            end
            statusText = "Top block X:" .. anchor.x .. " -> path ke Y:" .. anchor.y
            moveToTile(worldName, anchor.x, anchor.y, PATH_ARRIVE_TIMEOUT_MS, "Top block")
            Sleep(PATH_DELAY_MS)
            syncBuiltinAutoCollect()
            for _, target in ipairs(targets) do
                if not canContinue(worldName) then
                    break
                end
                local currentX = getCurrentTile()
                if currentX ~= anchor.x then
                    moveToTile(worldName, anchor.x, anchor.y, PATH_ARRIVE_TIMEOUT_MS, "Kembali top block")
                    Sleep(PATH_DELAY_MS)
                    syncBuiltinAutoCollect()
                end
                if isSameReadyProvider(target) then
                    local _, dropped = punchVerified(target)
                    if dropped or (isSameReadyProvider(target) and not isPlayerOnTile(anchor.x, anchor.y)) then
                        moveToTile(worldName, anchor.x, anchor.y, PATH_ARRIVE_TIMEOUT_MS, "Kembali top block")
                        Sleep(PATH_DELAY_MS)
                        syncBuiltinAutoCollect()
                    end
                end
            end
        end

        local function findReachableTarget(pending, columnX)
            local playerX, playerY = getCurrentTile()
            if playerX == nil or playerY == nil or playerX ~= columnX then
                return nil
            end
            local best = nil
            for _, target in ipairs(pending) do
                local distanceY = target.y - playerY
                if math.abs(distanceY) <= VERTICAL_REACH and isSameReadyProvider(target) then
                    if best == nil or target.y < best.y then
                        best = target
                    end
                end
            end
            return best
        end

        local function findMissedAboveReach(pending, columnX)
            local playerX, playerY = getCurrentTile()
            if playerX == nil or playerY == nil or playerX ~= columnX then
                return nil
            end
            local missed = nil
            for _, target in ipairs(pending) do
                if isSameReadyProvider(target) and target.y < playerY - VERTICAL_REACH then
                    if missed == nil or target.y < missed.y then
                        missed = target
                    end
                end
            end
            return missed
        end

        local function processGravitySweep(columnX, remainingTargets)
            local pending = remainingTargets
            while true do
                pending = pruneTargets(pending)
                if #pending == 0 or not canContinue(worldName) then
                    break
                end
                local playerX, playerY = getCurrentTile()
                if playerX ~= columnX then
                    local destination = pending[1]
                    statusText = "Kembali ke kolom X:" .. columnX .. " Y:" .. destination.y
                    moveToTile(worldName, destination.x, destination.y, PATH_ARRIVE_TIMEOUT_MS, "Kembali kolom")
                    Sleep(PATH_DELAY_MS)
                    syncBuiltinAutoCollect()
                    if not canContinue(worldName) then
                        break
                    end
                    playerX, playerY = getCurrentTile()
                end
                local missedAbove = findMissedAboveReach(pending, columnX)
                if missedAbove then
                    statusText = "Miss di atas, pathfind langsung X:" .. missedAbove.x .. " Y:" .. missedAbove.y
                    debugLog("Miss terdeteksi di atas X:" .. missedAbove.x .. " Y:" .. missedAbove.y .. ", pathfind langsung")
                    moveToTile(worldName, missedAbove.x, missedAbove.y, PATH_ARRIVE_TIMEOUT_MS, "Immediate miss")
                    Sleep(PATH_DELAY_MS)
                    syncBuiltinAutoCollect()
                    if canContinue(worldName) then
                        punchVerified(missedAbove)
                    end
                else
                    local target = findReachableTarget(pending, columnX)
                    if target then
                        statusText = "Gravity punch X:" .. target.x .. " Y:" .. target.y
                        local harvested = punchVerified(target)
                        if not harvested and isSameReadyProvider(target) then
                            debugLog("Checker gagal total X:" .. target.x .. " Y:" .. target.y)
                        end
                    else
                        local currentPlayer = GetLocal()
                        local startPixelY = currentPlayer and currentPlayer.posY or nil
                        local stalled = 0
                        local moved = false
                        while stalled < GRAVITY_STALL_TIMEOUT_MS do
                            if not canContinue(worldName) then
                                break
                            end
                            Sleep(GRAVITY_POLL_MS)
                            refreshInventoryTracking()
                            if tryAutoDrop(worldName) then
                                break
                            end
                            local nextPlayer = GetLocal()
                            local currentPixelY = nextPlayer and nextPlayer.posY or nil
                            if currentPixelY ~= nil and startPixelY ~= nil and currentPixelY ~= startPixelY then
                                moved = true
                                break
                            end
                            stalled = stalled + GRAVITY_POLL_MS
                        end
                        if not canContinue(worldName) then
                            break
                        end
                        if not moved and stalled >= GRAVITY_STALL_TIMEOUT_MS then
                            local destination = pending[1]
                            debugLog("Gravity stall, path ke X:" .. destination.x .. " Y:" .. destination.y)
                            moveToTile(worldName, destination.x, destination.y, PATH_ARRIVE_TIMEOUT_MS, "Gravity fallback")
                            Sleep(PATH_DELAY_MS)
                            syncBuiltinAutoCollect()
                        end
                    end
                end
            end
        end

        local byColumn = {}
        local columnXs = {}
        for _, target in ipairs(initial) do
            if not byColumn[target.x] then
                byColumn[target.x] = {}
                columnXs[#columnXs + 1] = target.x
            end
            local column = byColumn[target.x]
            column[#column + 1] = target
        end
        table.sort(columnXs)
        for _, columnX in ipairs(columnXs) do
            table.sort(byColumn[columnX], function(left, right)
                if left.y == right.y then
                    return left.id < right.id
                end
                return left.y < right.y
            end)
        end

        for _, columnX in ipairs(columnXs) do
            if not canContinue(worldName) then
                break
            end
            local pending = pruneTargets(byColumn[columnX])
            if #pending > 0 then
                debugLog("Kolom X:" .. columnX .. ", station siap: " .. #pending)
                local topGroup = {}
                for index = 1, math.min(TOP_BLOCK_ROWS, #pending) do
                    topGroup[#topGroup + 1] = pending[index]
                end
                processTopGroup(topGroup)
                if not canContinue(worldName) then
                    break
                end
                local rest = {}
                for index = TOP_BLOCK_ROWS + 1, #pending do
                    rest[#rest + 1] = pending[index]
                end
                if #rest > 0 then
                    processGravitySweep(columnX, rest)
                end
            end
        end
        if stopRequested then
            statusText = "Dihentikan pengguna"
            notify("Dihentikan oleh pengguna.")
        elseif not GetLocal() then
            statusText = "Player terputus / tidak ditemukan"
            notify(statusText)
        elseif GetWorldName() ~= worldName then
            statusText = "World berubah, proses dihentikan"
            notify(statusText)
        else
            Sleep(RESCAN_DELAY_MS)
            refreshInventoryTracking()
            tryAutoDrop(worldName)
            syncBuiltinAutoCollect()
            if canContinue(worldName) then
                local remaining = scanReadyProviders()
                missedCount = #remaining
                harvestedCount = math.max(0, detectedCount - missedCount)
                missedCoordinates = {}
                for index, tile in ipairs(remaining) do
                    if index > 12 then
                        break
                    end
                    missedCoordinates[#missedCoordinates + 1] = "(" .. tile.x .. "," .. tile.y .. ")"
                end
                if missedCount > 0 then
                    statusText = "Selesai, masih ada " .. missedCount .. " provider"
                    notify("Masih ada " .. missedCount .. " provider siap panen.")
                else
                    statusText = "Selesai - semua provider terpanen"
                    notify("Selesai. Semua provider yang terdeteksi sudah tidak readyharvest.")
                end
            end
        end
    end)
    if not ok then
        statusText = "Error: " .. tostring(err)
        notify(statusText)
    end
    if _G.AUTO_PROVIDER_GEN == SCRIPT_GENERATION then
        syncBuiltinAutoCollect()
    end
    isRunning = false
    stopRequested = false
end

local function startProviderThread()
    local runner = RunThread or runThread or runCoroutine
    if type(runner) == "function" then
        stopRequested = false
        isRunning = true
        statusText = "Memulai..."
        runner(harvestProcess)
    else
        statusText = "Thread runner tidak tersedia"
        notify(statusText)
    end
end

local function drawCheckbox(label, currentValue)
    local changed, newValue = ImGui.Checkbox(label, currentValue)
    if type(newValue) == "boolean" then
        return newValue
    end
    if changed then
        return not currentValue
    end
    return currentValue
end

local function drawIntegerInput(label, value, minValue, maxValue, step, stepFast)
    local changed, newValue = ImGui.InputInt(label, value, step, stepFast)
    if not changed then
        return value, false
    end
    local clamped = clampInteger(newValue, minValue, maxValue)
    if clamped == nil then
        return value, false
    end
    return clamped, clamped ~= value
end

local function getChemicalCountsSummary(counts)
    local parts = {}
    for _, item in ipairs(TRACKED_ITEMS) do
        local shortName = item.name:gsub("Chemical ", "")
        parts[#parts + 1] = shortName .. ":" .. tostring(counts[item.id] or 0)
    end
    return table.concat(parts, "  ")
end

local function drawDropConfigurator()
    local newCollect = drawCheckbox("Use built-in Auto collect", autoCollectEnabled)
    if newCollect ~= autoCollectEnabled then
        autoCollectEnabled = newCollect
        builtinCollectWarningShown = false
        builtinCollectSupported = getBuiltinAutoCollectState() ~= nil
        if autoCollectEnabled then
            builtinCollectDesired = true
            if builtinCollectSupported then
                local configured, configErr = configureBuiltinAutoCollect()
                if not configured then
                    warnBuiltinCollectOnce("Gagal mengatur built-in Auto collect: " .. tostring(configErr))
                end
            else
                warnBuiltinCollectOnce("Built-in Auto collect tidak tersedia di GrowLauncher ini.")
            end
        else
            builtinCollectDesired = false
            builtinCollectPausedForDrop = false
        end
        syncBuiltinAutoCollect()
        saveConfig()
    end
    local newRadius, radiusChanged = drawIntegerInput("Collect radius (1-11)", collectRadius, MIN_COLLECT_RADIUS, MAX_COLLECT_RADIUS, 1, 1)
    if radiusChanged then
        collectRadius = newRadius
        if getBuiltinAutoCollectState() ~= nil then
            builtinCollectSupported = true
            if autoCollectEnabled then
                configureBuiltinAutoCollect()
            end
        end
        syncBuiltinAutoCollect()
        saveConfig()
    end
    local newDrop = drawCheckbox("Auto drop collected chemicals", autoDropEnabled)
    if newDrop ~= autoDropEnabled then
        autoDropEnabled = newDrop
        resetDropFailureState()
        saveConfig()
    end
    local newThreshold, thresholdChanged = drawIntegerInput("Drop when one reaches", dropThreshold, MIN_DROP_THRESHOLD, MAX_DROP_THRESHOLD, 10, 100)
    if thresholdChanged then
        dropThreshold = newThreshold
        resetDropFailureState()
        saveConfig()
    end
    ImGui.Separator()
    if isRunning then
        if ImGui.Button("STOP Harvest") then
            stopRequested = true
            statusText = "Menghentikan proses..."
        end
    else
        if ImGui.Button("START Harvest") then
            startProviderThread()
        end
    end
    ImGui.SameLine()
    ImGui.Text(isRunning and "Harvest berjalan" or "Harvest belum berjalan")
    ImGui.Separator()
    ImGui.Text("Drop tile")
    ImGui.PushItemWidth(90)
    local changedX, newX = ImGui.InputInt("X##drop_x", dropTile.x, 1, 10)
    if changedX then
        local clampedX = clampInteger(newX, 0, MAX_TILE_COORDINATE)
        if clampedX ~= nil then
            dropTile.x = clampedX
            dropTile.configured = true
            resetDropFailureState()
            saveConfig()
        end
    end
    ImGui.SameLine()
    local changedY, newY = ImGui.InputInt("Y##drop_y", dropTile.y, 1, 10)
    if changedY then
        local clampedY = clampInteger(newY, 0, MAX_TILE_COORDINATE)
        if clampedY ~= nil then
            dropTile.y = clampedY
            dropTile.configured = true
            resetDropFailureState()
            saveConfig()
        end
    end
    ImGui.PopItemWidth()
    if ImGui.Button("Capture My Tile") then
        local tileX, tileY, tileErr = getCurrentTile()
        if tileX ~= nil and tileY ~= nil then
            dropTile.x = tileX
            dropTile.y = tileY
            dropTile.configured = true
            resetDropFailureState()
            saveConfig()
            local landingX, landingY = getDropLandingTile()
            notify("Drop stand disimpan X:" .. tileX .. " Y:" .. tileY .. ", face " .. dropFacing .. " -> land X:" .. landingX .. " Y:" .. landingY)
        else
            notify(tileErr or "Posisi player tidak tersedia")
        end
    end
    ImGui.SameLine()
    if ImGui.Button("Hide GUI") then
        guiVisible = false
    end
    if ImGui.Button("Face Left") then
        dropFacing = "left"
        resetDropFailureState()
        saveConfig()
    end
    ImGui.SameLine()
    if ImGui.Button("Face Right") then
        dropFacing = "right"
        resetDropFailureState()
        saveConfig()
    end
    local currentX, currentY = getCurrentTile()
    local currentTileText = currentX ~= nil and (tostring(currentX) .. ", " .. tostring(currentY)) or "-"
    ImGui.Text("Player tile: " .. currentTileText)
    local landingX, landingY = getDropLandingTile()
    ImGui.Text("Drop stand: " .. (dropTile.configured and (tostring(dropTile.x) .. ", " .. tostring(dropTile.y)) or "not set") .. "   Facing: " .. dropFacing)
    ImGui.Text("Drops land: " .. (dropTile.configured and (tostring(landingX) .. ", " .. tostring(landingY)) or "not set"))
    ImGui.Separator()
    local counts = readTrackedInventoryCounts()
    local inventoryTotal = 0
    local maxSingle = 0
    for _, item in ipairs(TRACKED_ITEMS) do
        local amount = counts[item.id] or 0
        inventoryTotal = inventoryTotal + amount
        if amount > maxSingle then
            maxSingle = amount
        end
    end
    local builtinState = getBuiltinAutoCollectState()
    local builtinStateText = builtinState == nil and "n/a" or (builtinState and "ON" or "OFF")
    ImGui.Text("Inventory: " .. getChemicalCountsSummary(counts))
    ImGui.Text("Trigger: one chemical " .. maxSingle .. " / " .. dropThreshold .. "   Inventory total: " .. inventoryTotal)
    ImGui.Text("Collected this run: " .. collectedThisRun .. "   Dropped: " .. droppedThisRun .. "   Built-in collect: " .. builtinStateText)
    ImGui.TextWrapped("Status: " .. tostring(statusText))
    ImGui.Separator()
    ImGui.Text("Debug log (terakhir):")
    if #guiDebugLines == 0 then
        ImGui.TextWrapped("(belum ada log)")
    else
        for _, line in ipairs(guiDebugLines) do
            ImGui.TextWrapped(line)
        end
    end
    ImGui.TextWrapped("Type " .. COMMAND_OPEN .. " in chat to reopen this panel.")
end

local function drawGuiPanel()
    if type(ImGui) ~= "table" then
        return
    end
    ImGui.SetNextWindowSize(ImVec2(360, 620), ImGui.Cond.FirstUseEver)
    local windowOpen = ImGui.Begin("Auto Provider " .. SCRIPT_VERSION .. "##control_panel")
    if windowOpen then
        local bodyOk, bodyErr = pcall(drawDropConfigurator)
        if not bodyOk then
            guiVisible = false
            if not guiErrorReported then
                guiErrorReported = true
                LogToConsole("`4[Auto Provider]`o GUI error: " .. tostring(bodyErr))
                notify("GUI error: " .. tostring(bodyErr))
            end
        end
    end
    ImGui.End()
end

local function OnDrawImGui(deltaTime)
    if _G.AUTO_PROVIDER_GEN ~= SCRIPT_GENERATION then
        return
    end
    if not guiVisible then
        return
    end
    if type(ImGui) ~= "table" or type(ImVec2) ~= "function" then
        return
    end
    local ok, err = pcall(drawGuiPanel)
    if not ok and not guiErrorReported then
        guiErrorReported = true
        guiVisible = false
        LogToConsole("`4[Auto Provider]`o GUI error: " .. tostring(err))
        notify("GUI error: " .. tostring(err))
    end
end

local function OnSendPacket(a, b)
    if _G.AUTO_PROVIDER_GEN ~= SCRIPT_GENERATION then
        return
    end
    local packet = type(b) == "string" and b or (type(a) == "string" and a or "")
    if packet == "" then
        return
    end
    local lowerPacket = packet:lower()
    local commandNeedle = "|text|" .. COMMAND_OPEN:lower()
    local commandStart = lowerPacket:find(commandNeedle, 1, true)
    if commandStart then
        local nextChar = lowerPacket:sub(commandStart + #commandNeedle, commandStart + #commandNeedle)
        if nextChar == "" or nextChar == "\r" or nextChar == "\n" then
            guiVisible = true
            notify("Panel GUI dibuka kembali.")
            return true
        end
    end
end

local hookOk, hookErr = pcall(function()
    local hookAdder = AddHook or addHook
    local hookRemover = removeHook or RemoveHook
    if type(hookAdder) ~= "function" then
        error("AddHook tidak tersedia")
    end
    if type(hookRemover) == "function" then
        pcall(hookRemover, "onsendpacket")
        pcall(hookRemover, "ondrawimgui")
    end
    hookAdder(OnSendPacket, "onsendpacket")
    if type(OnDrawImGui) == "function" then
        hookAdder(OnDrawImGui, "ondrawimgui")
    end
    local applier = applyHook or ApplyHook
    if type(applier) ~= "function" then
        error("applyHook tidak tersedia")
    end
    applier()
end)

if not hookOk then
    LogToConsole("`4[Auto Provider]`o Hook gagal dimuat: " .. tostring(hookErr) .. " `6| By: Zayn")
else
    notify("Script siap. Tekan START Harvest di panel GUI Auto Provider.")
end
