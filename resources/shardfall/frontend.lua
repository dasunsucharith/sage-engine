-- Shardfall front end: main menu, new world, loading screen, pause menu and settings
-- (Milestone 2).
--
-- Screens are RML/RCSS files in ui/ (HTML/CSS-like, hot-reloaded on save). This script
-- only opens them and reacts to clicks: gameui.events() reports each click/change with the
-- element's data-action. The settings screen is generated from settings.list() and
-- input.actions(), so new engine or game settings appear automatically.
-- Every visible word comes from lang/<language>.json: @{key} inside the .rml files and
-- i18n.t("key") here, so the game can be translated without touching code.
-- Guides: docs/game_ui.md, docs/settings_and_input.md, docs/translations.md.

Frontend = {
    state = "menu",          -- "splash" | "menu" | "loading" | "playing" | "paused"
    splashing = false,       -- The splash (or its fade over the menu) is on screen
    splashTime = 0.0,
    settingsOpen = false,
    newWorldOpen = false,    -- The New World screen over the main menu
    worldsOpen = false,      -- The Worlds screen (saved worlds)
    autosaveTime = 0.0,
    hasWorld = false,        -- A world was played this session ("Continue" is offered)
    seed = nil,              -- Seed of the world being played
    uiReloads = -1,          -- gameui.reloadCount() when our Lua-set text was last filled in
    focusX = 0.0, focusZ = 0.0, -- What the menu camera circles (the spawn point of a new world)
    docs = {},
    tab = "graphics",
    loadingTime = 0.0,
    tipIndex = 1,
    menuAngle = 0.0,
}

local UI = "resources/shardfall/ui/"
local TABS = { "graphics", "audio", "controls", "gameplay", "accessibility" }

-- Loading tips are loading.tips.1, .2, ... in the language files (a translation may have
-- more or fewer).
local function tipCount()
    local n = 0
    while i18n.has("loading.tips." .. (n + 1)) do n = n + 1 end
    return math.max(n, 1)
end
local function tip(i)
    return i18n.t("loading.tips." .. i)
end

-- Text that goes inside RML markup must be escaped like HTML.
local function esc(s)
    s = tostring(s or "")
    return (s:gsub("&", "&amp;"):gsub("<", "&lt;"):gsub(">", "&gt;"):gsub('"', "&quot;"))
end

local function click()
    audio.playUi("assets/audio/shardfall/ui_click.wav", 0.8)
end

-- Binding names as players know them: binding.<name> / binding.pad.<button> in the
-- language files (Xbox-style short names for the gamepad), else the name itself (letters).
local function prettyBinding(name)
    if name == nil or name == "" then return i18n.get("binding.none", "—") end
    if name:sub(1, 3) == "Pad" then
        local short = name:sub(4)
        return i18n.get("binding.pad." .. short, short)
    end
    return i18n.get("binding." .. name, name)
end

