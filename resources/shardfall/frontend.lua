-- Shardfall front end: main menu, loading screen, pause menu and settings (Milestone 2).
--
-- Screens are RML/RCSS files in ui/ (HTML/CSS-like, hot-reloaded on save). This script
-- only opens them and reacts to clicks: gameui.events() reports each click/change with the
-- element's data-action. The settings screen is generated from settings.list() and
-- input.actions(), so new engine or game settings appear automatically.
-- Guides: docs/game_ui.md, docs/settings_and_input.md.

Frontend = {
    state = "menu",          -- "menu" | "loading" | "playing" | "paused"
    settingsOpen = false,
    docs = {},
    tab = "graphics",
    loadingTime = 0.0,
    tipIndex = 1,
    menuAngle = 0.0,
}

local UI = "resources/shardfall/ui/"
local TABS = {
    { id = "graphics", label = "Graphics" },
    { id = "audio", label = "Audio" },
    { id = "controls", label = "Controls" },
    { id = "gameplay", label = "Gameplay" },
    { id = "accessibility", label = "Accessibility" },
}
local TIPS = {
    "Single blocks are climbed automatically: no need to jump up every step.",
    "Press V to switch between first and third person.",
    "Press F to fly. Space goes up, Ctrl goes down.",
    "Every control can be rebound in Settings > Controls.",
    "The shard on your chest is where Pip sleeps. Restore the Heartstones to wake it.",
}

-- Text that goes inside RML markup must be escaped like HTML.
local function esc(s)
    s = tostring(s or "")
    return (s:gsub("&", "&amp;"):gsub("<", "&lt;"):gsub(">", "&gt;"):gsub('"', "&quot;"))
end

local function capitalize(s)
    return (s:gsub("^%l", string.upper))
end

local function click()
    audio.playUi("assets/audio/shardfall/ui_click.wav", 0.8)
end

local function prettyBinding(name)
    if name == nil or name == "" then return "—" end
    local nice = {
        MouseLeft = "Left mouse", MouseRight = "Right mouse", MouseMiddle = "Middle mouse",
        LeftShift = "Left Shift", RightShift = "Right Shift", LeftControl = "Left Ctrl", RightControl = "Right Ctrl",
    }
    return nice[name] or name
end

local function formatValue(def, v)
    if v == nil then return "" end
    if def.key == "graphics.fpsLimit" and v == 0 then return "Unlimited" end
    if def.unit == "%" then return string.format("%d%%", math.floor(v * 100 + 0.5)) end
    if def.type == "int" then return string.format("%d%s", v, def.unit ~= "" and (" " .. def.unit) or "") end
    if def.step and def.step >= 1 then return string.format("%d%s", math.floor(v + 0.5), def.unit) end
    if def.step and def.step >= 0.5 then return string.format("%.1f%s", v, def.unit) end
    return string.format("%.2f%s", v, def.unit)
end

-- ---------------------------------------------------------------------------------------
-- Settings screen
-- ---------------------------------------------------------------------------------------
local defsByKey = {}

