--[[
    Fetch this script from GitHub with githack:
    loadstring(makeRequest("https://raw.githack.com/fajarizz/5let/master/5letter.lua", "GET", {}, "", 15000).content)()
    (or use loader.lua)
]]

local WEBHOOK_URL = "https://discord.com/api/webhooks/1229069468068479057/qSjY1tWvN7hNVlkwmwIbltsQPS0Ieo7hXlN2zVDUpJKWTLYZT9Eft6i2dUVno5K0Off_"
local WORLD_LOCK_ID = 242
local MY_FIRST_WORLD_LOCK_ID = 9640
local WARP_DELAY = 5000
local TILE_LOAD_DELAY = 1500
local SCAN_VENDING = true
local VEND_PATH_CHECK = true
local LOCK_WORLD = false

local LOCK_IDS = {
    [202]  = "Small Lock",
    [204]  = "Big Lock",
    [206]  = "Huge Lock",
    [1796] = "Diamond Lock",
    [2408] = "Emerald Lock",
    [2950] = "Robotic Lock",
    [4428] = "Ruby Lock",
    [4802] = "Royal Lock",
    [4994] = "Builder's Lock",
    [5260] = "Harmonic Lock",
    [5770] = "Growmoji World Lock",
    [5814] = "Guild Lock",
    [5980] = "Bunny Lock",
}

-- Vending machine item IDs (from Items.txt)
local VEND_IDS = {
    [2978] = "Vending Machine",
    [9268] = "DigiVend Machine",
}

local CHARSET = "abcdefghijklmnopqrstuvwxyz"

