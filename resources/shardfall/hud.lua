-- Shardfall in-game HUD (ui/hud.rml): crosshair, block label, hotbar with block icons,
-- messages and the F3 debug panel. Drawn with RmlUi like the menus (docs/game_ui.md).
--
-- The HUD only changes the page when something actually changed (a different target
-- block, a new hotbar slot...), so it costs almost nothing per tick.

Hud = { doc = nil, shown = false, last = {}, hotbar = {}, reloads = -1 }

local ICONS = "../../../assets/textures/blocks/icons/" -- Relative to ui/hud.rml

local function esc(s)
    return (tostring(s or ""):gsub("&", "&amp;"):gsub("<", "&lt;"):gsub(">", "&gt;"):gsub('"', "&quot;"))
end

-- Block names come from the language files (block.<name>), else "oak_log" -> "Oak log".
local function pretty(name)
    name = tostring(name or "")
    if name == "" then return "" end
    return i18n.get("block." .. name, (name:gsub("_", " "):gsub("^%l", string.upper)))
end

-- Sets text only when it differs from what is on screen.
local function setText(id, text)
    if Hud.last[id] ~= text then
        Hud.last[id] = text
        gameui.setText(Hud.doc, id, text)
    end
end

local function setClass(id, cls, on)
    local key = id .. "." .. cls
    if Hud.last[key] ~= on then
        Hud.last[key] = on
        gameui.setClass(Hud.doc, id, cls, on)
    end
end

function Hud.init(hotbar)
    if not gameui.isAvailable() then return end
    Hud.doc = gameui.open("resources/shardfall/ui/hud.rml")
    Hud.setHotbar(hotbar)
end

function Hud.setHotbar(hotbar)
    if not Hud.doc then return end
    Hud.hotbar = hotbar
    Hud.reloads = gameui.reloadCount()
    local slots = {}
    for i, name in ipairs(hotbar) do
        slots[#slots + 1] = string.format('<div class="slot" id="slot%d"><img src="%s%s.png"/><span class="key">%d</span></div>',
            i, ICONS, esc(name), i)
    end
    gameui.setRml(Hud.doc, "hotbar", table.concat(slots))
    Hud.last = {}
end

function Hud.show(visible)
    if not Hud.doc or Hud.shown == visible then return end
    Hud.shown = visible
    if visible then gameui.show(Hud.doc) else gameui.hide(Hud.doc) end
end

-- state = { hotbar, selected, target (raycast or nil), showLabel, toast, toastTime, debugLines or nil }
function Hud.update(state)
    -- Outline the block under the crosshair (drawn by the engine's voxel shader).
    local t = state.target
    local key = t and (t.x .. "," .. t.y .. "," .. t.z) or ""
    if Hud.last.highlight ~= key then
        Hud.last.highlight = key
        if t then voxel.setHighlight(t.x, t.y, t.z) else voxel.setHighlight() end
    end
    if not Hud.doc or not Hud.shown then return end
    -- The page reloaded (language change, or ui/hud.rml saved): build the hotbar again and
    -- forget what we think is on screen.
    if gameui.reloadCount() ~= Hud.reloads then Hud.setHotbar(Hud.hotbar) end
    for i = 1, #state.hotbar do setClass("slot" .. i, "selected", i == state.selected) end
    setText("selname", pretty(state.hotbar[state.selected]))
    setClass("crosshair", "idle", state.target == nil)
    setText("target", (state.target and state.showLabel) and pretty(state.target.name) or "")
    local toastOn = state.toastTime > 0 and state.toast ~= nil
    if toastOn then setText("toast-text", state.toast) end
    setClass("toast", "show", toastOn)
    setClass("debug", "show", state.debugLines ~= nil)
    if state.debugLines then
        local rml = {}
        for _, line in ipairs(state.debugLines) do rml[#rml + 1] = "<div>" .. esc(line) .. "</div>" end
        local joined = table.concat(rml)
        if Hud.last.debug ~= joined then
            Hud.last.debug = joined
            gameui.setRml(Hud.doc, "debug", joined)
        end
    end
end
