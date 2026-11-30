# SAGE Engine — Lua API Reference

> **Status:** Live (**`v1.5.0`**) — **Automatic GPU-Instanced Static Prop Batching (`glDrawElementsInstanced`)**, **3-Split Tiered Cascaded Shadow Maps (`24m / 92m / 255m` 3-CSM)**, **Euphoria-Style Active-Physics Ragdoll Blending & Procedural Head/Torso Look-At IK**, **Native C++20 Catmull-Rom 3D Spline Navigation (`world.evalSpline`)**, **Exact Per-Model Bounding-Sphere Frustum Culling & GPU Shader Warmup**, **GPU-Instanced 3D Wind Grass (~57k blades)**, **Real-Time Screen-Space Reflections (SSR)**, **Procedural 3D Heightmap Terrain + Jolt 129×129 HeightField**, **Volumetric God-Rays**, **Drifting Cloud Shadows**, **3D Spatial Audio**, **Self-Learning AI Telemetry**, **glTF 2.0 GPU Skinning & Crossfade Blending**, **FXAA 3.11**, **Cook-Torrance GGX PBR + SSAO**, **Live World Editor (`F1`)**, **33 Blender `.glb` Models**, **Jolt Physics 5.7**, and **miniaudio 0.11**.
> This file is the single source of truth for both human scripters and AI agents writing Lua for SAGE.

---

## FiveM-Style Resource Convention

Each gameplay feature or game lives in `resources/<resource_name>/`:

```json
{
  "name": "stunt_sandbox",
  "version": "0.4.0",
  "author": "Your Name",
  "enabled": true,
  "description": "What this resource does.",
  "scripts": ["main.lua"]
}
```

* Set `"enabled": false` to disable a resource without deleting it.
* Save any `.lua`, `manifest.json`, or `scenes/*.json` file (or press **`F5`** in-game) to hot-reload live — **no C++ recompile required**.
* Lua errors are logged with file path and line number without crashing the engine; fix the error and save to recover immediately.

---

## Lifecycle Callbacks

Every resource script in `resources/<name>/main.lua` can define these automatic callbacks:

```lua
function onStart()       -- Called once after the JSON scene loads (and on every hot-reload)
function onTick(dt)      -- Called at a deterministic 60 Hz (dt = seconds per tick)
function onRenderUI()    -- Optional: called every frame to draw custom game HUDs via ui.*
function onShutdown()    -- Called when the resource stops or before hot-reload
```

---

## Implemented Namespaces (`v1.5.0`)

### `sage`
| Function | Description |
| :--- | :--- |
| `sage.log(message)` | Prints a prefixed `[Lua]` message to the SAGE console. |
| `sage.getTime()` | Returns **simulation** seconds: advances by exactly the fixed timestep (1/60 s) on every tick, including catch-up ticks within one frame. Use it for all gameplay (orbits, timers, AI). Physics water buoyancy and `world.sampleWater()` use the same clock, so they always match the rendered waves. |
| `sage.getRealTime()` | Returns wall-clock seconds since engine startup. Use it only for UI effects or profiling, never for gameplay (it is not deterministic). |
| `sage.setTitle(title)` | Sets custom HUD text in the OS window title bar (FPS is appended automatically). |
| `sage.isMeasuring()` | `true` during `--benchmark`, `--smoke-test` and `--screenshot` runs. Skip intros and splash screens then, so measurements show the real menu or game. |
| `sage.quit()` | Requests a clean engine shutdown (ideal for Quit buttons in Lua Main/Pause Menus). |
| `sage.saveData(key, content)` | Saves a string (e.g. JSON) to `saves/<resource folder>/<key>.dat`. **Each resource has its own save folder**, so two mods using the same key never overwrite each other. Writes are crash-safe (temp file, then swap). Keys may use `A-Z a-z 0-9 _ -` (other characters are dropped with a warning); max 16 MB per key. Returns `true` on success. |
| `sage.loadData(key)` | Reads this resource's saved string (returns `""` if not found). Saves from older SAGE versions (`saves/<key>.dat`) are migrated automatically the first time they're loaded, and the old file is kept as `<key>.dat.migrated`. |
| `sage.deleteData(key)` | Deletes this resource's save for `key` (e.g. "New Game" / reset progress). Returns `true` if a file was removed. |
| `sage.fileExists(path)` | Returns `true` if a file exists relative to the SAGE project root (great for auto-detecting drop-in Meshy/Blender `.glb` upgrades!). Absolute paths and `..` segments are rejected and return `false`. |