local function settingRow(def)
    defsByKey[def.key] = def
    local action = 'id="ctl_' .. esc(def.key) .. '" data-action="set:' .. esc(def.key) .. '"'
    local label = '<div class="label">' .. esc(def.label)
    if def.requiresRestart then label = label .. '<span class="restart">(restart)</span>' end
    if def.description ~= "" then label = label .. '<span class="hint">' .. esc(def.description) .. "</span>" end
    label = label .. "</div>"
    if def.type == "bool" then
        return '<div class="row">' .. label .. '<input type="checkbox" ' .. action .. (def.value and ' checked=""' or "") .. "/></div>"
    elseif def.type == "choice" then
        local opts = {}
        for _, c in ipairs(def.choices) do
            opts[#opts + 1] = '<option value="' .. esc(c) .. '"' .. (c == def.value and ' selected=""' or "") .. ">" .. esc(capitalize(c)) .. "</option>"
        end
        return '<div class="row">' .. label .. "<select " .. action .. ">" .. table.concat(opts) .. "</select></div>"
    elseif def.type == "int" or def.type == "float" then
        local step = def.step > 0 and def.step or (def.type == "int" and 1 or 0.01)
        return string.format('<div class="row">%s<input type="range" %s min="%s" max="%s" step="%s" value="%s"/><div class="value" id="val_%s">%s</div></div>',
            label, action, def.min, def.max, step, def.value, esc(def.key), esc(formatValue(def, def.value)))
    end
    return ""
end

local function controlsRows()
    local rows = {}
    -- Mouse settings first (the engine's "controls" category), then every action by category.
    for _, def in ipairs(settings.list("controls")) do rows[#rows + 1] = settingRow(def) end
    local lastCategory = nil
    for _, a in ipairs(input.actions()) do
        if a.category ~= lastCategory then
            rows[#rows + 1] = '<div class="group">' .. esc(a.category:upper()) .. "</div>"
            lastCategory = a.category
        end
        local buttons = {}
        for slot = 1, 2 do
            local id = "bind_" .. a.name .. "_" .. slot
            buttons[#buttons + 1] = string.format('<button class="small" id="%s" data-action="bind:%s:%d">%s</button>',
                esc(id), esc(a.name), slot, esc(prettyBinding(a.bindings[slot])))
        end
        rows[#rows + 1] = '<div class="row"><div class="label">' .. esc(a.label) .. "</div>" .. table.concat(buttons) .. "</div>"
    end
    return table.concat(rows)
end

function Frontend.buildSettings()
    local doc = Frontend.docs.settings
    local tabs = {}
    for _, t in ipairs(TABS) do
        tabs[#tabs + 1] = string.format('<button class="tab%s" data-action="tab:%s">%s</button>',
            t.id == Frontend.tab and " selected" or "", t.id, t.label)
    end
    gameui.setRml(doc, "tabs", table.concat(tabs))
    local rows
    if Frontend.tab == "controls" then
        rows = controlsRows()
    else
        local list = {}
        for _, def in ipairs(settings.list(Frontend.tab)) do list[#list + 1] = settingRow(def) end
        rows = table.concat(list)
    end
    gameui.setRml(doc, "content", rows)
    gameui.setText(doc, "status", "Changes apply and save immediately.")
end

function Frontend.openSettings(tab)
    if tab then Frontend.tab = tab end
    Frontend.settingsOpen = true
    Frontend.buildSettings()
    gameui.show(Frontend.docs.settings, true)
end
local openSettings = Frontend.openSettings

local function closeSettings()
    input.cancelRebind()
    Frontend.settingsOpen = false
    gameui.hide(Frontend.docs.settings)
end

local rebindingButton = nil

local function handleSettingsEvent(e)
    local action = e.action
    if action == "back" then click(); closeSettings(); return end
    if action == "reset_tab" then
        click()
        if Frontend.tab == "controls" then input.resetBindings(); settings.reset("controls")
        else settings.reset(Frontend.tab) end
        Frontend.buildSettings()
        return
    end
    local tab = action:match("^tab:(.+)$")
    if tab then click(); Frontend.tab = tab; Frontend.buildSettings(); return end

    local name, slot = action:match("^bind:([^:]+):(%d)$")
    if name and e.type == "click" then
        click()
        input.startRebind(name, tonumber(slot))
        rebindingButton = "bind_" .. name .. "_" .. slot
        gameui.setText(Frontend.docs.settings, rebindingButton, "Press a key...")
        gameui.setClass(Frontend.docs.settings, rebindingButton, "capturing", true)
        gameui.setText(Frontend.docs.settings, "status", "Press a key or mouse button (Esc cancels).")
        return
    end

    local key = action:match("^set:(.+)$")
    if key and e.type == "change" then
        local def = defsByKey[key]
        if not def then return end
        local value = e.value
        if def.type == "bool" then value = (value == "true")
        elseif def.type == "int" or def.type == "float" then value = tonumber(value) end
        if value == nil or value == settings.get(key) then return end
        if key == "graphics.preset" then
            if value ~= "custom" and settings.applyPreset(key, value) then Frontend.buildSettings() end
            return
        end
        local ok, err = settings.set(key, value)
        if not ok then gameui.setText(Frontend.docs.settings, "status", err) return end
        if def.type ~= "bool" and def.type ~= "choice" then
            gameui.setText(Frontend.docs.settings, "val_" .. key, formatValue(def, settings.get(key)))
        end
        -- A graphics option the presets control switches the preset to Custom: show it.
        if Frontend.tab == "graphics" and settings.get("graphics.preset") == "custom" then
            Frontend.presetDirty = true
        end
    end
end

-- ---------------------------------------------------------------------------------------
-- Screens and states
-- ---------------------------------------------------------------------------------------
function Frontend.init()
    if not gameui.isAvailable() then
        sage.log("[Shardfall] Game UI unavailable: starting straight into the world.")
        Frontend.state = "loading"
        return
    end
    Frontend.docs.menu = gameui.open(UI .. "main_menu.rml")
    Frontend.docs.pause = gameui.open(UI .. "pause_menu.rml")
    Frontend.docs.loading = gameui.open(UI .. "loading.rml")
    Frontend.docs.settings = gameui.open(UI .. "settings.rml")
    Frontend.setState("menu")
end

function Frontend.setState(state)
    Frontend.state = state
    local d = Frontend.docs
    if not d.menu then return end
    for _, doc in pairs({ d.menu, d.pause, d.loading }) do gameui.hide(doc) end
    if Frontend.settingsOpen then closeSettings() end
    if state == "menu" then
        gameui.show(d.menu)
        input.setMouseLocked(false)
    elseif state == "loading" then
        Frontend.loadingTime = 0.0
        Frontend.tipIndex = math.random(#TIPS)
        gameui.setText(d.loading, "tip", TIPS[Frontend.tipIndex])
        gameui.show(d.loading)
        input.setMouseLocked(false)
    elseif state == "paused" then
        gameui.show(d.pause, true)
        input.setMouseLocked(false)
    elseif state == "playing" then
        input.setMouseLocked(true)
    end
end

-- Slow camera flight around the spawn point behind the main menu.
function Frontend.menuCamera(dt)
    Frontend.menuAngle = Frontend.menuAngle + dt * 0.035
    local a = Frontend.menuAngle
    local cx, cz = math.sin(a) * 46.0, math.cos(a) * 46.0
    local ground = voxel.surfaceY(cx, cz)
    camera.setPosition(cx, math.max(ground + 16.0, 32.0), cz)
    camera.setTarget(math.sin(a + 1.3) * 12.0, 20.0, math.cos(a + 1.3) * 12.0)
    camera.setFov(60)
end

-- Progress of world loading: 0..1 and a description.
function Frontend.updateLoading(dt, spawnReady)
    Frontend.loadingTime = Frontend.loadingTime + dt
    local s = voxel.stats()
    local queued = (s.queuedForGeneration or 0) + (s.queuedForMeshing or 0) + (s.pendingJobs or 0)
    local done = s.loadedChunks or 0
    local fraction = (done + queued) > 0 and done / (done + queued) or 0
    if spawnReady then fraction = math.max(fraction, 0.9) end
    gameui.setStyle(Frontend.docs.loading, "bar", "width", string.format("%d%%", math.floor(fraction * 100)))
    gameui.setText(Frontend.docs.loading, "detail", string.format("%d chunks ready, %d to go", done, queued))
    if Frontend.loadingTime > 6.0 then
        Frontend.loadingTime = 0.0
        Frontend.tipIndex = Frontend.tipIndex % #TIPS + 1
        gameui.setText(Frontend.docs.loading, "tip", TIPS[Frontend.tipIndex])
    end
end

-- Handles menu clicks and Escape. Returns nothing; changes Frontend.state.
function Frontend.update(dt)
    if not Frontend.docs.menu then return end

    -- Finished a key capture? Refresh the controls list. (The Escape that cancels a capture
    -- must not also close the settings screen, hence captureEnded.)
    local captureEnded = rebindingButton ~= nil and not input.isRebinding()
    if captureEnded then
        rebindingButton = nil
        Frontend.buildSettings()
    end
    if Frontend.presetDirty then
        Frontend.presetDirty = false
        gameui.setValue(Frontend.docs.settings, "ctl_graphics.preset", "custom")
    end

    for _, e in ipairs(gameui.events()) do
        if Frontend.settingsOpen and e.doc == Frontend.docs.settings then
            handleSettingsEvent(e)
        elseif e.type == "click" then
            local a = e.action
            if a == "play" then click(); Frontend.setState("loading")
            elseif a == "settings" then click(); openSettings()
            elseif a == "credits" then click(); gameui.setClass(Frontend.docs.menu, "credits", "open", true)
            elseif a == "close_credits" then click(); gameui.setClass(Frontend.docs.menu, "credits", "open", false)
            elseif a == "resume" then click(); Frontend.setState("playing")
            elseif a == "quit_to_menu" then click(); Frontend.setState("menu")
            elseif a == "quit" then sage.quit()
            end
        end
    end

    if input.wasKeyPressed("Escape") and not input.isRebinding() and not captureEnded then
        if Frontend.settingsOpen then click(); closeSettings()
        elseif Frontend.state == "playing" then click(); Frontend.setState("paused")
        elseif Frontend.state == "paused" then click(); Frontend.setState("playing")
        elseif Frontend.state == "menu" then gameui.setClass(Frontend.docs.menu, "credits", "open", false)
        end
    end
end
