-- Shardfall (working title): gameplay for Milestones 1-2.
--
-- What you can do:   walk, sprint, jump, fly (F), break blocks (hold left mouse), place
--                    blocks (right mouse), choose a block (1-9 / mouse wheel), switch
--                    first/third person (V), pause (Esc), debug info (F3). Every control
--                    is an input ACTION (input.json) the player can rebind in Settings.
-- Menus:             frontend.lua (main menu, loading, pause, settings) + ui/*.rml
-- Design document:   docs/shardfall/game-design.md      Engine guide: docs/voxels.md
--
-- Block changes are REQUESTS (voxel.requestBreak / requestPlace). The engine's simulation
-- checks them (in reach? not inside the player?) during the fixed tick and reports the
-- result through voxel.events(). This is the multiplayer-ready pattern from ADR 0003.

local HOTBAR = {
    "grass", "dirt", "stone", "cobblestone", "oak_planks",
    "oak_log", "stone_bricks", "glow_lantern", "shard_crystal",
}
local REACH = 6.0
local BREAK_INTERVAL = 0.22  -- Seconds between broken blocks while holding the button
-- Voxel hero + first-person arm, built by tools/build_voxel_character.py.
local PLAYER_MODEL = "assets/models/shardfall/voxel_hero.glb"
local ARM_MODEL = "assets/models/shardfall/voxel_hero_arm.glb"
local TIME_OF_DAY = 9.5
-- A good place to start: dry land below the snow line (metres; see the generator in
-- scenes/shardfall.json: waterLevel 4, snowHeight 36).
local SPAWN_MIN_HEIGHT, SPAWN_MAX_HEIGHT = 5.5, 28.0

local game = {
    ready = false,           -- The area around the spawn point has loaded
    paused = false,
    thirdPerson = false,
    selected = 1,
    breakTimer = 0.0,
    target = nil,            -- voxel.raycast result under the crosshair
    toast = nil, toastTime = 0.0,
    showDebug = false,
    anim = "",
    camDist = 4.2,           -- Third-person camera distance (smoothed)
    modelLoaded = false,
    armLoaded = false,
    armAnim = "",
    swingTimer = 0.0,        -- > 0 while the mining swing animation plays
    blocksPlaced = 0, blocksBroken = 0,
}
-- Global alias so tools can inspect the game while it runs, e.g. the MCP bridge:
--   run_lua { resource = "shardfall", code = "Shardfall.thirdPerson = true" }
Shardfall = game

local function clamp(v, lo, hi) return math.max(lo, math.min(hi, v)) end

local function say(text)
    game.toast, game.toastTime = text, 2.5
end
game.say = say -- Other scripts show messages too (frontend.lua: "Game saved")

-- Called by the New World screen after voxel.newWorld(): the spawn point must be found
-- again and the session counters start over.
-- Searches outward from the origin (rings every 8 m, up to 320 m) for the first column
-- whose ground is between SPAWN_MIN_HEIGHT and SPAWN_MAX_HEIGHT. voxel.surfaceY asks the
-- generator, so this works before any chunk has loaded.
local function findSpawn()
    for radius = 0, 320, 8 do
        local samples = radius == 0 and 1 or math.max(8, math.floor(radius / 4))
        for i = 0, samples - 1 do
            local a = (i / samples) * math.pi * 2.0
            local x, z = math.cos(a) * radius + 0.25, math.sin(a) * radius + 0.25
            local h = voxel.surfaceY(x, z)
            if h >= SPAWN_MIN_HEIGHT and h <= SPAWN_MAX_HEIGHT then return x, z end
        end
    end
    return 0.25, 0.25
end

-- `saved` is the "game" table from world.json (worlds.open), or nil for a new world.
function game.resetForNewWorld(saved)
    local p = saved and saved.player
    if p and p.x and p.y and p.z then
        game.spawnX, game.spawnZ = p.x, p.z
        game.restore = p -- Put the player back exactly where they were (after the area loads)
    else
        game.spawnX, game.spawnZ = findSpawn()
        game.restore = nil
    end
    Frontend.focusX, Frontend.focusZ = game.spawnX, game.spawnZ -- Stream the land around it
    game.ready = false
    game.target = nil
    game.toast, game.toastTime = nil, 0.0
    game.selected = (saved and saved.selected) or 1
    game.thirdPerson = (saved and saved.thirdPerson) or false
    game.blocksPlaced = (saved and saved.stats and saved.stats.placed) or 0
    game.blocksBroken = (saved and saved.stats and saved.stats.broken) or 0
    Player.flying = false
end

-- What worlds.save() keeps in world.json ("game"): read back by resetForNewWorld.
function game.saveData()
    return {
        player = { x = Player.x, y = Player.y, z = Player.z, yaw = Player.yaw, pitch = Player.pitch, flying = Player.flying },
        selected = game.selected,
        thirdPerson = game.thirdPerson,
        stats = { placed = game.blocksPlaced, broken = game.blocksBroken },
    }
end

-- Settings that need work when they change (fog follows the render distance, etc.).
local applied = {}
local function applyLiveSettings()
    local rd = settings.get("graphics.renderDistance") or 8
    if applied.rd ~= rd then
        applied.rd = rd
        local metres = rd * 16.0
        world.setFog(metres * 0.42, metres * 1.02) -- Hide the edge of the loaded world
    end
    local tod = settings.get("gameplay.timeOfDay") or TIME_OF_DAY
    if applied.tod ~= tod then
        applied.tod = tod
        world.setTimeOfDay(tod)
        Sounds.startAmbience(tod)
    end
end

local function actorTable()
    local ex, ey, ez = Player.eye()
    return {
        eye = { ex, ey, ez },
        feet = { Player.x, Player.y, Player.z },
        halfWidth = Player.halfWidth,
        height = Player.height,
    }
end

function onStart()
    sage.setTitle("Shardfall (working title) | SAGE voxel core")
    if not voxel.isEnabled() then
        sage.log("[Shardfall] This scene has no voxel world. Start with: sage.exe --shardfall")
        return
    end
    -- The voxel world replaces the heightmap terrain and its grass field.
    world.setGrassEnabled(false)
    -- First-person hands are only ~0.3 m from the eye: pull the near clip plane in.
    camera.setClipPlanes(0.06, 900.0)
    -- Effect strengths. Whether each effect is on at all is the player's graphics setting.
    world.setBloom(true, 0.45)
    world.setGodRays(true, 0.35)

    game.modelLoaded = sage.fileExists(PLAYER_MODEL)
    if game.modelLoaded then
        world.spawnModel("player", PLAYER_MODEL, 0, 60, 0)
        world.setVisible("player", false)
    else
        sage.log("[Shardfall] Missing " .. PLAYER_MODEL .. ": run  python tools/build_voxel_character.py")
    end
    game.armLoaded = sage.fileExists(ARM_MODEL)
    if game.armLoaded then
        world.spawnModel("fp_arm", ARM_MODEL, 0, 60, 0)
        world.setVisible("fp_arm", false)
    end
    game.thirdPerson = settings.get("gameplay.startCamera") == "third"
    applyLiveSettings()
    Hud.init(HOTBAR)
    Frontend.init() -- Main menu over a slow flight across the world
    camera.cut()
end

local function updateCamera()
    local ex, ey, ez = Player.eye()
    local dx, dy, dz = Player.lookDirection()
    if not game.thirdPerson then
        camera.setPosition(ex, ey, ez)
        camera.setTarget(ex + dx, ey + dy, ez + dz)
        camera.setFov(settings.get("graphics.fov") or 72)
        return
    end
    -- Over-the-shoulder camera that pulls in instead of clipping through blocks.
    local yr = math.rad(Player.yaw)
    local sx, sz = -math.cos(yr) * 0.45, math.sin(yr) * 0.45 -- Shoulder offset (to the right)
    local px, py, pz = ex + sx, ey + 0.25, ez + sz
    local want = 4.2
    local hit = voxel.raycast(px, py, pz, -dx, -dy, -dz, want + 0.3)
    if hit then want = math.max(0.6, hit.distance - 0.3) end
    game.camDist = (want < game.camDist) and want or (game.camDist + (want - game.camDist) * 0.12)
    camera.setPosition(px - dx * game.camDist, py - dy * game.camDist, pz - dz * game.camDist)
    camera.setTarget(px + dx * 4.0, py + dy * 4.0, pz + dz * 4.0)
    camera.setFov((settings.get("graphics.fov") or 72) - 2)
end

local function updateModel()
    if not game.modelLoaded then return end
    world.setVisible("player", game.thirdPerson)
    if not game.thirdPerson then return end
    world.setPosition("player", Player.x, Player.y - Player.stepOffset, Player.z)
    world.setRotation("player", 0.0, Player.yaw, 0.0)
    if game.swingTimer > 0 then return end -- Let the mining swing finish
    local anim = "Idle"
    if Player.flying then anim = "Fly"
    elseif not Player.onGround then anim = "Jump"
    elseif Player.speedNow > 5.2 then anim = "Run"
    elseif Player.speedNow > 0.4 then anim = "Walk" end
    if anim ~= game.anim then
        world.playAnimation("player", anim, true, 1.0, 0.2)
        game.anim = anim
    end
end

-- The first-person arm hangs from an invisible shoulder just right of and below the eye,
-- and turns with the view (yaw, then pitch), so it always sits in the lower right corner.
local function updateArm()
    if not game.armLoaded then return end
    local show = not game.thirdPerson
    world.setVisible("fp_arm", show)
    if not show then return end
    local ex, ey, ez = Player.eye()
    local fx, fy, fz = Player.lookDirection()
    local yr = math.rad(Player.yaw)
    local rx, rz = -math.cos(yr), math.sin(yr)           -- Right (horizontal)
    local ux, uy, uz = -rz * fy, rz * fx - rx * fz, rx * fy  -- Camera up = right x forward
    local bobT = sage.getTime() * 9.0
    local bobbing = settings.get("gameplay.viewBobbing") and not settings.get("accessibility.reduceMotion")
    local bob = (bobbing and Player.onGround and Player.speedNow > 0.4) and 0.012 or 0.0
    local px = ex + rx * 0.31 - ux * 0.25 + fx * 0.02
    local py = ey - uy * 0.25 + fy * 0.02 + math.sin(bobT) * bob
    local pz = ez + rz * 0.31 - uz * 0.25 + fz * 0.02
    world.setPosition("fp_arm", px, py, pz) -- Blended between ticks, like the camera
    world.setRotation("fp_arm", -Player.pitch, Player.yaw + 9.0, 0.0) -- Angled slightly inward
    local want = (game.swingTimer > 0) and "Swing" or ((Player.onGround and Player.speedNow > 0.4) and "Walk" or "Idle")
    if want ~= game.armAnim then
        world.playAnimation("fp_arm", want, want ~= "Swing", 1.0, 0.08)
        game.armAnim = want
    end
end

local function startSwing()
    game.swingTimer = 0.3
    if game.thirdPerson and game.modelLoaded then
        world.playAnimation("player", "Swing", false, 1.0, 0.05)
        game.anim = "Swing"
    end
    game.armAnim = "" -- Restart the first-person swing
end

local function handleBlocks(dt)
    local ex, ey, ez = Player.eye()
    local dx, dy, dz = Player.lookDirection()
    game.target = voxel.raycast(ex, ey, ez, dx, dy, dz, REACH)

    game.breakTimer = math.max(0.0, game.breakTimer - dt)
    game.swingTimer = math.max(0.0, game.swingTimer - dt)
    if input.isActionDown("break") and game.breakTimer <= 0.0 then
        if game.target then
            voxel.requestBreak(game.target.x, game.target.y, game.target.z, actorTable())
        end
        startSwing() -- Swing at the air too: it feels responsive
        game.breakTimer = BREAK_INTERVAL
    end
    if not input.isActionDown("break") then game.breakTimer = 0.0 end

    if game.target and input.wasActionPressed("place") then
        local t = game.target
        voxel.requestPlace(t.px, t.py, t.pz, HOTBAR[game.selected], actorTable())
        startSwing()
    end

    -- What the simulation actually did with our requests.
    for _, e in ipairs(voxel.events()) do
        if e.type == "changed" then
            local cx, cy, cz = voxel.blockCenter(e.x, e.y, e.z)
            if e.new == 0 then
                game.blocksBroken = game.blocksBroken + 1
                Sounds.block("break", e.old, cx, cy, cz, 1.0)
            else
                game.blocksPlaced = game.blocksPlaced + 1
                Sounds.block("place", e.new, cx, cy, cz, 0.9)
            end
        elseif e.reason then
            say(i18n.t("toast.cantDo", i18n.get("reject." .. (e.reasonCode or ""), e.reason)))
            Sounds.ui("ui_click", 0.5, 0.7)
        end
    end
end

local function handleHotbar()
    local before = game.selected
    for i = 1, #HOTBAR do
        if input.wasKeyPressed(tostring(i)) then game.selected = i end
    end
    local wheel = input.getMouseWheel()
    if wheel > 0 or input.wasActionPressed("hotbar_prev") then game.selected = (game.selected - 2) % #HOTBAR + 1 end
    if wheel < 0 or input.wasActionPressed("hotbar_next") then game.selected = game.selected % #HOTBAR + 1 end
    if game.selected ~= before then Sounds.ui("ui_select", 0.6, 0.9 + game.selected * 0.03) end
end

-- Footsteps, jumps and landings use the block under the player's feet.
local function movementSounds()
    if Player.flying then return end
    if Player.justJumped then
        local id = Sounds.groundBlock(Player.x, Player.y, Player.z)
        Sounds.ui("jump", 0.5)
        if id then Sounds.block("step", id, Player.x, Player.y, Player.z, 0.7) end
        Sounds.resetSteps()
    end
    if Player.landedSpeed > 3.0 then
        local id = Sounds.groundBlock(Player.x, Player.y, Player.z)
        local loud = math.min(1.0, Player.landedSpeed / 12.0)
        Sounds.ui("land", 0.3 + 0.6 * loud)
        if id then Sounds.block("step", id, Player.x, Player.y, Player.z, 0.6 + 0.4 * loud) end
        Sounds.resetSteps()
    end
    if Player.onGround then Sounds.footsteps(Player.movedThisTick, Player.sprinting) end
end

local debugTimer, debugLines = 0.0, nil
local function debugInfo(dt)
    if not game.showDebug then return nil end
    debugTimer = debugTimer - dt
    if debugTimer > 0 and debugLines then return debugLines end
    debugTimer = 0.25 -- Four refreshes a second are plenty for numbers
    local s = voxel.stats()
    local bx, by, bz = voxel.worldToBlock(Player.x, Player.y, Player.z)
    debugLines = {
        string.format("Feet %.2f %.2f %.2f m  (block %d %d %d)", Player.x, Player.y, Player.z, bx, by, bz),
        string.format("Chunks %d loaded, %d drawn, %d quads", s.loadedChunks, s.meshedChunks, s.quads),
        string.format("Workers: %d jobs, gen %.2f ms, mesh %.2f ms per chunk", s.pendingJobs, s.avgGenerateMs, s.avgMeshMs),
        string.format("Block memory %.1f MB, view %d chunks", s.memoryMB, s.viewDistance),
        string.format("Placed %d, broken %d, %s, %s", game.blocksPlaced, game.blocksBroken,
            Player.flying and "flying" or (Player.onGround and "on ground" or "in air"),
            game.thirdPerson and "3rd person" or "1st person"),
    }
    return debugLines
end

local function updateHud(dt)
    local inGame = Frontend.state == "playing" or Frontend.state == "paused"
    Hud.show(inGame)
    if not inGame then return end
    Hud.update({
        hotbar = HOTBAR,
        selected = game.selected,
        target = (Frontend.state == "playing") and game.target or nil,
        showLabel = settings.get("gameplay.blockLabel"),
        toast = game.toast,
        toastTime = game.toastTime,
        debugLines = debugInfo(dt),
    })
end

local function hideCharacter()
    if game.modelLoaded then world.setVisible("player", false) end
    if game.armLoaded then world.setVisible("fp_arm", false) end
end

function onTick(dt)
    if not voxel.isEnabled() then return end
    game.toastTime = math.max(0.0, game.toastTime - dt)
    applyLiveSettings()
    Frontend.update(dt)
    updateHud(dt)
    local state = Frontend.state

    if state == "menu" then
        hideCharacter()
        Frontend.menuCamera(dt)
        return
    end
    if state == "loading" then
        -- Chunks stream in on worker threads; spawn once the ground under us exists.
        local sx, sz = game.spawnX or 0.25, game.spawnZ or 0.25
        local r = game.restore
        local ready = voxel.isAreaReady(sx, r and r.y or voxel.surfaceY(sx, sz), sz)
        Frontend.updateLoading(dt, ready)
        if ready and not game.ready then
            if r then
                Player.x, Player.y, Player.z = r.x, r.y, r.z
                Player.yaw, Player.pitch = r.yaw or Player.yaw, r.pitch or Player.pitch
                Player.flying = r.flying or false
                Player.vy = 0.0
            else
                Player.spawnAt(sx, sz)
            end
            game.ready = true
        end
        if game.ready and Frontend.loadingTime > 0.8 then
            Frontend.setState("playing")
            camera.cut()
            say(i18n.t("toast.welcome"))
        else
            Frontend.menuCamera(dt)
        end
        return
    end
    if state ~= "playing" or Frontend.settingsOpen then return end

    if input.wasActionPressed("debug") then game.showDebug = not game.showDebug end
    if input.wasActionPressed("camera") then
        game.thirdPerson = not game.thirdPerson
        game.anim = ""
        camera.cut()
        Sounds.ui("toggle", 0.6, 1.1)
    end
    if input.wasActionPressed("fly") then
        Player.flying = not Player.flying
        say(Player.flying and i18n.t("toast.flying") or i18n.t("toast.walking"))
        Sounds.ui("toggle", 0.7, Player.flying and 1.25 or 0.85)
    end
    handleHotbar()
    Player.look(dt)
    Player.update(dt)
    movementSounds()
    handleBlocks(dt)
    updateCamera()
    updateModel()
    updateArm()
end

-- ---------------------------------------------------------------------------------------
-- Fallback HUD (Dear ImGui), used only if RmlUi isn't available. The real HUD is hud.lua.
-- ---------------------------------------------------------------------------------------
local function drawHotbar(w, h)
    local slot, gap = 52, 6
    local total = #HOTBAR * slot + (#HOTBAR - 1) * gap
    local x0, y0 = (w - total) * 0.5, h - slot - 22
    ui.drawRect(x0 - 8, y0 - 8, total + 16, slot + 16, 0.05, 0.06, 0.08, 0.55, true, 10)
    for i, name in ipairs(HOTBAR) do
        local x = x0 + (i - 1) * (slot + gap)
        local sel = (i == game.selected)
        ui.drawRect(x, y0, slot, slot, sel and 0.95 or 0.25, sel and 0.85 or 0.27, sel and 0.45 or 0.3, sel and 0.35 or 0.45, true, 6)
        ui.drawRect(x, y0, slot, slot, 1, 1, 1, sel and 0.95 or 0.25, false, 6)
        ui.drawText(x + 5, y0 + 4, tostring(i), 1, 1, 1, 0.8, 0.9)
        local short = name:gsub("_", " ")
        if #short > 8 then short = short:sub(1, 7) .. "." end
        ui.drawText(x + 4, y0 + slot - 18, short, 1, 1, 1, 0.9, 0.8)
    end
    local label = HOTBAR[game.selected]:gsub("_", " ")
    local tw = ui.measureText(label, 1.2)
    ui.drawText((w - tw) * 0.5, y0 - 34, label, 1, 1, 1, 0.95, 1.2)
end

function onRenderUI()
    if not voxel.isEnabled() then return end
    if Hud.doc then return end -- RmlUi HUD in use
    if Frontend.state ~= "playing" and Frontend.state ~= "paused" then return end
    local w, h = ui.getViewportSize()
    if ui.beginOverlay("shardfall_hud") then
        do
            -- Crosshair
            local cx, cy = w * 0.5, h * 0.5
            local a = game.target and 0.95 or 0.55
            ui.drawLine(cx - 9, cy, cx + 9, cy, 1, 1, 1, a, 2)
            ui.drawLine(cx, cy - 9, cx, cy + 9, 1, 1, 1, a, 2)
            if game.target and Frontend.state == "playing" and settings.get("gameplay.blockLabel") then
                local label = game.target.name:gsub("_", " ")
                ui.drawText(cx + 16, cy + 10, label, 1, 1, 1, 0.75, 0.9)
            end
            drawHotbar(w, h)
            if game.toastTime > 0 and game.toast then
                local alpha = math.min(1.0, game.toastTime)
                local tw = ui.measureText(game.toast, 1.1)
                ui.drawRect((w - tw) * 0.5 - 12, 24, tw + 24, 34, 0.05, 0.06, 0.08, 0.6 * alpha, true, 8)
                ui.drawText((w - tw) * 0.5, 31, game.toast, 1, 1, 1, alpha, 1.1)
            end
            if game.showDebug then
                local s = voxel.stats()
                local bx, by, bz = voxel.worldToBlock(Player.x, Player.y, Player.z)
                local lines = {
                    string.format("Feet %.2f %.2f %.2f m  (block %d %d %d)", Player.x, Player.y, Player.z, bx, by, bz),
                    string.format("Chunks %d loaded, %d drawn, %d quads", s.loadedChunks, s.meshedChunks, s.quads),
                    string.format("Workers: %d jobs, gen %.2f ms, mesh %.2f ms per chunk", s.pendingJobs, s.avgGenerateMs, s.avgMeshMs),
                    string.format("Block memory %.1f MB, view %d chunks", s.memoryMB, s.viewDistance),
                    string.format("Placed %d, broken %d, %s, %s", game.blocksPlaced, game.blocksBroken,
                        Player.flying and "flying" or (Player.onGround and "on ground" or "in air"),
                        game.thirdPerson and "3rd person" or "1st person"),
                }
                ui.drawRect(10, 10, 470, #lines * 20 + 14, 0.02, 0.03, 0.05, 0.6, true, 6)
                for i, line in ipairs(lines) do ui.drawText(18, 16 + (i - 1) * 20, line, 0.85, 1, 0.85, 1, 1.0) end
            end
        end
    end
    ui.endWindow()

end

function onShutdown()
    -- Quitting (or a script reload) never loses progress in an open world.
    if worlds.current() then worlds.save(game.saveData()) end
    input.setMouseLocked(false)
    Sounds.stopAmbience()
end