### Script Sandbox Rules
Resources run in a sandbox so a downloaded mod cannot damage the player's machine or freeze the engine:
* Available standard libraries: `base`, `math`, `string`, `table`, `utf8`. There is no `io`, `os`, `package`/`require` or `debug`.
* `dofile` and `loadfile` are removed. `load(chunk)` still works, but only for **text** chunks (binary bytecode is rejected because Lua does not verify it).
* **Time budget:** script loading plus `onStart()` may take up to 8 s. Each `onTick`, `onRenderUI` or `onShutdown` call may take up to 1 s. A script over budget (e.g. an infinite loop) gets a Lua error, and that resource is paused while the engine keeps running. Fix the script and save, or press `F5`, to reload it.

### `input`
| Function | Description |
| :--- | :--- |
| `input.isKeyDown(keyName)` | Returns `true` while a key is held (`"W"`, `"A"`, `"S"`, `"D"`, `"Space"`, `"LeftShift"`, `"LeftControl"`, `"Tab"`, `"Enter"`, `"Escape"`, `"F1"`–`"F12"`, `"0"`–`"9"`). Automatically pauses while typing in Dear ImGui. |
| `input.wasKeyPressed(keyName)` | Returns `true` in the first `onTick` after the key went down, even if it was tapped and released between two ticks. Each press is reported exactly once. |
| `input.wasKeyReleased(keyName)` | Returns `true` in the first `onTick` after the key was released. |
| `input.isMouseDown(buttonName)` | Returns `true` while `"Left"`, `"Right"`, or `"Middle"` mouse button is held (paused when hovering Dear ImGui). |
| `input.wasMousePressed(buttonName)` | Returns `true` in the first `onTick` after the button went down (once per click). |
| `input.getMouseDelta()` | Returns `dx, dy`: all mouse movement since the previous `onTick`. Use it for mouse look. |
| `input.getMouseWheel()` | Returns the wheel movement since the previous `onTick` (positive = away from you). |
| `input.isActionDown(name)` / `input.wasActionPressed(name)` / `input.wasActionReleased(name)` | Rebindable **actions** declared in the resource's `input.json` ("jump", "forward"...). Prefer these over raw keys. See [Settings and Input](settings_and_input.md#4-input-actions) |
| `input.actions()`, `input.startRebind(name, slot)`, `input.isRebinding()`, `input.cancelRebind()`, `input.setBinding(name, slot, key)`, `input.resetBindings([name])`, `input.bindingConflicts(name, key)` | Build a controls menu and let players rebind. Details in [Settings and Input](settings_and_input.md#rebinding) |
| `input.isGamepadConnected()` | `true` while any gamepad is connected. |
| `input.getGamepadAxis(name)` | `"LeftX"`, `"LeftY"`, `"RightX"`, `"RightY"` (-1..1, Y positive down, dead zone applied) or `"LeftTrigger"`, `"RightTrigger"` (0..1). |
| `input.isGamepadDown(button)` / `input.wasGamepadPressed(button)` | Raw gamepad buttons with Xbox names: `"A"`, `"B"`, `"X"`, `"Y"`, `"Start"`, `"Back"`, `"LeftShoulder"`, `"DpadUp"`... Prefer actions (`"gamepad": "PadA"` in `input.json`) for gameplay. See [Gamepads](settings_and_input.md#gamepads). |
| `input.setMouseLocked(locked)` | `true` hides the cursor and keeps it inside the window, reporting unlimited motion (first-person mouse look). Unlock it for menus. |
| `input.isMouseLocked()` | Returns whether the mouse is locked. |

> **Ticks vs frames:** `onTick` runs at a fixed 60 Hz while frames can run at 144 Hz or more, so many frames run no tick at all. The `input` functions above therefore collect everything that happened since the previous tick: no click is missed and mouse look speed doesn't depend on the frame rate. (Before this change, presses and mouse motion that fell between ticks were lost above 60 FPS.)

### `world`
Right-handed 3D coordinates in meters: **`+Y` is up**, **`+Z` is forward** (`yaw = 0`), **`+X` is left**.

| Function | Description |
| :--- | :--- |
| `world.spawnModel(id, path, x, y, z)` | Loads & caches a `.glb` / `.gltf` 3D model from `assets/models/` and returns `id`. |
| `world.spawnBox(id, x, y, z)` | Spawns a 3D unit cube entity and returns `id`. |
| `world.spawnPlane(id, x, y, z)` | Spawns a 3D horizontal plane entity (with procedural surface micro-grain) and returns `id`. |
| `world.spawnWater(id, x, y, z)` | Spawns an animated 3D ocean water surface (`56×56` subdivided grid with multi-wave displacement, Fresnel sky reflection, sun glints, and shoreline surf foam) and returns `id`. |
| `world.spawnSphere(id, x, y, z)` | Spawns a 3D UV-sphere entity and returns `id`. |
| `world.spawnTriangle(id, x, y, z)` | Spawns a 3D extruded pointer chevron (points along `+Z` at `yaw = 0`). |
| `world.spawnRing(id, x, y, z)` | Spawns a glowing 3D pulsing checkpoint beacon ring. |
| `world.setPosition(id, x, y, z)` | Moves an entity in 3D space. Moves made inside `onTick` are drawn smoothly: the renderer blends between the last two 60 Hz ticks. |
| `world.teleport(id, x, y, z)` | Moves an entity **instantly**, with no render blending. Use it for respawns, checkpoints and level transitions so the entity doesn't visibly slide to the new spot. Jumps over 25 m in a single tick are treated as teleports automatically. |
| `world.getPosition(id)` | Returns `x, y, z` for an entity. |
| `world.setRotation(id, pitch, yaw, roll)` | Sets Euler rotation in degrees (`yaw` around `+Y`, `pitch` around `+X`, `roll` around `+Z`). |
| `world.setScale(id, sx, sy, sz)` | Sets 3D entity scale in meters. |
| `world.setColor(id, r, g, b)` | Sets RGB albedo for primitives, or tint multiplier for `.glb` models (`1, 1, 1` preserves original PBR colors). |
| `world.setEmissive(id, enabled)` | Enables or disables glowing emissive shading on an entity. |
| `world.setVisible(id, visible)` | Shows or hides an entity without destroying it. |
| `world.setTimeOfDay(hours)` | Dynamically updates sun angle, sky gradient, cloud lighting, ambient fill, and horizon fog (`0.0`–`24.0`). |
| `world.setFog(start, end)` | Distance fog in metres: clear before `start`, densest at `end`. Voxel games set it just inside their render distance to hide the edge of the loaded world. |
| `world.setBloom(enabled [, intensity])` | Toggles real-time HDR `RGBA16F` Bloom post-processing and optionally sets bloom strength (`0.0`–`2.0`, default `0.55`). |
| `world.setFXAA(enabled)` | Enables or disables GPU FXAA 3.11 edge-directed anti-aliasing in the HDR composite pass (`true` by default). |
| `world.setSSAO(enabled)` | Enables or disables Screen-Space Depth Contact Ambient Occlusion (`true` by default). |
| `world.setSSR(enabled [, intensity])` | Toggles Real-Time Screen-Space Reflections (SSR) for glossy wet roads & metallic vehicles and optionally sets reflection strength (`0.0`–`1.2`, default `0.62`). |
| `world.setGrassEnabled(enabled)` | Enables or disables the single-draw-call GPU-instanced wind-swaying 3D grass & wildflower field (`true` by default). |
| `world.setInstancingEnabled(enabled)` | Enables or disables automatic GPU-instanced batching (`glDrawElementsInstanced`) for repeated static `.glb` props across both Shadow & PBR passes (`true` by default). |
| `world.setGrassInteractPos(x, y, z)` | Updates the real-time 3D world position (player or active vehicle) that bends and parts nearby 3D grass blades smoothly as you move through meadows. |
| `world.setLookAt(id, tx, ty, tz [, weight])` | Enables real-time procedural Head, Neck & Chest Look-At IK on a rigged character toward `(tx, ty, tz)` (`weight` `0.0`–`1.0`, default `0.85`). |
| `world.clearLookAt(id)` | Disables procedural Look-At IK on an entity so its skeletal animation controls the head/torso naturally. |
| `world.triggerRagdoll(id, ix, iy, iz [, duration])` | Launches a rigged character into an Euphoria-style active-physics ragdoll tumble with velocity impulse `(ix, iy, iz)` for `duration` seconds (default `2.4`), bouncing on 3D terrain and smoothly blending back into standing animation on recovery. |
| `world.getRagdollState(id)` | Returns `active, blend01` indicating whether an entity is currently ragdolling or blending out of recovery (`blend01` in `0..1`). |
| `world.evalSpline(pointsTable, t [, closed])` | Evaluates a smooth C1 3D Catmull-Rom spline (`pointsTable` = list of `{x, y, z}` waypoints, `t` in `0..1`, `closed` default `true`) and returns `x, y, z, tanX, tanY, tanZ, yawDeg`. |
| `world.setGodRays(enabled [, intensity])` | Toggles Screen-Space Volumetric Sun Shafts (Crepuscular God-Rays) and optionally sets intensity (`0.0`–`1.5`, default `0.42`). |
| `world.setCloudShadows(enabled)` | Toggles drifting FBM cloud shadows cast across terrain, mountains, roads, and city blocks (`true` by default). |
| `world.setTerrainEnabled(enabled)` | Enables or disables the 3D heightmap terrain (`true` by default). The terrain itself is defined in the scene JSON `"terrain"` block; see [`terrain.md`](terrain.md). |
| `world.setTerrainMode(mode)` | Switches to a built-in **legacy preset**: `"city"` (Stunt City) or `"island"` (Echo Island). `"data"` keeps the scene's data-driven terrain. New games should define terrain in the scene JSON instead ([`terrain.md`](terrain.md)). |
| `world.sampleTerrain(x, z)` | Samples the terrain at `(x, z)` and returns `height, normalX, normalY, normalZ, biomeId` (exact match to the GPU mesh & Jolt HeightField). For data-driven terrain `biomeId` is the index of the highest `layers` entry reached (0 = lowest); for the legacy presets it's the map quadrant. |
| `world.setWeather(rainIntensity [, wetness])` | Controls real-time 3D falling rain (`0.0`–`1.0`) and reflective wet-puddle road/terrain shading (`0.0`–`1.0`). |
| `world.setPointLight(id, x, y, z, r, g, b [, radius, intensity])` | Creates or updates a real-time dynamic point light (up to 16 active) that illuminates 3D meshes, roads, and reflects off animated ocean waves. |
| `world.removePointLight(id)` | Removes a dynamic point light by `id`. |
| `world.spawnParticles(x, y, z, vx, vy, vz, r, g, b, count [, size, life, emissive, gravity])` | Emits a burst of 3D particles (water splashes, tire drift smoke, nitro sparks, debris) with optional HDR emission and gravity. |
| `world.sampleWater(x, z)` | Queries animated water volumes at `(x, z)` and returns `inWater, waveSurfaceY, seabedY, waterDepth, shoreDist` (exact match to the GPU wave shader). |
| `world.playAnimation(id [, clipName, loop, speed, blendSeconds])` | Plays a glTF 2.0 keyframe or skeletal-skinned animation clip on a `.glb` model with smooth bone-level crossfade blending (default `blendSeconds = 0.18`). |
| `world.stopAnimation(id)` | Pauses glTF animation playback on an entity. |
| `world.setAnimationSpeed(id, speed)` | Adjusts glTF animation playback speed multiplier. |
| `world.destroy(id)` | Removes an entity from the world. |
| `world.clear()` | Removes all entities from the world. |

### `camera`
| Function | Description |
| :--- | :--- |
| `camera.setPosition(x, y, z)` | Sets the 3D camera world position. |
| `camera.setTarget(x, y, z)` | Sets the 3D point the camera looks at (2-arg `setTarget(x, z)` also supported). |
| `camera.setFov(fovDegrees)` | Sets vertical perspective Field of View (`25.0`–`110.0` degrees). |
| `camera.setClipPlanes(near, far)` | Sets the near/far clip distances in metres (default 0.5 / 1250). Lower `near` (e.g. `0.06`) so first-person hands and held items close to the eye aren't cut off; keep `far / near` under ~100000. |
| `camera.cut()` | Marks a hard camera cut for this tick, so the camera jumps instead of blending from its previous position (cut-scenes, switching 1st/3rd person). |

### `physics` *(Jolt Physics 5.7)*
| Function | Description |
| :--- | :--- |
| `physics.addStaticBox(id, px, py, pz, hx, hy, hz)` | Registers an immovable 3D box collider (ground, walls, buildings) with half-extents `(hx, hy, hz)`. |
| `physics.addStaticDeck(id, px, py, pz, hx, hy, hz [, yawDeg])` | Registers a drivable elevated deck/pier/bridge surface (solid for Jolt objects and sampled by `sampleRampSurface`, without blocking vehicle entry horizontally). |
| `physics.addStaticCylinder(id, px, py, pz, radius, height)` | Registers a solid vertical cylinder collider (tree trunks, street lamps, wind turbine masts, lighthouses). |
| `physics.addStaticRamp(id, px, py, pz, w, h, l, yawDeg)` | Registers a 3D convex-hull ramp wedge collider so physics objects can roll up and launch off ramps. |
| `physics.addDynamicBox(id, px, py, pz, hx, hy, hz [, mass, restitution, friction])` | Attaches a full 3D tumbling box rigid body to `id`. |
| `physics.addDynamicSphere(id, px, py, pz, radius [, mass, restitution, friction])` | Attaches a rolling, bouncing 3D sphere rigid body to `id`. |
| `physics.addDynamicCapsule(id, px, py, pz, radius, halfHeight [, mass, restitution, friction])` | Attaches a 3D capsule rigid body (cones, barrels, characters) to `id`. |
| `physics.addKinematicBox(id, px, py, pz, hx, hy, hz)` | Registers a script-driven moving collider (e.g., player vehicle hull) that physically transfers momentum to dynamic bodies on collision. |
| `physics.moveKinematic(id, px, py, pz, pitch, yaw, roll, dt)` | Moves a kinematic body cleanly over `dt` seconds so Jolt computes exact impact velocity. |
| `physics.applyImpulse(id, ix, iy, iz)` | Applies an instant linear impulse (N·s) to a dynamic rigid body. |
| `physics.applyExplosion(cx, cy, cz, radius, strength)` | Blasts all dynamic bodies within `radius` outward and upward with angular spin; returns count of affected bodies. |
| `physics.getSpeed(id)` | Returns the current linear speed (`m/s`) of a physics body. |
| `physics.setGravity(gx, gy, gz)` | Sets world gravity vector (default `0, -22, 0`; try `0, -5, 0` for Moon gravity!). |
| `physics.raycast(ox, oy, oz, dx, dy, dz, maxDist)` | Casts a 3D physics ray and returns `hit, hx, hy, hz, entityId`. |
| `physics.resolveCircleXZ(x, y, z, radius, vx, vz [, bounce])` | Resolves a horizontal circle (car or character) against ALL static boxes & cylinders (including JSON auto-colliders!) and returns `hit, newX, newZ, newVx, newVz, hitEntityId`. |
| `physics.sampleRampSurface(x, z)` | Samples elevation across ALL registered 3D ramps and returns `onRamp, groundY, rampHeight, rampYawDeg`. |

### `audio` *(miniaudio 0.11)*
| Function | Description |
| :--- | :--- |
| `audio.setVehicleProfile(profile)` | Selects the active combustion engine profile (`0` = Supercar V12, `1` = Superbike I4, `2` = Marine Speedboat V8 + water wake, `3` = Sports Coupe V8). |
| `audio.setVehicleState(rpm01, throttle01, drift01, boost01, airborne)` | Drives the real-time combustion engine + exhaust formant synth, turbo whine, aerodynamic wind/wake rush, and filtered tire drift squeal (fades cleanly to silence when idle/off). |
| `audio.playShiftPop([intensity01])` | Triggers a crisp exhaust gear-upshift crackle / backfire pop (`0.2`–`1.0`). |
| `audio.playFootstep([surface, intensity01])` | Plays a procedural surface-aware footstep/landing sound (`0` = Asphalt, `1` = Grass/Dirt, `2` = Wood Pier, `3` = Water Splash; `intensity01` `0.15`–`1.0`). |
| `audio.playImpact([intensity01])` | Plays a dynamic collision thud/smash SFX (`0.1`–`1.0`). |
| `audio.playChime()` | Plays an ascending harmonic reward chord (deliveries & stunt jumps). |
| `audio.playExplosion()` | Plays a sub-bass shockwave boom SFX. |
| `audio.setVolume(vol01)` | Sets master audio volume (`0.0`–`1.0`). |
| `audio.setListener(x, y, z, fwdX, fwdZ)` | Updates the 3D spatial audio listener position & horizontal forward direction (typically your active camera) for equal-power stereo panning. |
| `audio.setSpatialEmitter(slot, type, x, y, z [, radius, gain])` | Configures one of 8 live 3D spatial stereo-panned procedural world emitters (`slot` `0`–`7`; `type`: `0` = Ocean Surf, `1` = Plaza Fountain, `2` = Helicopter Rotor, `3` = Alpine Wind/Breeze). |
| `audio.playSfx(path [, volume, pitch])` | Plays a real `.wav`/`.mp3`/`.flac` 2D sound effect file (up to 16 simultaneous voices, decoded natively by miniaudio). |
| `audio.playUi(path [, volume, pitch])` | Plays an interface sound (menu clicks) on the **Interface** volume bus instead of Effects. |
| `audio.playSfx3D(path, x, y, z [, volume, minDist, maxDist, pitch])` | Plays a real `.wav`/`.mp3`/`.flac` sound effect positioned in 3D world space with stereo panning and distance attenuation. |
| `audio.setAmbientLoop(slot, path [, volume, x, y, z, maxDist])` | Streams a seamless looping `.mp3`/`.wav` ambient track on `slot` (`0`–`7`). Omit `x, y, z` for global 2D ambience (wind, birds, rain) or pass `x, y, z, maxDist` for a 3D positional ambient source (ocean waves, crackling campfire, river). |
| `audio.stopAmbientLoop(slot)` | Stops and releases ambient loop `slot` (`0`–`7`). |
| `audio.stopAllAmbientLoops()` | Stops all active streaming ambient loops. |

### `ui` *(Lua-Driven Game Menus & HUDs — call inside `onRenderUI()`)*
| Function | Description |
| :--- | :--- |
| `ui.getViewportSize()` | Returns current window `width, height` in pixels (for responsive corner HUDs). |
| `ui.beginCenteredWindow(title, w, h)` | Opens a centered modal menu window (ideal for Main Menu / Pause Menu). |
| `ui.beginWindow(title, x, y, w, h [, overlay])` | Opens a positioned HUD/menu window and returns `true` if visible. |
| `ui.endWindow()` | Closes the current HUD/menu window (always pair with `beginWindow` / `beginCenteredWindow`). |
| `ui.text(message)` | Draws a line of text. |
| `ui.textCentered(message)` | Draws horizontally centered text inside the current window. |
| `ui.setFontScale(scale)` | Scales window font size (`0.5`–`3.0`) for menu headings. |
| `ui.progressBar(fraction01 [, label])` | Draws a progress bar (RPM, Nitro, Health, Loading). |
| `ui.button(label [, width, height])` | Draws a clickable button and returns `true` on click. |
| `ui.sameLine()` | Places the next widget on the same horizontal row. |
| `ui.spacing()` | Adds vertical spacing between widgets. |
| `ui.separator()` | Draws a horizontal divider line. |
| `ui.drawRect(x, y, w, h, r, g, b, a [, filled, rounding])` | Draws a 2D filled or outlined rectangle inside the current `ui` window (great for minimaps, radar zones & HUD panels). |
| `ui.drawCircle(cx, cy, radius, r, g, b, a [, filled])` | Draws a 2D filled or outlined circle inside the current `ui` window (great for radar blips & crosshairs). |
| `ui.drawLine(x1, y1, x2, y2, r, g, b, a [, thickness])` | Draws a 2D line segment inside the current `ui` window (great for minimap roads & compasses). |
| `ui.beginOverlay(id)` | Opens an invisible, full-screen, click-through layer for HUDs (crosshair, hotbar, health). Draw on it in screen pixels with `drawRect`/`drawLine`/`drawText`, then call `ui.endWindow()`. |
| `ui.drawText(x, y, text, r, g, b, a [, scale])` | Draws text at a pixel position inside the current window, in any colour, optionally scaled (`0.5`–`4`). |
| `ui.measureText(text [, scale])` | Returns the `width, height` in pixels that `drawText` would use (for centring). |

### `settings` *(player options saved in settings.json; see [Settings and Input](settings_and_input.md))*
| Function | Description |
| :--- | :--- |
| `settings.get(key)` | Current value of a setting (`"graphics.fov"`), or `nil` if unknown. |
| `settings.set(key, value)` | Validates, stores, applies and (shortly after) saves. Returns `ok, errorMessage`. |
| `settings.reset(keyOrCategory)` | Back to the default (one key, or a whole category such as `"audio"`). |
| `settings.applyPreset(presetKey, name)` | e.g. `settings.applyPreset("graphics.preset", "low")`. |
| `settings.categories()` / `settings.list([category])` | Everything needed to build a settings screen: key, type, label, description, unit, min/max/step, choices, `choiceLabels`, value, default. Labels are in the player's language. |

> Graphics effect settings are **upper limits**: `world.setBloom(true)` has no effect if the player turned bloom off.

### `gameui` *(RmlUi menus and HUDs; see [Game Menus](game_ui.md))*
| Function | Description |
| :--- | :--- |
| `gameui.open(path)` | Loads an `.rml` document (hidden). Returns its number, or `nil` (reason in the log). |
| `gameui.show(doc [, modal])`, `gameui.hide(doc)`, `gameui.isVisible(doc)`, `gameui.close(doc)` | Visibility. |
| `gameui.events()` | Clicks/changes since the last call: `{ doc, action, type, value }`. `action` = the element's `data-action` (or id). |
| `gameui.setText(doc, id, text)`, `gameui.setRml(doc, id, rml)` | Replace an element's content (plain text is escaped; RML is inserted as markup). |
| `gameui.setClass(doc, id, class, on)`, `gameui.setStyle(doc, id, prop, value)`, `gameui.setAttribute(doc, id, name, value)` | Change appearance. |
| `gameui.getValue(doc, id)`, `gameui.setValue(doc, id, value)`, `gameui.focus(doc, id)` | Form controls and keyboard focus. |
| `gameui.isAvailable()`, `gameui.wantsMouse()` | RmlUi running? Mouse over an interactive element? |
| `gameui.reloadCount()` | Goes up whenever documents reload (an `.rml`/`.rcss` file was saved, or the language changed). Text set with `setText`/`setRml` is lost then: refill it when this changes. |
| `gameui.focused()` | `"doc:action"` of the element with keyboard/gamepad focus (`""` if none). For tests. |

### `worlds` *(saved worlds; see [Saved Worlds](saves.md))*
| Function | Description |
| :--- | :--- |
| `worlds.list()` | Saved worlds, most recently played first: `{ id, name, seed, created, lastPlayed, playSeconds }`. |
| `worlds.create(name, seed)` / `worlds.open(id)` | New world (seed: number or text) / load a saved one. The voxel world is rebuilt from the scene's settings with that seed. Returns the info (with `game`), or `nil, error`. |
| `worlds.save([gameTable])` | Writes changed chunks (worker thread) and `world.json`; `gameTable` is stored as `game`. Returns `ok, error`. |
| `worlds.current()`, `worlds.close()`, `worlds.isSaving()` | The open world (or `nil`); finish writing and detach; still writing? |
| `worlds.delete(id)`, `worlds.rename(id, name)` | Manage the list. Return `ok, error`. |

### `i18n` *(translations; see [Translations](translations.md))*
| Function | Description |
| :--- | :--- |
| `i18n.t(key, ...)` | Text in the player's language from `lang/<code>.json`; extra arguments fill `{1}`, `{2}`. Falls back to English, then the key. |
| `i18n.get(key, fallback)` | Like `t`, but returns `fallback` when no language has the string. |
| `i18n.has(key)`, `i18n.language()`, `i18n.languages()`, `i18n.revision()` | Does the string exist? Current code (`"es"`); `{ {code, name} }` of every language; a number that changes with strings or language. |

Choose the language with `settings.set("accessibility.language", "es")`. In `.rml` files write `@{key}`.

### `voxel` *(block worlds; see [Voxel Worlds](voxels.md))*
Available when the scene has a `"voxel"` block (`voxel.isEnabled()`). Positions are **metres** unless the name says *block* (`bx, by, bz` = integer block coordinates; one block is 0.5 m).

| Function | Description |
| :--- | :--- |
| `voxel.isEnabled()` | `true` if this scene has a voxel world. |
| `voxel.newWorld(seed)` | Throws the current voxel world away and generates a new one from the scene's settings with this seed: a number, or text (hashed, see below). Returns the seed used, or `nil, error`. See [New worlds and seeds](voxels.md#new-worlds-and-seeds). |
| `voxel.seed()` | The current world's generator seed. |
| `voxel.setHighlight(bx, by, bz)` | Outlines that block (usually `voxel.raycast`'s hit under the crosshair). `voxel.setHighlight()` removes the outline. Drawn by the voxel shader, so it costs nothing extra. |
| `voxel.seedFromText(text)` | The seed a player's text stands for: digits are used as the number, other text is hashed, so `"Aethel"` is the same world on every machine. |
| `voxel.blockSize()` | Block edge length in metres (`0.5`). |
| `voxel.blockId(name)` | Numeric ID of a block type, or `nil` if unknown. Prefer names in your own code. |
| `voxel.blockName(id)` | Name of a block ID (`""` if invalid). |
| `voxel.blockInfo(nameOrId)` | Table `{ id, name, solid, opaque, hardness, emissive, sound }`, or `nil`. `sound` is the block's sound group (`"grass"`, `"stone"`, ...). |
| `voxel.blockNames()` | Array of every block name (without `"air"`). |
| `voxel.worldToBlock(x, y, z)` | Block coordinates `bx, by, bz` containing a world position. |
| `voxel.blockCenter(bx, by, bz)` | World position `x, y, z` of a block's centre. |
| `voxel.getBlock(bx, by, bz)` | Block ID at a block position (`0` = air, also for unloaded chunks). |
| `voxel.isSolidAt(x, y, z)` | `true` if the point is inside a solid block (unloaded chunks count as solid). |
| `voxel.surfaceY(x, z)` | Height (m) of the top of the highest solid block in that column (tree tops included). |
| `voxel.isAreaReady(x, y, z)` | `true` once the chunk at that point and its neighbours have been generated. Wait for this before spawning a player. |
| `voxel.requestBreak(bx, by, bz [, actor])` | Asks the simulation to break a block; checked and applied in the next fixed tick. Returns a request number. `actor` = `{ eye = {x,y,z}, feet = {x,y,z}, halfWidth, height }` enables the reach check. |
| `voxel.requestPlace(bx, by, bz, block [, actor])` | Asks to place `block` (name or ID). With an `actor` it is rejected if it would overlap the actor's body or is out of reach. |
| `voxel.events()` | Everything that happened since the last call: array of `{ type = "changed" or "rejected", x, y, z, old, new, request, reason, reasonCode }`. `reason` is English; `reasonCode` (`"not_loaded"`, `"out_of_reach"`, `"no_block"`, `"unknown_block"`, `"occupied"`, `"player_inside"`) is for translated messages. |
| `voxel.setBlock(bx, by, bz, block)` | Changes a block **immediately, without checks** (server-side tools only, e.g. world builders). Returns `false` if the chunk isn't loaded. |
| `voxel.raycast(x, y, z, dx, dy, dz [, maxDist])` | First solid block along a ray (default 8 m). Returns `nil` or `{ x, y, z, nx, ny, nz, px, py, pz, distance, id, name, sound }`: the block, the face normal, and `px, py, pz` = the empty block in front of that face (where a placed block goes). |
| `voxel.moveBox(x, y, z, halfWidth, height, dx, dy, dz [, stepHeight])` | Moves an upright box (feet at `x, y, z`) through the blocks, sliding along walls. With `stepHeight > 0` a grounded box climbs ledges up to that height. Returns `{ x, y, z, onGround, hitX, hitZ, hitFloor, hitCeiling, stepped }`. |
| `voxel.stats()` | Table with `loadedChunks`, `meshedChunks`, `quads`, `pendingJobs`, `queuedForGeneration`, `queuedForMeshing`, `avgGenerateMs`, `avgMeshMs`, `memoryMB`, `viewDistance`. |

---

## Copy-Paste Cookbook (Common Game Patterns)

### 1. Spawn a Rolling Physics Ball & Kick It
```lua
world.spawnModel("soccer_ball", "assets/models/stunt_ball.glb", 0, 4, 10)
physics.addDynamicSphere("soccer_ball", 0, 4, 10, 1.25, 28.0, 0.75, 0.35)
physics.applyImpulse("soccer_ball", 0.0, 120.0, 260.0)
```

### 2. Play a Blender `.glb` Keyframe Animation
```lua
world.spawnModel("drone", "assets/models/hover_drone.glb", 0, 6, 0)
world.playAnimation("drone", "", true, 1.5) -- "" plays all animation tracks, looping at 1.5x speed
```

### 3. Cast a 3D Physics Ray (Ground Check / Shooting / Interaction)
```lua
local hit, hx, hy, hz, entityId = physics.raycast(0, 10, 0, 0, -1, 0, 50.0)
if hit then
    sage.log("Ray hit " .. entityId .. " at y=" .. string.format("%.2f", hy))
end
```

### 4. Draw a Custom In-Game HUD Window
```lua
function onRenderUI()
    if ui.beginWindow("Player HUD", 20, 20, 220, 95, true) then
        ui.text("Health")
        ui.progressBar(0.85, "85 / 100")
        if ui.button("Heal") then
            audio.playChime()
        end
    end
    ui.endWindow()
end
```
