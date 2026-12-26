-- FluffyJSON v1.0.3 - body-hair items for the VISE 0.9.5+ / 1.0.0+ native wardrobe item API.
-- Memory only: VISE copies/publishes its own tables; no game files are touched.
--
-- One-shot registration at startup: as soon as VISE's item-set lists are readable, append the
-- three new items to the Body Hair node of Jason's home mirror (0x036D361E). If VISE says the
-- lists are not loaded yet (-1/-2), it waits 0.25 s and tries again; once accepted it never
-- repeats. No timers, no background polling, no player/world checks.
--
--   VISE::_ITEM_INFO_ADD(item, template)      clone an item record for a new item hash
--   VISE::_ITEM_SET_NAME(item, buf)           name it
--   VISE::_ITEM_SET_ADD_TO_NODE(node, item)   append it to every item-set list keyed node
--   VISE::_STORE_ITEM_ADD(item, price, tmpl)  clone acquire-cost / store record (mirror menus require cost data)
--
-- Item hashes: use the real NPC bodyhairfull MetaPed item hashes directly!
--   L3 = 0xE8E570B6 (bodyhairfull mr1_007 straight_regular)
--   L4 = 0x9B95D614 (bodyhairfull mr1_001 straight_regular)
--   L5 = 0xC1EBA2C7 (bodyhairfull mr1_004 straight_thick)
-- Why: the mirror menu validates each entry against MetaPed (BuildItemKey 0x01A67930).
-- Synthetic joaat hashes (like 0x6C1D8597) fail BuildItemKey and are filtered out by the mirror,
-- whereas these 3 real MetaPed hashes pass BuildItemKey AND get ItemDatabase/name/cost from VISE
-- using vanilla Hairy Chest (0x83675BCE) as the ItemDatabase template!

local NODE_BODY_HAIR = 0x036D361E
local TEMPLATE_SHAVED = 0x9092F625
local TEMPLATE_HAIRY  = 0x83675BCE

local ITEMS = {
    { hash = 0xE8E570B6, name_en = "Hairier Chest",    name_zh = "更多毛胸部" },
    { hash = 0x9B95D614, name_en = "Very Hairy Chest", name_zh = "甚多毛胸部" },
    { hash = 0xC1EBA2C7, name_en = "Illegal Fluff",    name_zh = "违法毛绒" },
}

local function log(msg)
    pcall(vise.log, "[FluffyJSON] " .. tostring(msg))
end

local function native_present(name)
    local ok, res = pcall(function()
        return vise.native.resolve(name)
    end)
    return ok and type(res) == "string" and res ~= ""
end

local function native_call(name, sig, ...)
    local ok, res = pcall(function(...)
        return vise.native.call(name, sig, ...)
    end, ...)
    if not ok then
        return false, tostring(res)
    end
    return true, res
end

