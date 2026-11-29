-- Shardfall sound effects.
--
-- Block sounds come from each block's "sound" group in blocks/*.json (grass, stone, wood...).
-- Files are assets/audio/shardfall/<group>_<kind>_<n>.wav, made by
-- tools/generate_voxel_sounds.py. Every play picks a random variant and a slightly random
-- pitch, so repeated footsteps never sound like a machine gun of identical clips.

Sounds = {}

local DIR = "assets/audio/shardfall/"
local VARIANTS = { ["break"] = 3, place = 2, step = 4 }
local groupOf = {}      -- block id -> sound group (cached)
local known = {}        -- group -> true if its files exist

local function groupExists(group)
    if known[group] == nil then
        known[group] = sage.fileExists(DIR .. group .. "_step_1.wav")
        if not known[group] then
            sage.log("[Shardfall] No sounds for group '" .. group .. "' in " .. DIR .. " (using 'stone')")
        end
    end
    return known[group]
end

-- Sound group of a block id ("stone" if unknown).
function Sounds.groupOf(id)
    if not id or id == 0 then return nil end
    local g = groupOf[id]
    if not g then
        local info = voxel.blockInfo(id)
        g = (info and info.sound) or "stone"
        if not groupExists(g) then g = "stone" end
        groupOf[id] = g
    end
    return g
end

-- kind = "break" | "place" | "step"; position in metres (3D sound), volume 0..1.
function Sounds.block(kind, id, x, y, z, volume)
    local group = Sounds.groupOf(id)
    if not group then return end
    local file = string.format("%s%s_%s_%d.wav", DIR, group, kind, math.random(VARIANTS[kind]))
    local pitch = 0.92 + math.random() * 0.16
    audio.playSfx3D(file, x, y, z, volume or 1.0, 1.5, 28.0, pitch)
end

-- Non-positional sounds: "jump", "land", "ui_click", "ui_select", "toggle".
function Sounds.ui(name, volume, pitch)
    -- Clicks and toggles follow the "Interface" volume; jumps/landings are game effects.
    local play = (name:sub(1, 3) == "ui_" or name == "toggle") and audio.playUi or audio.playSfx
    play(DIR .. name .. ".wav", volume or 1.0, pitch or 1.0)
end

-- Block under a world position (feet), or nil.
function Sounds.groundBlock(x, y, z)
    for _, ox in ipairs({ 0.0, 0.25, -0.25 }) do
        local bx, by, bz = voxel.worldToBlock(x + ox, y - 0.05, z)
        local id = voxel.getBlock(bx, by, bz)
        if id ~= 0 then return id end
    end
    return nil
end

local stepDistance = 0.0
-- Call every tick with the distance walked this tick.
function Sounds.footsteps(moved, sprinting)
    stepDistance = stepDistance + moved
    local stride = sprinting and 0.78 or 0.62
    if stepDistance >= stride then
        stepDistance = stepDistance - stride
        local id = Sounds.groundBlock(Player.x, Player.y, Player.z)
        if id then Sounds.block("step", id, Player.x, Player.y, Player.z, sprinting and 0.85 or 0.65) end
    end
end

function Sounds.resetSteps() stepDistance = 0.3 end

-- Ambience: wind + birds by day, wind + crickets at night (real field recordings shared
-- with Echo Island; see assets/audio/survival/CREDITS_AND_LICENSES.txt).
function Sounds.startAmbience(hour)
    local day = hour >= 6.0 and hour < 19.5
    audio.setAmbientLoop(0, "assets/audio/survival/amb_forest_wind.mp3", 0.28)
    if day then
        audio.setAmbientLoop(1, "assets/audio/survival/amb_birds.mp3", 0.32)
    else
        audio.setAmbientLoop(1, "assets/audio/survival/amb_night_crickets.mp3", 0.3)
    end
end

function Sounds.stopAmbience()
    audio.stopAllAmbientLoops()
end
