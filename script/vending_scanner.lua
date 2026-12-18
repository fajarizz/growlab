--[[
    vending_scanner.lua  -  GENTA HAX
    ----------------------------------------------------------------
    Scans the world you are in for Vending / DigiVend machines and
    prints:
        * the item inside (name resolved from the in-game item DB,
          which is the same data as Items.txt)
        * the price (vending prices are stored in World Locks)
        * whether the machine is reachable by the path finder

    Commands (type in chat):
        /vscan  - scan every vending machine in the current world
        /vraw   - dump the raw tile-extra fields of the nearest vend
                  (use this once if /vscan shows "no data"; it tells
                  you the exact field names your build exposes)

    Notes:
        * Android has checkPath(x, y) which tests a path WITHOUT moving.
        * Windows only has FindPath(x, y, delay), which actually walks.
          Set WALK_TO_CHECK = true if you want to walk to each vend to
          confirm reachability (this moves your character).
        * Path Finder cheat (code 17) is enabled automatically before
          walking, if the walk mode is on.
]]

local CONFIG = {
    AUTO_SCAN_ON_LOAD = true,
    SCAN_DELAY        = 1500,   -- ms to wait before the auto scan
    CHECK_PATH        = true,   -- Android: use checkPath (no movement)
    WALK_TO_CHECK     = false,  -- true = findPath to each vend (moves you)
    PATH_TIMEOUT      = 6000,   -- ms to wait for a walk test
    WEBHOOK_URL       = "",     -- optional: paste a Discord webhook here
}

-- item IDs that are actual vending machines (from Items.txt)
local VEND_IDS = {
    [2978] = "Vending Machine",
    [9268] = "DigiVend Machine",
}

-- ---------------------------------------------------------------- adapters
-- Android = lowercase API, Windows = PascalCase API. Pick whichever exists.
local function pick(...)
    for i = 1, select("#", ...) do
        local v = select(i, ...)
        if v ~= nil then return v end
    end
    return nil
end

local api = {
    getLocal      = pick(getLocal, GetLocal),
    getWorld      = pick(getWorld, GetWorld),
    getTile       = pick(getTile, GetTile),
    getExtraTile  = pick(getExtraTile),
    getItemByID   = pick(getItemByID, GetItemByID),
    checkPath     = pick(checkPath),
    findPath      = pick(findPath, FindPath),
    getCheat      = pick(getCheat),
    toggleCheat   = pick(toggleCheat),
    logToConsole  = pick(logToConsole, Log),
    sleep         = pick(sleep, Sleep),
    runThread     = pick(runThread, RunThread),
    makeRequest   = pick(makeRequest),
}

local function log(msg)
    if api.logToConsole then api.logToConsole(tostring(msg)) end
end