local function text_buffer(words)
    local bytes = buffer.create(#words + 1)
    buffer.writestring(bytes, 0, words)
    return bytes
end

local function hex(v)
    if type(v) ~= "number" then
        return tostring(v)
    end
    return string.format("0x%08X", v)
end

local function make_joaat(key)
    local ok, res = pcall(function()
        return vise.joaat(key)
    end)
    if ok and type(res) == "number" and res ~= 0 then
        return res
    end
    return nil
end

local started = false
local syncAcc = 0.0
local saveAcc = 0.0
local SLOT_CHEST_HAIR  = 0xDA736954
local PERSCHAR_JASON   = 0x072B3FF4
local IPC_FLUF_INVID   = 0x464C5546 -- 'FLUF' IPC read from FluffyJSON.asi
local IPC_FLUF_RESTORE = 0x464C5552 -- 'FLUR' IPC restore into FluffyJSON.asi
local SAVE_BLOB_NAME   = "fluffyjson.bodyhair"
local ipcDummyBuf      = buffer.create(32)
local lastEquippedCustom = 0
local equipTargetHash    = 0
local equipAttempts      = 0
local grantCooldown      = 0.0
local lastSaveGen        = -1
local lastSavedHash      = -1
local saveBlobReady      = false

local function is_valid_custom_hash(h: number): boolean
    for _, item in ITEMS do
        if item.hash == h then
            return true
        end
    end
    return false
end

local function is_player_jason(): boolean
    if not native_present("PLAYER::_GET_PLAYER_CHARACTER_HASH") then
        return true
    end
    local okCh, ch = native_call("PLAYER::_GET_PLAYER_CHARACTER_HASH", "i32->u32", 0)
    return okCh and ch == PERSCHAR_JASON
end

local function push_restore_to_asi(savedHash: number): boolean
    local okR, resR = native_call(
        "INVENTORY::INVENTORY_GET_GUID_FROM_ITEMID",
        "u32,buf,u32,u32,buf->u32",
        IPC_FLUF_RESTORE,
        ipcDummyBuf,
        savedHash,
        0,
        ipcDummyBuf
    )
    return okR and resR == 1
end

-- VISE 1.0.0 story-save persistence (vise.gameui.save_get / save_set):
-- Each GTA VI story save carries our chosen tier hash. When the game starts or a different save
-- is loaded, save_get's generation advances and we automatically push the saved tier to
-- FluffyJSON.asi so Jason keeps his body hair without revisiting the mirror.
local function sync_save_blob(activeHash: number): boolean
    local gameui = (vise :: any).gameui
    if type(gameui) ~= "table" or type(gameui.save_get) ~= "function" or type(gameui.save_set) ~= "function" then
        return false
    end
    local okG, gen, payload = pcall(gameui.save_get, SAVE_BLOB_NAME)
    if not okG or type(gen) ~= "number" then
        return false
    end
    if gen ~= lastSaveGen then
        local parsed = if type(payload) == "string" and payload ~= "" then tonumber(payload) else 0
        local savedHash = if type(parsed) == "number" and is_valid_custom_hash(parsed) then parsed else 0
        if not push_restore_to_asi(savedHash) then
            -- FluffyJSON.asi hook not installed yet; retry on next 0.25s tick.
            return false
        end
        lastSaveGen = gen
        lastSavedHash = savedHash
        saveBlobReady = true
        lastEquippedCustom = 0
        equipTargetHash = 0
        equipAttempts = 0
        grantCooldown = 0.0
        log(string.format("restored tier %s from story save blob (gen=%d)", hex(savedHash), gen))
        return true
    end
    if saveBlobReady and activeHash ~= lastSavedHash then
        local body = string.format("0x%08X", activeHash)
        local okS, resS = pcall(gameui.save_set, SAVE_BLOB_NAME, lastSaveGen, body)
        if okS and resS == true then
            lastSavedHash = activeHash
            log(string.format("saved tier %s to story save blob (gen=%d)", hex(activeHash), lastSaveGen))
        end
    end
    return false
end

local function make_vise_guid(itemHash: number): buffer
    -- Deterministic GUID assigned by VISE::_WARDROBE_GRANT (VISE 0.9.7 wardrobe_shop.luau):
    -- { 0x80000000, 0, 0x56495345 ('VISE'), itemHash }.
    local guid = buffer.create(32)
    buffer.writeu32(guid, 0, 0x80000000)
    buffer.writeu32(guid, 4, 0)
    buffer.writeu32(guid, 8, 0x56495345)
    buffer.writeu32(guid, 12, itemHash)
    return guid
end

local function get_player_inv_id(): number?
    if not native_present("PLAYER::PLAYER_PED_ID") or
       not native_present("INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_PED") then
        return nil
    end
    local okPed, ped = native_call("PLAYER::PLAYER_PED_ID", "->h")
    if not okPed or ped == nil or not vise.native.handle_valid(ped) then
        return nil
    end
    local okInv, invId = native_call("INVENTORY::_INVENTORY_GET_INVENTORY_ID_FROM_PED", "h->i32", ped)
    if not okInv or type(invId) ~= "number" or invId == 0 or invId == -1 then
        return nil
    end
    return invId
end

local function equip_custom_in_inventory(item: any): boolean
    if not native_present("INVENTORY::_INVENTORY_EQUIP_ITEM_WITH_GUID") then
        return true
    end
    local invId = get_player_inv_id()
    if invId == nil then
        return false
    end

    local guid = make_vise_guid(item.hash)
    local alreadyWorn = false
    if native_present("INVENTORY::INVENTORY_GET_INVENTORY_ITEM") and
       native_present("INVENTORY::_INVENTORY_GET_INVENTORY_ITEM_CHILD") then
        local target = buffer.create(128)
        local okT, gotT = native_call("INVENTORY::INVENTORY_GET_INVENTORY_ITEM", "i32,buf,buf,b->b", invId, guid, target, false)
        if not okT or gotT ~= true then
            return false
        end
        alreadyWorn = buffer.readu8(target, 0x28) ~= 0
        local slot = buffer.readu32(target, 0x24)
        local parent = buffer.create(32)
        buffer.copy(parent, 0, target, 0x14, 16)
        local wardrobe = buffer.create(128)
        local okW, gotW = native_call("INVENTORY::INVENTORY_GET_INVENTORY_ITEM", "i32,buf,buf,b->b", invId, parent, wardrobe, false)
        if okW and gotW == true and slot ~= 0 then
            local count = math.min(buffer.readu32(wardrobe, 0x38), 8192)
            for i = 0, count - 1 do
                local child = buffer.create(128)
                local okC, gotC = native_call("INVENTORY::_INVENTORY_GET_INVENTORY_ITEM_CHILD", "i32,buf,i32,buf->b", invId, parent, i, child)
                if okC and gotC == true then
                    local h = buffer.readu32(child, 0x10)
                    if buffer.readu8(child, 0x28) ~= 0 and
                       buffer.readu32(child, 0x24) == slot and
                       h ~= item.hash then
                        native_call("INVENTORY::_INVENTORY_EQUIP_ITEM_WITH_GUID", "i32,buf,b,u32->i32", invId, child, false, 0)
                    end
                end
            end
        end
    end

    if not alreadyWorn then
        local okEq, eqRes = native_call("INVENTORY::_INVENTORY_EQUIP_ITEM_WITH_GUID", "i32,buf,b,u32->i32", invId, guid, true, 0)
        log(string.format("equipped %s (%s) in inventory -> ok=%s res=%s", item.name_en, hex(item.hash), tostring(okEq), tostring(eqRes)))
        if not okEq or (type(eqRes) == "number" and eqRes == 0) then
            return false
        end
    end
    return true
end

local function unequip_custom_in_inventory(itemHash: number)
    if itemHash == 0 or not native_present("INVENTORY::_INVENTORY_EQUIP_ITEM_WITH_GUID") then
        return
    end
    local invId = get_player_inv_id()
    if invId == nil then
        return
    end
    local guid = make_vise_guid(itemHash)
    native_call("INVENTORY::_INVENTORY_EQUIP_ITEM_WITH_GUID", "i32,buf,b,u32->i32", invId, guid, false, 0)
end

-- Lightweight 20 Hz sync: asks FluffyJSON.asi which custom tier is actually committed (never
-- fires on mirror hover preview!), grants ONLY that committed tier via VISE::_WARDROBE_GRANT,
-- and marks it Equipped via INVENTORY::_INVENTORY_EQUIP_ITEM_WITH_GUID (16-byte VISE GUID) so
-- the mirror menu natively renders the solid-circle "Applied" badge.
local function sync_active_custom_grant()
    local okQ, activeHash = native_call(
        "INVENTORY::INVENTORY_GET_GUID_FROM_ITEMID",
        "u32,buf,u32,u32,buf->u32",
        IPC_FLUF_INVID,
        ipcDummyBuf,
        0,
        0,
        ipcDummyBuf
    )
    if not okQ or type(activeHash) ~= "number" then
        return
    end
    if saveAcc >= 0.25 then
        saveAcc = 0.0
        if sync_save_blob(activeHash) then
            return
        end
    end
    if not is_player_jason() then
        return
    end
    if activeHash == 0 then
        if lastEquippedCustom ~= 0 then
            unequip_custom_in_inventory(lastEquippedCustom)
            lastEquippedCustom = 0
        end
        equipTargetHash = 0
        equipAttempts = 0
        return
    end
    if activeHash ~= equipTargetHash then
        equipTargetHash = activeHash
        equipAttempts = 0
    end
    for _, item in ITEMS do
        if item.hash == activeHash then
            local okH, has = native_call("VISE::_WARDROBE_HAS_ITEM", "u32,u32->b", 0, item.hash)
            if okH and has ~= true and grantCooldown <= 0 then
                local okG, resG = native_call("VISE::_WARDROBE_GRANT", "u64,u64,u64->i32", item.hash, SLOT_CHEST_HAIR, 1)
                grantCooldown = 1.0
                log(string.format("synced Applied inventory grant for %s (%s) -> ok=%s res=%s", item.name_en, hex(item.hash), tostring(okG), tostring(resG)))
            end
            if lastEquippedCustom ~= item.hash and equipAttempts < 10 then
                equipAttempts += 1
                if equip_custom_in_inventory(item) then
                    lastEquippedCustom = item.hash
                end
            end
            return
        end
    end
end

vise.on_tick(function(dt)
    if started then
        local step = if type(dt) == "number" and dt > 0 and dt < 1 then dt else (1 / 60)
        if grantCooldown > 0 then
            grantCooldown -= step
        end
        syncAcc += step
        saveAcc += step
        if syncAcc >= 0.05 then
            syncAcc = 0.0
            sync_active_custom_grant()
        end
        return
    end
    started = true

    if type(vise.native) ~= "table" then
        log("vise.native is not available in this host; nothing done")
        return
    end
    local needed = {
        "VISE::_ITEM_INFO_ADD",
        "VISE::_ITEM_SET_NAME",
        "VISE::_ITEM_SET_ADD_TO_NODE",
        "VISE::_STORE_ITEM_ADD",
    }
    local missing = {}
    for _, name in needed do
        if not native_present(name) then
            table.insert(missing, name)
        end
    end
    if #missing > 0 then
        log("VISE native wardrobe-store API not available (need VISE 0.9.5): missing " .. table.concat(missing, ", "))
        return
    end

    local useZh = false
    local langId: any = 0
    if native_present("LOCALIZATION::GET_CURRENT_LANGUAGE") then
        local okL, resL = native_call("LOCALIZATION::GET_CURRENT_LANGUAGE", "->u32")
        if okL and type(resL) == "number" then
            langId = resL
            -- GTA VI returns a joaat hash for the active language (0xB45136C5 = Simplified Chinese).
            local zhCn = make_joaat("chinese_simp") or 0
            local zhTw = make_joaat("chinese") or 0
            useZh = (resL == 0xB45136C5 or resL == zhCn or resL == zhTw or resL == 9 or resL == 12)
        end
    end

    log(string.format("registering Body Hair L3/L4/L5 into node 0x%08X (lang=%s, locale=%s)", NODE_BODY_HAIR, hex(langId), if useZh then "zh" else "en"))
    local done = 0
    for _, item in ITEMS do
        local hash = item.hash
        local displayName = if useZh then item.name_zh else item.name_en
        if type(hash) ~= "number" or hash == 0 then
            continue
        end

        local how = "refused"
        -- Use Shaved Chest (0x9092F625) as ItemDatabase template: unlike Hairy Chest (0x83675BCE),
        -- Shaved Chest has NO "Award" flag (EA919D92) that could block free mirror application.
        local usedTemplate = TEMPLATE_SHAVED
        local okH, resH = native_call("VISE::_ITEM_INFO_ADD", "u64,u64->i32", hash, TEMPLATE_SHAVED)
        if okH and resH == 1 then
            how = "Shaved template"
        end

        local okName, resName = native_call("VISE::_ITEM_SET_NAME", "u64,buf->i32", hash, text_buffer(displayName))

        if native_present("VISE::_ITEM_INFO_PRELOAD") then
            native_call("VISE::_ITEM_INFO_PRELOAD", "u64,u64->i32", hash, usedTemplate)
        end

        -- VISE 0.9.9+ / 1.0.0: mark each real bodyhairfull hash as its own MetaPed kit so
        -- preload and save-load lookup (#448) resolve the real bodyhairfull asset directly.
        local ownKitRes: any = "n/a"
        if native_present("VISE::_ITEM_OWN_KIT") then
            local _, resK = native_call("VISE::_ITEM_OWN_KIT", "u64->i32", hash)
            ownKitRes = resK
        end

        -- Wait only until the game's item-set lists are loaded: VISE answers -1 (not loaded) or
        -- -2 (busy/fault). Anything >= 0 means the item is in the node lists.
        local placed = false
        for attempt = 1, 480 do
            local okN, resN = native_call("VISE::_ITEM_SET_ADD_TO_NODE", "u64,u64->i32", NODE_BODY_HAIR, hash)
            if okN and type(resN) == "number" and resN >= 0 then
                placed = true
                break
            end
            if not (okN and (resN == -1 or resN == -2)) then
                break
            end
            vise.wait(250)
        end

        -- Register acquire cost / store record (free, cloned from Hairy Chest 0x83675BCE).
        local priced = false
        local priceRes: any = "n/a"
        for attempt = 1, 480 do
            local okS, resS = native_call("VISE::_STORE_ITEM_ADD", "u64,u64,u64->i32", hash, 0, usedTemplate)
            priceRes = resS
            if okS and type(resS) == "number" and resS >= 1 and resS <= 4 then
                priced = true
                break
            end
            if not (okS and (resS == -1 or resS == -2)) then
                break
            end
            vise.wait(250)
        end

        if native_present("VISE::_STORE_ITEM_INFO") then
            native_call("VISE::_STORE_ITEM_INFO", "u64->i32", hash)
        end

        -- NOTE: Do NOT call VISE::_WARDROBE_GRANT here!
        -- The mirror menu treats any item present in the player's inventory (has=true) as already
        -- "Applied" and hides the Apply/Select button, leaving only hover preview.

        if placed and priced then
            done += 1
        end
        log(string.format(
            "%s %s %s : method=%s, name=%s, ownKit=%s, addToNode=%s, storeAdd=%s(%s)",
            if (placed and priced) then "OK" else "FAILED",
            displayName,
            hex(hash),
            how,
            tostring(resName),
            tostring(ownKitRes),
            tostring(placed),
            tostring(priced),
            tostring(priceRes)
        ))
    end

    -- Diagnostic comparison: vanilla Shaved/Hairy vs. our real MetaPed L3/L4/L5 hashes.
    local diagItems = {
        { label = "VanillaShaved", hash = 0x9092F625 },
        { label = "VanillaHairy", hash = TEMPLATE_HAIRY },
        { label = "FluffyL3", hash = 0xE8E570B6 },
        { label = "FluffyL4", hash = 0x9B95D614 },
        { label = "FluffyL5", hash = 0xC1EBA2C7 },
    }
    for _, d in diagItems do
        if d.hash ~= 0 then
            local _, valid = native_call("ITEMDATABASE::_ITEMDATABASE_IS_KEY_VALID", "u32,u32->b", d.hash, 0)
            local _, cat = native_call("ITEMDATABASE::_GET_ITEM_CATEGORY", "u32->u32", d.hash)
            local _, costs = native_call("ITEMDATABASE::_ITEMDATABASE_GET_ACQUIRE_COSTS_COUNT", "u32->i32", d.hash)
            local _, vis = native_call("UNLOCK::UNLOCK_IS_VISIBLE", "u32->b", d.hash)
            local _, unl = native_call("UNLOCK::UNLOCK_IS_UNLOCKED", "u32->b", d.hash)
            local _, slot = native_call("VISE::_WARDROBE_SLOT_OF", "u64->u32", d.hash)
            local _, has = native_call("VISE::_WARDROBE_HAS_ITEM", "u32,u32->b", 0, d.hash)
            log(string.format(
                "DIAG %s (%s): keyValid=%s cat=%s costCnt=%s vis=%s unl=%s slot=%s has=%s",
                d.label,
                hex(d.hash),
                tostring(valid),
                hex(cat),
                tostring(costs),
                tostring(vis),
                tostring(unl),
                hex(slot),
                tostring(has)
            ))
        end
    end

    log(string.format("done: %d of 3 items registered into Body Hair node 0x%08X (startup only, no repeats)", done, NODE_BODY_HAIR))
end)