local function formatValue(def, v)
    if v == nil then return "" end
    if def.key == "graphics.fpsLimit" and v == 0 then return i18n.t("settings.unlimited") end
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
    if def.requiresRestart then label = label .. '<span class="restart">' .. esc(i18n.t("settings.restart")) .. "</span>" end
    if def.description ~= "" then label = label .. '<span class="hint">' .. esc(def.description) .. "</span>" end
    label = label .. "</div>"
    if def.type == "bool" then
        return '<div class="row">' .. label .. '<input type="checkbox" ' .. action .. (def.value and ' checked=""' or "") .. "/></div>"
    elseif def.type == "choice" then
        local opts = {}
        for i, c in ipairs(def.choices) do
            -- choiceLabels come translated (setting.<key>.choices.<c>, else choice.<c>).
            local text = def.choiceLabels[i] or c
            opts[#opts + 1] = '<option value="' .. esc(c) .. '"' .. (c == def.value and ' selected=""' or "") .. ">" .. esc(text) .. "</option>"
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
    rows[#rows + 1] = string.format('<div class="row"><div class="label"></div><span class="colhead">%s</span>' ..
        '<span class="colhead">%s</span><span class="colhead">%s</span></div>',
        esc(i18n.t("settings.primary")), esc(i18n.t("settings.secondary")), esc(i18n.t("settings.gamepad")))
    local lastCategory = nil
    for _, a in ipairs(input.actions()) do
        if a.categoryId ~= lastCategory then
            rows[#rows + 1] = '<div class="group">' .. esc(a.category) .. "</div>" -- Uppercased by the style sheet
            lastCategory = a.categoryId
        end
        local buttons = {}
        for slot = 1, 3 do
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
    for _, id in ipairs(TABS) do
        tabs[#tabs + 1] = string.format('<button class="tab%s" data-action="tab:%s">%s</button>',
            id == Frontend.tab and " selected" or "", id, esc(i18n.t("settings.tab." .. id)))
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
    gameui.setText(doc, "status", i18n.t("settings.saved"))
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
        gameui.setText(Frontend.docs.settings, rebindingButton, i18n.t("settings.pressKey"))
        gameui.setClass(Frontend.docs.settings, rebindingButton, "capturing", true)
        gameui.setText(Frontend.docs.settings, "status", i18n.t("settings.pressKeyHelp"))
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
-- Worlds screen (ui/worlds.rml) and New world screen (ui/new_world.rml)
-- ---------------------------------------------------------------------------------------
-- Worlds are saved by the engine (worlds.*, docs/saves.md): the changed chunks plus a
-- world.json with our "game" table (Shardfall.saveData() in main.lua).
local AUTOSAVE_SECONDS = 180

local function playTimeText(seconds)
    local minutes = math.floor((seconds or 0) / 60)
    if minutes < 1 then return i18n.t("worlds.new_one") end
    if minutes < 60 then return i18n.t("worlds.minutes", minutes) end
    return i18n.t("worlds.hours", minutes // 60, minutes % 60)
end

local function worldInfoText()
    local w = worlds.current()
    return w and i18n.t("newWorld.worldInfo", w.name, w.seed) or ""
end

-- Saves the open world (chunks on a worker thread, world.json now). Returns true if saved.
function Frontend.saveWorld()
    if not worlds.current() then return false end
    local ok, err = worlds.save(Shardfall.saveData())
    if not ok then sage.log("[Shardfall] Saving failed: " .. tostring(err)) end
    Frontend.autosaveTime = 0.0
    return ok
end

local function closeWorld()
    if worlds.current() then
        Frontend.saveWorld()
        worlds.close()
    end
end

local pendingDelete = nil -- World id whose Delete button was pressed once ("Delete?")

local function buildWorldList()
    local doc = Frontend.docs.worlds
    local rows = {}
    local list = worlds.list()
    for i, w in ipairs(list) do
        local confirm = pendingDelete == w.id
        rows[#rows + 1] = string.format(
            '<div class="entry"><button class="world" id="w%d" data-action="open:%s"><span class="name">%s</span>' ..
            '<span class="details">%s</span></button><button class="secondary delete%s" id="d%d" data-action="delete:%s">%s</button></div>',
            i, esc(w.id), esc(w.name), esc(i18n.t("worlds.details", w.seed, playTimeText(w.playSeconds))),
            confirm and " confirm" or "", i, esc(w.id), esc(i18n.t(confirm and "worlds.confirmDelete" or "worlds.delete")))
    end
    gameui.setRml(doc, "list", table.concat(rows))
    gameui.setClass(doc, "empty", "show", #list == 0)
    -- Rebuilding replaced the buttons: keep keyboard/gamepad focus on the pending "Delete?".
    for i, w in ipairs(list) do
        if pendingDelete == w.id then gameui.focus(doc, "d" .. i) end
    end
    return #list
end

local function openNewWorld()
    Frontend.newWorldOpen = true
    gameui.setValue(Frontend.docs.newWorld, "name", i18n.t("newWorld.defaultName"))
    gameui.setValue(Frontend.docs.newWorld, "seed", "")
    gameui.show(Frontend.docs.newWorld, true)
end

local function closeNewWorld()
    Frontend.newWorldOpen = false
    gameui.hide(Frontend.docs.newWorld)
end

local function openWorlds()
    pendingDelete = nil
    if buildWorldList() == 0 then -- Nothing to choose from yet: straight to New world
        openNewWorld()
        return
    end
    Frontend.worldsOpen = true
    gameui.show(Frontend.docs.worlds, true)
    gameui.focus(Frontend.docs.worlds, "w1") -- The most recently played world
end

local function closeWorlds()
    Frontend.worldsOpen = false
    gameui.hide(Frontend.docs.worlds)
end

-- Creates a saved world (seed = the text a player typed; empty = random) and starts loading
-- it. Also handy from tools: run_lua { code = "Frontend.createWorld('Aethel', 'Test')" }.
function Frontend.createWorld(seedText, name)
    seedText = tostring(seedText or ""):match("^%s*(.-)%s*$")
    name = tostring(name or ""):match("^%s*(.-)%s*$")
    if name == "" then name = i18n.t("newWorld.defaultName") end
    local seed = seedText ~= "" and seedText or math.random(1, 2147483646)
    closeWorld()
    local info, err = worlds.create(name, seed)
    if not info then
        sage.log("[Shardfall] Could not create the world: " .. tostring(err))
        return false
    end
    Frontend.seed = info.seed
    Frontend.hasWorld = true
    Shardfall.resetForNewWorld(nil)
    closeNewWorld()
    closeWorlds()
    Frontend.setState("loading")
    return true
end

-- Opens a saved world and puts the player back where they left it.
function Frontend.openWorld(id)
    closeWorld()
    local info, err = worlds.open(id)
    if not info then
        sage.log("[Shardfall] Could not open world " .. tostring(id) .. ": " .. tostring(err))
        return false
    end
    Frontend.seed = info.seed
    Frontend.hasWorld = true
    Shardfall.resetForNewWorld(info.game)
    closeWorlds()
    Frontend.setState("loading")
    return true
end

local function handleWorldsEvent(e)
    if e.type ~= "click" then return end
    local a = e.action
    if a == "back" then click(); closeWorlds(); return end
    if a == "new_world" then click(); closeWorlds(); openNewWorld(); return end
    local id = a:match("^open:(.+)$")
    if id then click(); Frontend.openWorld(id); return end
    id = a:match("^delete:(.+)$")
    if id then
        click()
        if pendingDelete == id then -- Second press: really delete
            pendingDelete = nil
            worlds.delete(id)
            if buildWorldList() == 0 then closeWorlds(); openNewWorld() end
        else
            pendingDelete = id
            buildWorldList()
        end
    end
end

local function handleNewWorldEvent(e)
    if e.type ~= "click" then return end
    local a = e.action
    local d = Frontend.docs.newWorld
    if a == "back" then
        click()
        closeNewWorld()
        if #worlds.list() > 0 then openWorlds() end
    elseif a == "random_seed" then
        click()
        gameui.setValue(d, "seed", tostring(math.random(1, 2147483646)))
    elseif a == "create" then
        click()
        Frontend.createWorld(gameui.getValue(d, "seed"), gameui.getValue(d, "name"))
    end
end

-- Autosave every few minutes while playing.
local function updateAutosave(dt)
    if Frontend.state ~= "playing" or not worlds.current() then return end
    Frontend.autosaveTime = Frontend.autosaveTime + dt
    if Frontend.autosaveTime >= AUTOSAVE_SECONDS and Frontend.saveWorld() then
        Shardfall.say(i18n.t("toast.saved"))
    end
end

-- Text this script puts on screen (as opposed to @{key} text in the .rml files) is lost
-- when documents reload (an .rml file was saved, or the language changed): fill it in again.
local function refreshScriptText()
    local d = Frontend.docs
    if Frontend.settingsOpen then Frontend.buildSettings() end
    if Frontend.worldsOpen then buildWorldList() end
    gameui.setText(d.loading, "tip", tip(Frontend.tipIndex))
    gameui.setText(d.pause, "seedinfo", worldInfoText())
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
    Frontend.docs.newWorld = gameui.open(UI .. "new_world.rml")
    Frontend.docs.worlds = gameui.open(UI .. "worlds.rml")
    Frontend.docs.splash = gameui.open(UI .. "splash.rml")
    Frontend.uiReloads = gameui.reloadCount()
    -- Measured runs (--benchmark, --smoke-test, --screenshot) go straight to the menu.
    if sage.isMeasuring() then
        Frontend.setState("menu")
    else
        Frontend.state = "splash"
        Frontend.splashing = true
        Frontend.splashTime = 0.0
        gameui.show(Frontend.docs.splash, true)
    end
end

-- Splash: the parts appear one after another, then it fades out over the main menu.
-- Any key, click or gamepad button skips straight to the fade.
local SPLASH_REVEAL = { { 0.15, "engine" }, { 0.45, "presents" }, { 0.85, "title" }, { 1.25, "line" } }
local SPLASH_FADE, SPLASH_END = 3.2, 3.7

local function updateSplash(dt)
    local d = Frontend.docs
    local before = Frontend.splashTime
    Frontend.splashTime = Frontend.splashTime + dt
    local t = Frontend.splashTime
    for _, step in ipairs(SPLASH_REVEAL) do
        if before < step[1] and t >= step[1] then gameui.setClass(d.splash, step[2], "on", true) end
    end
    local skip = input.wasKeyPressed("Escape") or input.wasKeyPressed("Enter") or input.wasKeyPressed("Space")
        or input.wasMousePressed("Left") or input.wasGamepadPressed("A") or input.wasGamepadPressed("Start")
    for _, e in ipairs(gameui.events()) do
        if e.action == "skip" then skip = true end
    end
    if skip and t < SPLASH_FADE then
        Frontend.splashTime = SPLASH_FADE
        t = SPLASH_FADE
        before = SPLASH_FADE - 0.001
    end
    if before < SPLASH_FADE and t >= SPLASH_FADE then
        -- The menu (and its camera flight) starts under the fading splash.
        Frontend.setState("menu")
        gameui.show(d.splash, true) -- Back on top of the menu
        gameui.setClass(d.splash, "splash", "out", true)
    end
    if t >= SPLASH_END then
        gameui.hide(d.splash)
        Frontend.splashing = false
    end
end

function Frontend.setState(state)
    Frontend.state = state
    local d = Frontend.docs
    if not d.menu then return end
    for _, doc in pairs({ d.menu, d.pause, d.loading }) do gameui.hide(doc) end
    if Frontend.settingsOpen then closeSettings() end
    if Frontend.newWorldOpen then closeNewWorld() end
    if Frontend.worldsOpen then closeWorlds() end
    if state == "menu" then
        gameui.show(d.menu)
        input.setMouseLocked(false)
    elseif state == "loading" then
        Frontend.loadingTime = 0.0
        Frontend.tipIndex = math.random(tipCount())
        gameui.setText(d.loading, "tip", tip(Frontend.tipIndex))
        gameui.show(d.loading)
        input.setMouseLocked(false)
    elseif state == "paused" then
        gameui.setText(d.pause, "seedinfo", worldInfoText())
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
    local fx, fz = Frontend.focusX, Frontend.focusZ
    local cx, cz = fx + math.sin(a) * 46.0, fz + math.cos(a) * 46.0
    local ground = voxel.surfaceY(cx, cz)
    local centre = voxel.surfaceY(fx, fz)
    camera.setPosition(cx, math.max(ground + 16.0, centre + 12.0, 32.0), cz)
    camera.setTarget(fx + math.sin(a + 1.3) * 12.0, math.max(20.0, centre + 4.0), fz + math.cos(a + 1.3) * 12.0)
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
    gameui.setText(Frontend.docs.loading, "detail", i18n.t("loading.detail", done, queued))
    if Frontend.loadingTime > 6.0 then
        Frontend.loadingTime = 0.0
        Frontend.tipIndex = Frontend.tipIndex % tipCount() + 1
        gameui.setText(Frontend.docs.loading, "tip", tip(Frontend.tipIndex))
    end
end

-- Handles menu clicks and Escape. Returns nothing; changes Frontend.state.
function Frontend.update(dt)
    if not Frontend.docs.menu then return end
    if Frontend.splashing then
        updateSplash(dt)
        return
    end

    -- Documents reloaded (language changed, or an .rml file was saved)? Refill our text.
    local reloads = gameui.reloadCount()
    if reloads ~= Frontend.uiReloads then
        Frontend.uiReloads = reloads
        refreshScriptText()
    end

    updateAutosave(dt)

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
        elseif Frontend.newWorldOpen and e.doc == Frontend.docs.newWorld then
            handleNewWorldEvent(e)
        elseif Frontend.worldsOpen and e.doc == Frontend.docs.worlds then
            handleWorldsEvent(e)
        elseif e.type == "click" then
            local a = e.action
            if a == "play" then click(); openWorlds()
            elseif a == "settings" then click(); openSettings()
            elseif a == "credits" then click(); gameui.setClass(Frontend.docs.menu, "credits", "open", true)
            elseif a == "close_credits" then click(); gameui.setClass(Frontend.docs.menu, "credits", "open", false)
            elseif a == "resume" then click(); Frontend.setState("playing")
            elseif a == "quit_to_menu" then click(); closeWorld(); Frontend.setState("menu")
            elseif a == "quit" then closeWorld(); sage.quit()
            end
        end
    end

    -- Escape, or Start / B on a gamepad (B only goes "back" inside menus).
    local back = input.wasKeyPressed("Escape") or input.wasGamepadPressed("Start")
        or (input.wasGamepadPressed("B") and (Frontend.settingsOpen or Frontend.newWorldOpen or Frontend.worldsOpen
            or Frontend.state == "paused"))
    if back and not input.isRebinding() and not captureEnded then
        if Frontend.settingsOpen then click(); closeSettings()
        elseif Frontend.newWorldOpen then
            click()
            closeNewWorld()
            if #worlds.list() > 0 then openWorlds() end
        elseif Frontend.worldsOpen then click(); closeWorlds()
        elseif Frontend.state == "playing" then click(); Frontend.setState("paused")
        elseif Frontend.state == "paused" then click(); Frontend.setState("playing")
        elseif Frontend.state == "menu" then gameui.setClass(Frontend.docs.menu, "credits", "open", false)
        end
    end
end