-- turn whatever getTile()/getInventory() returns into a normal array
local function asList(container)
    local out = {}
    if container == nil then return out end

    local ok = pcall(function()
        for _, v in pairs(container) do
            out[#out + 1] = v
        end
    end)
    if ok then return out end

    -- fallback for 0-based / 1-based numeric containers
    for i = 0, 20000 do
        local ok2, v = pcall(function() return container[i] end)
        if not ok2 or v == nil then
            if i == 0 then
                for j = 1, 20000 do
                    local ok3, v2 = pcall(function() return container[j] end)
                    if not ok3 or v2 == nil then break end
                    out[#out + 1] = v2
                end
            end
            break
        end
        out[#out + 1] = v
    end
    return out
end

local function tileXY(tile)
    if not tile then return nil end
    if tile.pos then return tile.pos.x, tile.pos.y end
    return tile.x, tile.y
end

local function localTile()
    local me = api.getLocal and api.getLocal()
    if not me then return nil end
    local px, py
    if me.pos then
        px, py = me.pos.x, me.pos.y
    else
        px, py = me.posX, me.posY
    end
    if not px or not py then return nil end
    return math.floor(px / 32), math.floor(py / 32)
end

local function getField(t, keys)
    if t == nil then return nil end
    for i = 1, #keys do
        local ok, v = pcall(function() return t[keys[i]] end)
        if ok and v ~= nil then return v end
    end
    return nil
end

local function toNum(v)
    local t = type(v)
    if t == "number" then return v end
    if t == "string" then return tonumber(v) end
    return nil
end

-- ---------------------------------------------------------------- item names
local function itemName(id)
    if id == nil then return "unknown item" end
    if toNum(id) == 0 then return "empty" end
    if api.getItemByID then
        local ok, info = pcall(api.getItemByID, id)
        if ok and info then
            local name = info.name or info.Name
            if name and name ~= "" then return name end
        end
    end
    return "Item #" .. tostring(id)
end

-- ------------------------------------------------------- read vending extras
-- Different GENTA builds expose slightly different names, so check all of them.
local ITEM_KEYS   = { "vend_item", "vendItem", "vending_item", "vendingItem", "item_id", "itemId", "item", "lastUpdate" }
local PRICE_KEYS  = { "vend_price", "vendPrice", "vending_price", "vendingPrice", "price", "owner" }
local AMOUNT_KEYS = { "vend_amount", "vendAmount", "vending_amount", "amount", "count", "stock" }
local EACH_KEYS   = { "each", "per_item", "perItem", "price_each", "priceEach" }

local function entryFrom(t)
    local itemId = getField(t, ITEM_KEYS)
    local price  = getField(t, PRICE_KEYS)
    local amount = getField(t, AMOUNT_KEYS)
    local each   = getField(t, EACH_KEYS)

    if itemId == nil and price == nil and amount == nil then return nil end

    local eachBool = nil
    if each ~= nil then
        eachBool = (each == true or each == 1 or tostring(each) == "1")
    end
    return {
        itemId = toNum(itemId) or itemId,
        price  = toNum(price) or price,
        amount = toNum(amount) or amount,
        each   = eachBool,
    }
end

-- A vend tile normally has one item, but DigiVend / Hubs may return a list.
local function readVendExtra(extra)
    local out = {}

    local multi = getField(extra, { "items", "vends", "vending", "stock" })
    if multi ~= nil and type(multi) ~= "number" and type(multi) ~= "string" then
        local list = asList(multi)
        for i = 1, #list do
            local e = entryFrom(list[i])
            if e then out[#out + 1] = e end
        end
    end

    local one = entryFrom(extra)
    if one and (one.itemId ~= nil or one.price ~= nil) then
        out[#out + 1] = one
    end

    return out
end

-- ------------------------------------------------------- reachability / path
local function walkTo(x, y)
    if not api.findPath then return nil end

    if api.getCheat and api.toggleCheat then
        local ok, on = pcall(api.getCheat, 17)   -- 17 = Path Finder
        if ok and not on then pcall(api.toggleCheat, 17, true) end
    end

    -- third arg is ignored by the Android API, used by the Windows API
    local ok = pcall(api.findPath, x, y, 0)
    if not ok or not api.sleep then return ok or nil end

    for _ = 1, math.floor(CONFIG.PATH_TIMEOUT / 100) do
        local cx, cy = localTile()
        if cx and cy and math.abs(cx - x) <= 1 and math.abs(cy - y) <= 1 then
            return true
        end
        api.sleep(100)
    end
    return false
end

local function reachState(v)
    if CONFIG.CHECK_PATH and api.checkPath then
        local ok, res = pcall(api.checkPath, v.x, v.y)
        if ok and type(res) == "boolean" then
            return res and "reachable" or "blocked"
        end
    end

    if CONFIG.WALK_TO_CHECK then
        local ok = walkTo(v.x, v.y)
        if ok ~= nil then
            return ok and "reachable (walked)" or "blocked (walked)"
        end
    end

    return "unknown"
end

-- ---------------------------------------------------------------- reporting
local function vendLine(v)
    local name
    if v.itemId ~= nil then
        name = itemName(v.itemId)
    else
        name = "(empty / no data)"
    end

    local qty = ""
    local amt = toNum(v.amount)
    if amt and amt ~= 0 then
        qty = " x" .. tostring(v.amount)
    end

    local price
    if v.price ~= nil then
        price = tostring(v.price) .. " WL"
        if v.each ~= nil then
            price = price .. (v.each and " each" or " per stack")
        end
    else
        price = "price unknown"
    end

    return v.kind .. " (" .. tostring(v.x) .. "," .. tostring(v.y) .. "): " ..
        name .. qty .. " | " .. price .. " | " .. reachState(v)
end

local function jsonEscape(s)
    s = tostring(s or "")
    s = s:gsub("\\", "\\\\")
    s = s:gsub('"', '\\"')
    s = s:gsub("\n", "\\n")
    s = s:gsub("\r", "\\r")
    s = s:gsub("\t", "\\t")
    return s
end

local function notifyDiscord(vends, worldName)
    if not CONFIG.WEBHOOK_URL or CONFIG.WEBHOOK_URL == "" then return end
    if not api.makeRequest then return end

    local lines = {}
    for i = 1, #vends do lines[#lines + 1] = vendLine(vends[i]) end

    local body = '{"username":"Vending Scanner","embeds":[{' ..
        '"title":"' .. jsonEscape("Vends in " .. tostring(worldName)) .. '",' ..
        '"description":"' .. jsonEscape(table.concat(lines, "\n")) .. '",' ..
        '"color":3447003,' ..
        '"footer":{"text":"GENTA HAX"}' ..
        '}]}'

    local headers = { ["Content-Type"] = "application/json" }
    local ok, resp = pcall(api.makeRequest, CONFIG.WEBHOOK_URL, "POST", headers, body, 10000)
    if not ok then
        log("[Vend] Webhook error: " .. tostring(resp))
    end
end

-- ---------------------------------------------------------------- scanner
-- Global so you can call it from another script (e.g. 5letter.lua) after
-- warping into a world: GentaScanVending()
function GentaGetVends()
    local vends = {}
    local tiles = asList(api.getTile and api.getTile())

    for i = 1, #tiles do
        local tile = tiles[i]
        if tile then
            local x, y = tileXY(tile)
            local fg = tile.fg

            if fg and VEND_IDS[fg] and x and y then
                local extra = nil
                if api.getExtraTile then
                    local ok, e = pcall(api.getExtraTile, x, y)
                    if ok then extra = e end
                end

                local entries = readVendExtra(extra)
                if #entries == 0 then entries = { {} } end   -- keep unknown vends

                for j = 1, #entries do
                    local v = entries[j]
                    v.x, v.y = x, y
                    v.fg = fg
                    v.kind = VEND_IDS[fg]
                    v.extra = extra
                    vends[#vends + 1] = v
                end
            end
        end
    end

    return vends
end

function GentaScanVending()
    local world = api.getWorld and api.getWorld()
    local worldName = (world and world.name) or "?"

    log("==============================")
    log("  Vending Scanner: " .. tostring(worldName))
    log("==============================")

    local vends = GentaGetVends()
    if #vends == 0 then
        log("[Vend] No vending machines found in this world.")
        return vends
    end

    log("[Vend] Found " .. #vends .. " vending entr" .. (#vends == 1 and "y" or "ies"))
    for i = 1, #vends do
        log("  " .. vendLine(vends[i]))
    end

    notifyDiscord(vends, worldName)
    return vends
end

-- Raw dump: helps if your build uses different extra field names.
function GentaDumpVendExtra()
    local lx, ly = localTile()
    local tiles = asList(api.getTile and api.getTile())

    local best, bestDist
    for i = 1, #tiles do
        local tile = tiles[i]
        local x, y = tileXY(tile)
        if tile and tile.fg and VEND_IDS[tile.fg] and x and y then
            local dist = 0
            if lx and ly then dist = math.abs(x - lx) + math.abs(y - ly) end
            if not bestDist or dist < bestDist then
                best, bestDist = tile, dist
            end
        end
    end

    if not best then
        log("[Vend] No vending machine in this world.")
        return
    end

    local x, y = tileXY(best)
    log("[Vend] Raw tile (" .. tostring(x) .. ", " .. tostring(y) .. ") fg=" .. tostring(best.fg))
    pcall(function()
        for k, v in pairs(best) do
            if k ~= "pos" then log("  tile." .. tostring(k) .. " = " .. tostring(v)) end
        end
    end)

    if not api.getExtraTile then
        log("[Vend] This build has no getExtraTile (Windows docs do not list it).")
        return
    end

    local ok, extra = pcall(api.getExtraTile, x, y)
    if not ok or extra == nil then
        log("[Vend] getExtraTile returned nothing.")
        return
    end

    log("[Vend] Extra fields:")
    pcall(function()
        for k, v in pairs(extra) do
            log("  extra." .. tostring(k) .. " = " .. tostring(v))
        end
    end)
end

-- ---------------------------------------------------------------- commands
local function onText(_, pkt)
    local text = tostring(pkt or ""):lower()
    local cmd = text:match("^%s*(/%a+)")

    if cmd == "/vscan" then
        GentaScanVending()
        return true
    elseif cmd == "/vraw" then
        GentaDumpVendExtra()
        return true
    end

    return false
end

if AddHook then
    AddHook("ontextpacket", "VEND_SCAN_TEXT", onText)
end

log("[Vend] Loaded. Type /vscan to scan this world, /vraw to dump machine data.")

if CONFIG.AUTO_SCAN_ON_LOAD then
    if api.runThread then
        api.runThread(function()
            if api.sleep then api.sleep(CONFIG.SCAN_DELAY) end
            GentaScanVending()
        end, "vend_scan_boot")
    else
        log("[Vend] No runThread on this build; use /vscan manually.")
    end
end