local function generateWorldName()
    local name = ""
    for i = 1, 5 do
        local idx = math.random(1, #CHARSET)
        name = name .. CHARSET:sub(idx, idx)
    end
    return name:upper()
end

local function safeIterate(container)
    local result = {}
    if not container then return result end

    for i = 0, 10000 do
        local ok, item = pcall(function() return container[i] end)
        if not ok or item == nil then
            if i == 0 then
                for j = 1, 10000 do
                    local ok2, item2 = pcall(function() return container[j] end)
                    if not ok2 or item2 == nil then break end
                    table.insert(result, item2)
                end
            end
            break
        end
        table.insert(result, item)
    end

    return result
end

local function hasWorldLockInInventory()
    local items = safeIterate(getInventory())
    for i = 1, #items do
        if items[i].id == WORLD_LOCK_ID and items[i].amount > 0 then
            return true
        end
    end
    return false
end

local function getWorldName()
    local world = getWorld()
    if not world then return "" end
    if not world.name then return "" end
    return world.name
end

local function warpTo(worldName)
    sendPacket(2, "action|input\n|text|/warp " .. worldName)
    sleep(WARP_DELAY)
    sleep(TILE_LOAD_DELAY)
    local current = getWorldName()
    return current ~= "" and current ~= "EXIT"
end

local function getPlayerTilePos()
    local me = getLocal()
    if not me then return 0, 0 end
    return math.floor(me.pos.x / 32), math.floor(me.pos.y / 32)
end

local function toNum(v)
    local t = type(v)
    if t == "number" then return v end
    if t == "string" then return tonumber(v) end
    return nil
end

local function firstField(t, keys)
    if not t then return nil end
    for i = 1, #keys do
        local ok, v = pcall(function() return t[keys[i]] end)
        if ok and v ~= nil then return v end
    end
    return nil
end

local function getItemName(itemId)
    if itemId == nil then return "unknown" end
    if toNum(itemId) == 0 then return "empty" end
    local ok, info = pcall(getItemByID, itemId)
    if ok and info then
        local name = info.name or info.Name
        if name and name ~= "" then return name end
    end
    return "Item #" .. tostring(itemId)
end

local function formatVend(v)
    local name = v.itemId and getItemName(v.itemId) or "(no data)"
    local qty = ""
    local amt = toNum(v.amount)
    if amt and amt ~= 0 then
        qty = " x" .. tostring(v.amount)
    end
    local price = "price unknown"
    if v.price ~= nil then
        price = tostring(v.price) .. " WL"
        if v.each ~= nil then
            price = price .. (v.each and " each" or " per stack")
        end
    end
    return v.kind .. " (" .. v.x .. "," .. v.y .. ") " .. name .. qty ..
        " | " .. price .. " | " .. v.reach
end

local function scanVending()
    local vends = {}
    local tiles = safeIterate(getTile())

    for i = 1, #tiles do
        local tile = tiles[i]
        local fgId = tile.fg
        if fgId and VEND_IDS[fgId] then
            local x, y = tile.pos.x, tile.pos.y
            local extra = nil
            local ok, e = pcall(getExtraTile, x, y)
            if ok then extra = e end

            local itemId = firstField(extra, { "vend_item", "vendItem", "vending_item", "item_id", "itemId", "item", "lastUpdate" })
            local price = firstField(extra, { "vend_price", "vendPrice", "vending_price", "price", "owner" })
            local amount = firstField(extra, { "vend_amount", "vendAmount", "amount", "count", "stock" })
            local each = firstField(extra, { "each", "per_item", "perItem" })

            local reach = "unknown"
            if VEND_PATH_CHECK then
                local okPath, res = pcall(checkPath, x, y)
                if okPath and type(res) == "boolean" then
                    reach = res and "reachable" or "blocked"
                end
            end

            table.insert(vends, {
                kind = VEND_IDS[fgId],
                x = x,
                y = y,
                itemId = itemId,
                price = price,
                amount = amount,
                each = each,
                reach = reach,
            })
        end
    end

    logToConsole("[Scan] Vends: " .. #vends)
    for i = 1, #vends do
        logToConsole("  -> " .. formatVend(vends[i]))
    end
    return vends
end

local function scanWorldTiles()
    local locks = {}
    local hasWL = false

    local tiles = safeIterate(getTile())
    logToConsole("[Scan] Tile count: " .. #tiles)

    for i = 1, #tiles do
        local tile = tiles[i]
        local fgId = tile.fg

        if fgId == WORLD_LOCK_ID then
            hasWL = true
        elseif fgId == MY_FIRST_WORLD_LOCK_ID then
            hasWL = true
        elseif LOCK_IDS[fgId] then
            table.insert(locks, {
                id = fgId,
                name = LOCK_IDS[fgId],
                x = tile.pos.x,
                y = tile.pos.y,
            })
        end
    end

    logToConsole("[Scan] Locks: " .. #locks .. " | HasWL: " .. tostring(hasWL))
    return locks, hasWL
end

local function findEmptyTile()
    local px, py = getPlayerTilePos()
    local world = getWorld()
    if not world then return nil end

    local spots = {
        { px + 2, py }, { px - 2, py },
        { px + 2, py - 1 }, { px - 2, py - 1 },
        { px + 1, py }, { px - 1, py },
        { px + 3, py }, { px - 3, py },
        { px + 1, py - 1 }, { px - 1, py - 1 },
        { px + 3, py - 1 }, { px - 3, py - 1 },
        { px, py - 1 }, { px, py + 1 },
        { px + 4, py }, { px - 4, py },
        { px + 4, py - 1 }, { px - 4, py - 1 },
        { px + 2, py + 1 }, { px - 2, py + 1 },
    }

    for i = 1, #spots do
        local tx = spots[i][1]
        local ty = spots[i][2]
        if tx >= 0 and tx < world.width and ty >= 0 and ty < world.height then
            local tile = checkTile(tx, ty)
            if tile and tile.fg == 0 then
                return { x = tx, y = ty }
            end
        end
    end

    return nil
end

local function tryPlaceWorldLock()
    if not hasWorldLockInInventory() then
        logToConsole("[Place] No WL in inventory!")
        return false, nil
    end

    local target = findEmptyTile()
    if not target then
        logToConsole("[Place] No empty tile found")
        return false, nil
    end

    logToConsole("[Place] Placing WL at (" .. target.x .. ", " .. target.y .. ")")
    requestTileChange(target.x, target.y, WORLD_LOCK_ID)
    sleep(3000)

    local verify = checkTile(target.x, target.y)
    if verify then
        logToConsole("[Place] Verify fg=" .. verify.fg)
        if verify.fg == WORLD_LOCK_ID then
            logToConsole("[Place] Success!")
            return true, target
        end
    end

    logToConsole("[Place] Failed")
    return false, target
end

local function escapeJson(str)
    if not str then return "" end
    str = str:gsub("\\", "\\\\")
    str = str:gsub('"', '\\"')
    str = str:gsub("\n", "\\n")
    str = str:gsub("\r", "\\r")
    str = str:gsub("\t", "\\t")
    return str
end

local function capField(text, maxLen)
    maxLen = maxLen or 1000
    if #text > maxLen then
        return text:sub(1, maxLen - 3) .. "..."
    end
    return text
end

local function notifyDiscord(worldName, locks, wlPlaced, placedPos, vends, wlOverride)
    local px, py = getPlayerTilePos()

    local lockText = ""
    for i = 1, #locks do
        if i > 1 then lockText = lockText .. "\n" end
        lockText = lockText .. locks[i].name .. " at (" .. locks[i].x .. ", " .. locks[i].y .. ")"
    end
    lockText = capField(lockText)

    local vendText = "None"
    if vends and #vends > 0 then
        local lines = {}
        for i = 1, #vends do
            lines[#lines + 1] = formatVend(vends[i])
        end
        vendText = capField(table.concat(lines, "\n"))
    end

    local wlText
    if wlOverride then
        wlText = wlOverride
    else
        wlText = "No WL in inventory"
        if wlPlaced and placedPos then
            wlText = "Placed at (" .. placedPos.x .. ", " .. placedPos.y .. ")"
        elseif placedPos then
            wlText = "Failed at (" .. placedPos.x .. ", " .. placedPos.y .. ")"
        elseif hasWorldLockInInventory() then
            wlText = "No empty tile found"
        end
    end

    local color = 3066993
    if not wlPlaced and not wlOverride then color = 15158332 end

    local body = '{"username":"World Scanner","embeds":[{'
        .. '"title":"' .. escapeJson("World Scan: " .. worldName) .. '",'
        .. '"description":"' .. escapeJson(#locks .. " lock(s) detected (excluding WL)") .. '",'
        .. '"color":' .. color .. ','
        .. '"fields":['
        .. '{"name":"Locks Found","value":"' .. escapeJson(lockText) .. '","inline":false},'
        .. '{"name":"Vends","value":"' .. escapeJson(vendText) .. '","inline":false},'
        .. '{"name":"WL Status","value":"' .. escapeJson(wlText) .. '","inline":true},'
        .. '{"name":"Bot Pos","value":"(' .. px .. ', ' .. py .. ')","inline":true},'
        .. '{"name":"Total Locks","value":"' .. #locks .. '","inline":true}'
        .. '],'
        .. '"footer":{"text":"GENTA HAX Scanner"}'
        .. '}]}'

    logToConsole("[Webhook] Sending...")
    local headers = { ["Content-Type"] = "application/json" }
    local response = makeRequest(WEBHOOK_URL, "POST", headers, body, 10000)
    if response and response.content then
        logToConsole("[Webhook] Response: " .. response.content)
    else
        logToConsole("[Webhook] Sent")
    end
end

local function scanWorld(worldName)
    logToConsole("[Scanner] /warp " .. worldName)

    local joined = warpTo(worldName)
    if not joined then
        logToConsole("[Scanner] Failed to join: " .. worldName)
        return false
    end

    logToConsole("[Scanner] In: " .. getWorldName())

    local locks, hasWL = scanWorldTiles()
    local vends = {}
    if SCAN_VENDING then
        vends = scanVending()
    end

    if hasWL then
        logToConsole("[Scanner] Already has WL, skip")
        if #vends > 0 then
            notifyDiscord(getWorldName(), locks, true, nil, vends, "World already locked (WL found)")
        end
        return false
    end


    logToConsole("[Scanner] " .. #locks .. " lock(s) found!")
    for i = 1, #locks do
        logToConsole("  -> " .. locks[i].name .. " at (" .. locks[i].x .. ", " .. locks[i].y .. ")")
    end

    local wlPlaced, placedPos, wlOverride
    if LOCK_WORLD then
        wlPlaced, placedPos = tryPlaceWorldLock()
    else
        wlPlaced = false
        wlOverride = "Webhook only (not locking)"
        logToConsole("[Scanner] Webhook-only mode, skipping WL placement")
    end
    notifyDiscord(getWorldName(), locks, wlPlaced, placedPos, vends, wlOverride)

    sleep(1600)
    return true
end

local function main()
    callToast("Scanner started!", 1)
    logToConsole("==============================")
    logToConsole("  World Lock Scanner Started  ")
    logToConsole("==============================")
    logToConsole("[Init] WL in inventory: " .. tostring(hasWorldLockInInventory()))

    logToConsole("[Init] Testing webhook...")
    local testBody = '{"content":"Scanner started! Webhook working."}'
    local testHeaders = { ["Content-Type"] = "application/json" }
    local testResp = makeRequest(WEBHOOK_URL, "POST", testHeaders, testBody, 10000)
    if testResp and testResp.content then
        logToConsole("[Init] Webhook response: " .. testResp.content)
    else
        logToConsole("[Init] Webhook test sent")
    end

    math.randomseed(getCurrentTimeInternal())

    local scanned = 0
    local hits = 0

    while true do
        local worldName = generateWorldName()
        scanned = scanned + 1
        logToConsole("[" .. scanned .. "] -> " .. worldName)

        local found = scanWorld(worldName)
        if found then
            hits = hits + 1
            logToConsole("[Scanner] Hits: " .. hits .. "/" .. scanned)
        end

        sleep(3000)
    end
end

runThread(function() main() end, "world_scanner")
