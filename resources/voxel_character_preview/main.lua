-- Line-up of the voxel hero playing each clip (tools/build_voxel_character.py builds the model).
local MODEL = "assets/models/shardfall/voxel_hero.glb"
local CLIPS = { "Idle", "Walk", "Run", "Jump", "Fly", "Swing" }

function onStart()
    world.setGrassEnabled(false)
    world.setTimeOfDay(10.0)
    for i, clip in ipairs(CLIPS) do
        local id = "hero_" .. clip
        local x = (i - (#CLIPS + 1) / 2) * 1.6
        world.spawnModel(id, MODEL, x, voxel.surfaceY(x, 0), 0)
        world.setRotation(id, 0, 200, 0)
        world.playAnimation(id, clip, true, 1.0, 0.0)
    end
    camera.setPosition(0, 5.6, -7.5)
    camera.setTarget(0, 4.6, 0)
end
