-- Shardfall player controller (Milestone 1).
--
-- Movement uses the engine's voxel box collision (voxel.moveBox): the player is an upright
-- box 0.6 m wide and 1.8 m tall that slides along walls and automatically steps up one
-- block (0.5 m) while walking, so small ledges never need a jump.
--
-- All numbers are in metres and seconds. onTick runs at a fixed 60 Hz.

Player = {
    x = 0.0, y = 40.0, z = 0.0,   -- Feet position
    vy = 0.0,                     -- Vertical speed (m/s)
    yaw = 0.0, pitch = -10.0,     -- Degrees; yaw 0 looks along +Z
    onGround = false,
    flying = false,
    stepOffset = 0.0,             -- Smooths the camera after an automatic step-up

    -- Tuning
    halfWidth = 0.3,
    height = 1.8,
    eyeHeight = 1.62,
    walkSpeed = 4.4,
    sprintSpeed = 6.8,
    flySpeed = 12.0,
    jumpSpeed = 7.4,              -- Clears 1 m (two blocks) comfortably
    gravity = 24.0,
    stepHeight = 0.55,
    mouseSensitivity = 0.12,
    speedNow = 0.0,               -- Horizontal speed this tick (animations)
    movedThisTick = 0.0,          -- Horizontal metres moved this tick (footsteps)
    sprinting = false,
    -- One-tick events for sounds and animations (set by Player.update, read by main.lua)
    justJumped = false,
    landedSpeed = 0.0,            -- > 0 on the tick the player lands: falling speed (m/s)
}

local function clamp(v, lo, hi) return math.max(lo, math.min(hi, v)) end

-- Direction the camera looks (unit vector), from yaw/pitch in degrees.
function Player.lookDirection()
    local yr, pr = math.rad(Player.yaw), math.rad(Player.pitch)
    return math.sin(yr) * math.cos(pr), math.sin(pr), math.cos(yr) * math.cos(pr)
end

function Player.eye()
    return Player.x, Player.y + Player.eyeHeight - Player.stepOffset, Player.z
end

-- Places the player on top of the ground at (x, z).
function Player.spawnAt(x, z)
    Player.x, Player.z = x, z
    Player.y = voxel.surfaceY(x, z) + 0.05
    Player.vy = 0.0
end

function Player.look(dt)
    local invert = settings.get("controls.invertY") and -1 or 1
    if input.isMouseLocked() then
        local dx, dy = input.getMouseDelta()
        local sens = Player.mouseSensitivity * (settings.get("controls.mouseSensitivity") or 1.0)
        Player.yaw = Player.yaw - dx * sens
        Player.pitch = clamp(Player.pitch - dy * invert * sens, -89.0, 89.0)
    end
    -- Gamepad right stick: degrees per second, faster near full tilt for quick turns.
    local rx, ry = input.getGamepadAxis("RightX"), input.getGamepadAxis("RightY")
    if rx ~= 0 or ry ~= 0 then
        local speed = 200.0 * (settings.get("controls.gamepadLookSpeed") or 1.0)
        local curve = function(v) return v * math.abs(v) ^ 0.6 end
        Player.yaw = Player.yaw - curve(rx) * speed * dt
        Player.pitch = clamp(Player.pitch - curve(ry) * invert * speed * 0.7 * dt, -89.0, 89.0)
    end
end

-- Sprint is either held, or (setting "Toggle sprint") switched on and off with each press.
local sprintToggled = false
local function sprinting()
    if settings.get("controls.toggleSprint") then
        if input.wasActionPressed("sprint") then sprintToggled = not sprintToggled end
        return sprintToggled
    end
    return input.isActionDown("sprint")
end

function Player.update(dt)
    -- Wish direction from WASD, relative to where the camera faces (on the ground plane).
    local yr = math.rad(Player.yaw)
    local fx, fz = math.sin(yr), math.cos(yr)
    local rx, rz = -math.cos(yr), math.sin(yr)
    local mx, mz = 0.0, 0.0
    if input.isActionDown("forward") then mx, mz = mx + fx, mz + fz end
    if input.isActionDown("back") then mx, mz = mx - fx, mz - fz end
    if input.isActionDown("right") then mx, mz = mx + rx, mz + rz end
    if input.isActionDown("left") then mx, mz = mx - rx, mz - rz end
    local len = math.sqrt(mx * mx + mz * mz)
    if len > 0.001 then mx, mz = mx / len, mz / len end
    -- Gamepad left stick: analog, so a light push walks slowly.
    local lx, ly = input.getGamepadAxis("LeftX"), input.getGamepadAxis("LeftY")
    if lx ~= 0 or ly ~= 0 then
        mx, mz = fx * -ly + rx * lx, fz * -ly + rz * lx
        len = math.min(1.0, math.sqrt(lx * lx + ly * ly))
        local n = math.sqrt(mx * mx + mz * mz)
        if n > 0.001 then mx, mz = mx / n * len, mz / n * len end
    end

    local sprint = sprinting()
    if len < 0.001 then sprintToggled = false end -- Stopping ends a toggled sprint
    local speed = Player.flying and Player.flySpeed * (sprint and 2.5 or 1.0)
        or (sprint and Player.sprintSpeed or Player.walkSpeed)

    local dy
    if Player.flying then
        local up = 0.0
        if input.isActionDown("jump") then up = up + 1.0 end
        if input.isActionDown("descend") then up = up - 1.0 end
        Player.vy = up * speed
        dy = Player.vy * dt
    else
        Player.justJumped = false
        if Player.onGround and input.isActionDown("jump") then
            Player.vy = Player.jumpSpeed
            Player.justJumped = true
        end
        Player.vy = math.max(Player.vy - Player.gravity * dt, -50.0)
        dy = Player.vy * dt
    end

    local autoStep = settings.get("gameplay.autoStep") ~= false
    local step = (autoStep and Player.onGround and not Player.flying) and Player.stepHeight or 0.0
    local r = voxel.moveBox(Player.x, Player.y, Player.z, Player.halfWidth, Player.height,
        mx * speed * dt, dy, mz * speed * dt, step)

    Player.movedThisTick = math.sqrt((r.x - Player.x) ^ 2 + (r.z - Player.z) ^ 2)
    Player.speedNow = Player.movedThisTick / dt
    Player.sprinting = sprint and not Player.flying
    if r.stepped then
        -- The body jumped up a block this tick; let the camera follow smoothly instead.
        Player.stepOffset = Player.stepOffset + (r.y - Player.y)
    end
    Player.stepOffset = Player.stepOffset * math.max(0.0, 1.0 - 14.0 * dt)

    local wasOnGround = Player.onGround
    local fallSpeed = -Player.vy
    Player.x, Player.y, Player.z = r.x, r.y, r.z
    Player.onGround = r.onGround
    if r.hitFloor or r.hitCeiling then Player.vy = 0.0 end
    Player.landedSpeed = (not wasOnGround and Player.onGround and not Player.flying) and math.max(fallSpeed, 0.0) or 0.0

    -- Safety net: if the world below hasn't streamed in yet, hold position.
    if Player.y < -100.0 then Player.spawnAt(Player.x, Player.z) end
end
