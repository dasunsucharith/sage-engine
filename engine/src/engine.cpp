#include "sage/engine.h"

#include "sage/version.h"
#include "sage/voxel/voxel_world.h"
#include "sage/world/scene_loader.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <chrono>
#include <thread>

namespace sage {

namespace fs = std::filesystem;

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;
} // namespace

Engine::Engine(const EngineConfig& config)
    : m_config(config) {}

Engine::~Engine() {
    shutdown();
}

fs::path Engine::resolveProjectPath(const fs::path& relativePath) const {
    if (fs::exists(relativePath)) {
        return fs::weakly_canonical(relativePath);
    }
    const fs::path parentCandidate = fs::path("..") / relativePath;
    if (fs::exists(parentCandidate)) {
        return fs::weakly_canonical(parentCandidate);
    }
    // Started from somewhere else (a shortcut, another folder): look next to the executable.
    const std::string exeDir = Window::executableDirectory();
    if (!exeDir.empty()) {
        for (const fs::path& base : {fs::path(exeDir), fs::path(exeDir) / ".."}) {
            const fs::path candidate = base / relativePath;
            if (fs::exists(candidate)) return fs::weakly_canonical(candidate);
        }
    }
    return relativePath;
}

void Engine::syncFreeFlyFromWorldCamera() {
    const CameraState& cam = m_world.camera();
    m_flyPos = cam.position;
    const float dx = cam.target.x - cam.position.x;
    const float dy = cam.target.y - cam.position.y;
    const float dz = cam.target.z - cam.position.z;
    const float horiz = std::sqrt(dx * dx + dz * dz);
    m_flyYawDeg = std::atan2(dx, dz) * kRadToDeg;
    m_flyPitchDeg = std::clamp(std::atan2(dy, std::max(horiz, 0.001f)) * kRadToDeg, -85.0f, 85.0f);
}

void Engine::updateFreeFlyCamera(float dt) {
    if (!m_editor.wantsCaptureMouse()) {
        if (m_input.isMouseButtonDown(MouseButton::Right) || m_input.isMouseButtonDown(MouseButton::Left)) {
            constexpr float kMouseSensitivity = 0.22f;
            m_flyYawDeg -= m_input.mouseDeltaX() * kMouseSensitivity;
            m_flyPitchDeg = std::clamp(m_flyPitchDeg - m_input.mouseDeltaY() * kMouseSensitivity, -85.0f, 85.0f);
        }
        if (m_input.mouseWheelDelta() != 0.0f) {
            m_flySpeed = std::clamp(m_flySpeed * (1.0f + m_input.mouseWheelDelta() * 0.15f), 4.0f, 120.0f);
        }
    }

    const float yawRad = m_flyYawDeg * kDegToRad;
    const float pitchRad = m_flyPitchDeg * kDegToRad;
    const float cp = std::cos(pitchRad);

    const Vec3 forward{std::sin(yawRad) * cp, std::sin(pitchRad), std::cos(yawRad) * cp};
    const Vec3 right{-std::cos(yawRad), 0.0f, std::sin(yawRad)};

    if (!m_editor.wantsCaptureKeyboard()) {
        float speed = m_flySpeed;
        if (m_input.isKeyDown(Key::LeftShift) || m_input.isKeyDown(Key::RightShift)) {
            speed *= 2.5f;
        }
        const float step = speed * dt;
        if (m_input.isKeyDown(Key::W) || m_input.isKeyDown(Key::Up)) {
            m_flyPos.x += forward.x * step;
            m_flyPos.y += forward.y * step;
            m_flyPos.z += forward.z * step;
        }
        if (m_input.isKeyDown(Key::S) || m_input.isKeyDown(Key::Down)) {
            m_flyPos.x -= forward.x * step;
            m_flyPos.y -= forward.y * step;
            m_flyPos.z -= forward.z * step;
        }
        if (m_input.isKeyDown(Key::D) || m_input.isKeyDown(Key::Right)) {
            m_flyPos.x += right.x * step;
            m_flyPos.z += right.z * step;
        }
        if (m_input.isKeyDown(Key::A) || m_input.isKeyDown(Key::Left)) {
            m_flyPos.x -= right.x * step;
            m_flyPos.z -= right.z * step;
        }
        if (m_input.isKeyDown(Key::E) || m_input.isKeyDown(Key::Space)) {
            m_flyPos.y += step;
        }
        if (m_input.isKeyDown(Key::Q) || m_input.isKeyDown(Key::LeftControl)) {
            m_flyPos.y -= step;
        }
    }

    m_world.camera().position = m_flyPos;
    m_world.camera().target = {
        m_flyPos.x + forward.x * 10.0f,
        m_flyPos.y + forward.y * 10.0f,
        m_flyPos.z + forward.z * 10.0f,
    };
}

bool Engine::checkSceneHotReload() {
    if (m_resolvedScenePath.empty() || !fs::exists(m_resolvedScenePath)) {
        return false;
    }
    std::error_code ec;
    const auto currentWriteTime = fs::last_write_time(m_resolvedScenePath, ec);
    if (ec) {
        return false;
    }
    if (!m_hasSceneWriteTime) {
        m_sceneWriteTime = currentWriteTime;
        m_hasSceneWriteTime = true;
        return false;
    }
    if (currentWriteTime != m_sceneWriteTime) {
        m_sceneWriteTime = currentWriteTime;
        std::cout << "\n[SAGE][HotReload] Scene change detected in: " << m_resolvedScenePath.string() << "\n";
        m_scriptTitle.clear();
        m_lua.reloadAll();
        return true;
    }
    return false;
}

bool Engine::initialize() {
    if (m_config.remotePort != 0) {
        m_logs.attach(); // Capture engine logs (from here on) for the remote get_logs tool
    }
    std::cout << "========================================\n";
    std::cout << "  SAGE Engine v" << kEngineVersion << " (" << buildConfigName() << " build)\n";
    std::cout << "  App: " << m_config.appName << "\n";
    std::cout << "  Window: " << m_config.windowWidth << "x" << m_config.windowHeight
              << " (VSync: " << (m_config.vsync ? "ON" : "OFF") << ")\n";
    std::cout << "========================================\n";

    // Settings first: they decide VSync and more. Measured runs ignore the player's file so
    // benchmarks are reproducible on any machine.
    declareEngineSettings(m_settings);
    m_settingsPersist = (m_config.maxFrames == 0);
    if (m_settingsPersist) {
        m_settingsPath = m_config.settingsPath;
        if (m_settingsPath.empty()) {
            const std::string dir = Window::userDataDirectory(m_config.gameId);
            if (!dir.empty()) m_settingsPath = fs::path(dir) / "settings.json";
        }
        if (!m_settingsPath.empty()) {
            m_settings.load(m_settingsPath);
            std::cout << "[SAGE][Settings] " << m_settingsPath.string() << "\n";
        }
    }
    if (!m_config.vsync) m_settings.setOverride("graphics.vsync", false); // --no-vsync / --benchmark

    WindowConfig windowConfig;
    windowConfig.title = m_config.appName;
    windowConfig.width = m_config.windowWidth;
    windowConfig.height = m_config.windowHeight;
    windowConfig.vsync = m_settings.getBool("graphics.vsync");
    windowConfig.resizable = true;

    if (!m_window.initialize(windowConfig)) {
        std::cerr << "[SAGE] Failed to initialize platform window.\n";
        return false;
    }

    {
        // Resolution choices are whatever this monitor supports, so the setting is declared
        // now that the window exists (a value saved earlier is picked up by declare()).
        SettingDef res;
        res.key = "graphics.resolution";
        res.type = SettingDef::Type::Choice;
        res.label = "Resolution";
        res.description = "Window size, and the screen mode in fullscreen. Borderless uses the desktop size.";
        for (const auto& [w, h] : m_window.availableResolutions()) res.choices.push_back(std::to_string(w) + "x" + std::to_string(h));
        const std::string current = std::to_string(m_window.width()) + "x" + std::to_string(m_window.height());
        if (std::find(res.choices.begin(), res.choices.end(), current) == res.choices.end()) res.choices.push_back(current);
        res.defaultValue = current;
        res.order = 25; // Right after the display mode (engine settings are numbered 10, 20, 30...)
        m_settings.declare(std::move(res));
    }

    const fs::path resolvedResources = resolveProjectPath(m_config.resourcesPath);
    m_projectRoot = resolvedResources.parent_path();
    if (!m_config.iconPath.empty()) m_window.setIconFromPng(resolveProjectPath(m_config.iconPath).string());
    m_resolvedScenePath = resolveProjectPath(m_config.scenePath);

    m_renderer = createOpenGLRenderer();
    if (m_renderer) {
        m_renderer->setAssetRoot(m_projectRoot); // Needed by initialize() to find engine/shaders
    }
    if (!m_renderer || !m_renderer->initialize(m_window.width(), m_window.height())) {
        std::cerr << "[SAGE] Failed to initialize 3D GPU renderer.\n";
        shutdown();
        return false;
    }
    m_renderer->setAssetRoot(m_projectRoot);
    m_renderer->setLightTileCulling(m_config.lightTileCulling);

    const RendererInfo gpu = m_renderer->info();
    std::cout << "[SAGE][GPU] Backend : " << gpu.backendName << "\n";
    std::cout << "[SAGE][GPU] Vendor  : " << gpu.gpuVendor << "\n";
    std::cout << "[SAGE][GPU] Renderer: " << gpu.gpuRenderer << "\n";
    std::cout << "[SAGE][GPU] Version : " << gpu.apiVersion << "\n";

    if (!m_physics.initialize()) {
        std::cerr << "[SAGE] Failed to initialize Jolt Physics.\n";
        shutdown();
        return false;
    }

    m_audio.initialize(m_config.silentAudio);
    m_audio.setAssetRoot(m_projectRoot);

    m_gameUI.initialize(m_window, m_projectRoot); // Logs and carries on if RmlUi can't start
    m_gameUI.setScale(m_settings.getFloat("accessibility.uiScale", 1.0f));
    const bool editorReady = m_editor.initialize(m_window);
    m_window.setRawEventCallback([this, editorReady](const void* sdlEvent) {
        // The F1 editor gets first pick; game menus get everything else.
        if (editorReady) m_editor.processEvent(sdlEvent);
        if (!(editorReady && (m_editor.wantsCaptureMouse() || m_editor.wantsCaptureKeyboard()))) {
            m_gameUI.processEvent(sdlEvent);
        }
    });

    m_startTime = Window::getTimeSeconds();

    m_jobs = std::make_unique<JobSystem>();
    m_world.setJobSystem(m_jobs.get());
    std::cout << "[SAGE][Jobs] " << m_jobs->threadCount() << " worker thread(s) for background work\n";

    if (fs::exists(m_resolvedScenePath)) {
        std::error_code ec;
        m_sceneWriteTime = fs::last_write_time(m_resolvedScenePath, ec);
        m_hasSceneWriteTime = !ec;
    }

    std::cout << "[SAGE][Lua] Scanning resources in: " << resolvedResources.string() << "\n";

    LuaHostCallbacks callbacks;
    callbacks.setWindowTitle = [this](const std::string& title) {
        m_scriptTitle = title;
    };
    // sage.getTime() / world.sampleWater() see SIMULATION time so every fixed tick
    // (including catch-up ticks within one frame) advances gameplay consistently.
    callbacks.getTimeSeconds = [this]() -> double {
        return m_simTime;
    };
    callbacks.getRealTimeSeconds = [this]() -> double {
        return Window::getTimeSeconds() - m_startTime;
    };
    callbacks.beforeResourcesStart = [this]() {
        m_gameUI.closeAll(); // Scripts reopen their menus in onStart
        if (!m_resolvedScenePath.empty() && fs::exists(m_resolvedScenePath)) {
            SceneLoader::loadFromFile(m_resolvedScenePath, m_world, &m_physics);
        }
    };
    callbacks.requestQuit = [this]() {
        m_window.requestClose();
    };
    callbacks.isUiCapturingKeyboard = [this]() -> bool {
        return m_editor.wantsCaptureKeyboard();
    };
    callbacks.isUiCapturingMouse = [this]() -> bool {
        return m_editor.wantsCaptureMouse() || m_gameUI.wantsMouse();
    };
    callbacks.setMouseLocked = [this](bool locked) {
        m_window.setMouseLocked(locked);
    };
    callbacks.isMouseLocked = [this]() -> bool {
        return m_window.isMouseLocked();
    };
    callbacks.isMeasuring = [this]() -> bool {
        return m_config.maxFrames > 0; // --benchmark, --smoke-test, --screenshot
    };

    m_lua.setResourceFilter(m_config.onlyResource);
    m_lua.setSettings(&m_settings, &m_actions);
    m_lua.setGameUI(&m_gameUI);
    m_gameUI.setLocalization(&m_localization);
    m_lua.setLocalization(&m_localization, m_projectRoot / "assets" / "lang");
    {
        fs::path worlds = m_config.worldsPath;
        if (worlds.empty()) {
            const std::string dir = Window::userDataDirectory(m_config.gameId);
            worlds = dir.empty() ? (m_projectRoot / "worlds") : (fs::path(dir) / "worlds");
        }
        m_lua.setWorldsFolder(worlds);
    }
    m_lua.initialize(resolvedResources, m_world, m_physics, m_audio, m_input, std::move(callbacks));
    if (m_renderer) {
        // Pre-warm all scene & Lua .glb models, 3D terrain & instanced grass BEFORE Frame 1 (eliminates v1.3 226ms hitch!)
        m_renderer->preloadModels(m_world);
    }
    if (m_config.remotePort != 0) {
        m_remote.start(m_config.remotePort); // Logs its own success/failure; the game runs either way
    }
    return true;
}

void Engine::shutdown() {
    saveSettings();
    m_remote.stop();
    m_lua.shutdown();
    m_window.setRawEventCallback(nullptr);
    m_gameUI.shutdown();
    m_editor.shutdown();
    m_audio.shutdown();
    m_physics.shutdown();
    m_world.setVoxelWorld(nullptr, {}); // Waits for its background jobs
    m_world.setJobSystem(nullptr);
    m_jobs.reset();
    m_world.clear();
    if (m_renderer) {
        m_renderer->shutdown();
        m_renderer.reset();
    }
    m_window.shutdown();
}

void Engine::fixedTick(double dt) {
    // Remember the pre-tick state so render() can blend smoothly toward the post-tick state.
    {
        CpuScope scope(m_cpuProfiler, "animation");
        m_world.captureTickSnapshot();
    }
    // "Press a key to rebind": the next key/button press becomes the binding.
    if (m_actions.isCapturing() && m_actions.updateCapture(m_input)) {
        m_settings.setSection("bindings", m_actions.saveOverrides());
    }
    if (!m_freeFlyMode) {
        CpuScope scope(m_cpuProfiler, "lua");
        m_lua.tick(dt);
    }
    if (VoxelWorld* voxels = m_world.voxels()) {
        CpuScope scope(m_cpuProfiler, "voxels");
        voxels->processCommands(); // Validates + applies break/place requests (ADR 0003)
    }
    // Physics samples the animated water at simulation time (never wall-clock), so the
    // same inputs always produce the same buoyancy result regardless of frame pacing.
    {
        CpuScope scope(m_cpuProfiler, "physics");
        m_physics.step(static_cast<float>(dt), m_world, static_cast<float>(m_simTime));
    }
    {
        CpuScope scope(m_cpuProfiler, "animation");
        m_world.updateAnimations(static_cast<float>(dt));
    }
    m_simTime += dt;
}

void Engine::applySettings(bool force) {
    VoxelWorld* voxels = m_world.voxels();
    const std::uint64_t voxelInstance = voxels ? voxels->instanceId() : 0;
    if (!force && m_settings.revision() == m_appliedSettingsRevision && voxelInstance == m_appliedVoxelInstance) return;
    m_appliedSettingsRevision = m_settings.revision();
    m_appliedVoxelInstance = voxelInstance;
    const Settings& s = m_settings;

    m_window.setVSync(s.getBool("graphics.vsync"));
    if (m_config.maxFrames == 0) {
        if (!m_config.resolutionFromCommandLine) {
            const std::string res = s.getString("graphics.resolution");
            const auto x = res.find('x');
            if (x != std::string::npos) m_window.setResolution(std::atoi(res.c_str()), std::atoi(res.c_str() + x + 1));
        }
        m_window.setDisplayMode(s.getString("graphics.displayMode"));
    }
    if (m_renderer) {
        GraphicsOptions g;
        g.shadows = s.getBool("graphics.shadows", true);
        g.ssao = s.getBool("graphics.ssao", true);
        g.ssr = s.getBool("graphics.ssr", true);
        g.bloom = s.getBool("graphics.bloom", true);
        g.godRays = s.getBool("graphics.godRays", true);
        g.fxaa = s.getBool("graphics.fxaa", true);
        g.cloudShadows = s.getBool("graphics.cloudShadows", true);
        g.brightness = s.getFloat("graphics.brightness", 1.0f);
        m_renderer->setGraphicsOptions(g);
        m_renderer->setVoxelBevelStrength(s.getFloat("graphics.bevelStrength", 1.0f));
        m_renderer->setVoxelNormalMapStrength(s.getFloat("graphics.normalMaps", 1.0f));
    }
    if (voxels) voxels->setViewDistance(s.getInt("graphics.renderDistance", 8));
    m_audio.setMasterVolume(s.getFloat("audio.master", 0.9f));
    m_audio.setBusVolume(AudioEngine::Bus::Effects, s.getFloat("audio.effects", 1.0f));
    m_audio.setBusVolume(AudioEngine::Bus::Ambience, s.getFloat("audio.ambience", 0.8f));
    m_audio.setBusVolume(AudioEngine::Bus::Ui, s.getFloat("audio.ui", 0.8f));
    m_gameUI.setScale(s.getFloat("accessibility.uiScale", 1.0f));
    // Language: open menus reload so their @{key} text is translated again (scripts refill
    // the text they set themselves when gameui.reloadCount() changes).
    const std::string language = s.getString("accessibility.language", "en");
    if (language != m_localization.language()) m_localization.setLanguage(language);
    syncUiLanguage();

    m_input.setStickDeadzone(s.getFloat("controls.stickDeadzone", 0.18f));
}

void Engine::syncUiLanguage() {
    // Documents opened before the language changed still show the old text: reload them.
    if (m_uiLanguage.empty()) m_uiLanguage = m_localization.language();
    if (m_localization.language() == m_uiLanguage) return;
    m_uiLanguage = m_localization.language();
    m_gameUI.reloadDocuments();
    std::cout << "[SAGE][Lang] Language: " << m_localization.languageName(m_uiLanguage) << "\n";
}

void Engine::saveSettings() {
    if (!m_settingsPersist || m_settingsPath.empty() || !m_settings.dirty()) return;
    std::string error;
    if (m_settings.save(m_settingsPath, &error)) {
        m_settings.markSaved();
    } else {
        std::cerr << "[SAGE][Settings] Could not save settings: " << error << "\n";
    }
}

void Engine::updateVoxels() {
    VoxelWorld* voxels = m_world.voxels();
    std::vector<ChunkMeshUpdate> updates;
    if (voxels) {
        CpuScope scope(m_cpuProfiler, "voxels");
        const CameraState& cam = m_world.camera();
        voxels->setStreamingCenter(cam.position.x, cam.position.y, cam.position.z);
        voxels->update();
        updates = voxels->takeMeshUpdates();
    }
    CpuScope scope(m_cpuProfiler, "voxelUpload");
    m_renderer->syncVoxels(voxels, updates);
}

void Engine::renderWorldInterpolated(const ClearColor& clearColor, double elapsedSeconds) {
    // Blend transforms between the last two fixed ticks for the GPU only, then restore
    // the real simulation state BEFORE the editor/Lua UI can read or edit it.
    // Free-fly and --cam cameras are already per-frame, so they are never blended.
    if (m_config.renderInterpolation) {
        CpuScope scope(m_cpuProfiler, "interpolation");
        const bool blendCamera = !m_freeFlyMode && !m_config.overrideCamera && !m_remoteCameraOverride;
        m_world.applyRenderInterpolation(m_interpAlpha, blendCamera);
    }
    {
        // Everything the renderer does on the CPU: culling, sorting, state changes,
        // uniform uploads and draw-call submission (split per pass in renderPasses).
        CpuScope scope(m_cpuProfiler, "renderSubmit");
        m_renderer->beginFrame(clearColor);
        m_renderer->renderWorld(m_world, static_cast<float>(elapsedSeconds));
        m_renderer->endFrame();
    }
    {
        CpuScope scope(m_cpuProfiler, "interpolation");
        m_world.restoreFromRenderInterpolation();
    }
}

void Engine::render(double elapsedSeconds) {
    if (m_config.overrideCamera) {
        m_world.camera().position = m_config.overrideCamPos;
        m_world.camera().target = m_config.overrideCamTarget;
    }
    const ClearColor clearColor{0.05f, 0.07f, 0.11f, 1.0f};
    applySettings(false);
    syncUiLanguage();
    updateVoxels();
    renderWorldInterpolated(clearColor, elapsedSeconds);

    if (!m_config.screenshotPath.empty() && m_config.maxFrames > 0) {
        // Captured on the final frame right before ImGui overlay so 3D world is 100% unobstructed!
    }

    {
        CpuScope scope(m_cpuProfiler, "gameUi");
        m_gameUI.update();
        m_gameUI.render();
    }

    EditorStats stats;
    stats.fps = m_smoothedFps;
    stats.frameMs = m_lastFrameMs;
    stats.gpuRenderer = m_renderer->info().gpuRenderer;
    stats.assetsDir = (m_projectRoot / "assets").string();
    stats.loadedModels = m_renderer->loadedModelCount();
    stats.grassClumps = m_renderer->grassInstanceCount();
    stats.culledEntities = m_renderer->lastCulledCount();
    stats.drawCalls = m_renderer->lastDrawCallCount();
    stats.instancedBatches = m_renderer->lastInstancedBatchCount();
    stats.instancedProps = m_renderer->lastInstancedPropCount();
    stats.savedDrawCalls = m_renderer->lastSavedDrawCalls();
    stats.luaResources = m_lua.activeResourceCount();
    stats.freeFlyMode = m_freeFlyMode;
    stats.gpuPasses = m_renderer->lastGpuPassTimings();
    stats.cpuSections = m_cpuProfiler.last(); // Previous frame (this one is still running)

    EditorActions actions;
    actions.onHotReload = [this]() {
        m_scriptTitle.clear();
        m_lua.reloadAll();
        if (m_renderer) {
            m_renderer->preloadModels(m_world);
        }
    };
    actions.onToggleFreeFly = [this]() {
        m_freeFlyMode = !m_freeFlyMode;
        if (m_freeFlyMode) {
            syncFreeFlyFromWorldCamera();
        }
    };
    actions.onTriggerShockwave = [this]() {
        // Engine code must not know game entity names: blast at whatever the camera looks at.
        m_physics.applyExplosion(m_world.camera().target, 24.0f, 360.0f);
        m_audio.playExplosion();
    };
    actions.onSaveScene = [this]() -> bool {
        const fs::path exportPath = m_projectRoot / "scenes" / "exported_scene.json";
        return SceneLoader::saveToFile(exportPath, m_world, std::string("SAGE v") + kEngineVersion + " Exported World");
    };
    actions.onRenderCustomUi = [this]() {
        CpuScope scope(m_cpuProfiler, "luaUI");
        m_lua.renderUI();
    };

    {
        CpuScope scope(m_cpuProfiler, "ui"); // Dear ImGui editor/HUD (Lua UI is its own section)
        m_editor.render(m_world, m_physics, m_audio, stats, actions);
    }
    {
        // Buffer swap: includes any wait for the driver/GPU to accept the frame.
        CpuScope scope(m_cpuProfiler, "present");
        m_window.swapBuffers();
    }
}

namespace {

// mean / p50 / p95 / max of a sample set (milliseconds).
nlohmann::json summarizeSamples(std::vector<float> samples) {
    nlohmann::json out;
    if (samples.empty()) {
        return out;
    }
    std::sort(samples.begin(), samples.end());
    double sum = 0.0;
    for (float s : samples) sum += s;
    const auto pct = [&samples](double p) {
        return samples[static_cast<std::size_t>(std::lround(p / 100.0 * static_cast<double>(samples.size() - 1)))];
    };
    out["meanMs"] = sum / static_cast<double>(samples.size());
    out["p50Ms"] = pct(50.0);
    out["p95Ms"] = pct(95.0);
    out["maxMs"] = samples.back();
    return out;
}

// One summary object per name: [{name, meanMs, p50Ms, p95Ms, maxMs}, ...].
nlohmann::json summarizeSeries(const std::vector<std::string>& names, const std::vector<std::vector<float>>& samples) {
    nlohmann::json arr = nlohmann::json::array();
    for (std::size_t i = 0; i < names.size() && i < samples.size(); ++i) {
        nlohmann::json entry = summarizeSamples(samples[i]);
        entry["name"] = names[i];
        arr.push_back(entry);
    }
    return arr;
}

// Steady-state statistics over frames AFTER the warm-up window. Percentiles matter
// more than averages for games: p99 captures the hitches players actually feel.
nlohmann::json computeFrameStats(const std::vector<float>& frameTimesMs, int warmupFrames, bool vsync) {
    const std::size_t skip = static_cast<std::size_t>(std::max(0, warmupFrames));
    if (frameTimesMs.size() <= skip) {
        return {{"measuredFrames", 0}, {"warmupFrames", skip}};
    }
    std::vector<float> samples(frameTimesMs.begin() + static_cast<std::ptrdiff_t>(skip), frameTimesMs.end());
    std::sort(samples.begin(), samples.end());

    double sum = 0.0;
    for (float s : samples) {
        sum += s;
    }
    const auto percentile = [&samples](double p) -> double {
        // Nearest-rank percentile on the sorted samples.
        const double rank = p / 100.0 * static_cast<double>(samples.size() - 1);
        return samples[static_cast<std::size_t>(std::lround(rank))];
    };
    const double mean = sum / static_cast<double>(samples.size());

    nlohmann::json stats;
    stats["warmupFrames"] = skip;
    stats["measuredFrames"] = samples.size();
    stats["meanFrameMs"] = mean;
    stats["p50FrameMs"] = percentile(50.0);
    stats["p95FrameMs"] = percentile(95.0);
    stats["p99FrameMs"] = percentile(99.0);
    stats["maxFrameMs"] = samples.back();
    stats["meanFps"] = mean > 0.001 ? 1000.0 / mean : 0.0;
    if (samples.size() < 300) {
        stats["warning"] = "Fewer than 300 measured frames: too few for reliable comparisons. Use --benchmark.";
    }
    if (vsync) {
        stats["vsyncWarning"] = "VSync was ON: frame times are capped by the display refresh rate.";
    }
    return stats;
}

} // namespace

void Engine::SampleSeries::add(const std::vector<TimingSample>& frame) {
    std::vector<float> row(names.size(), 0.0f);
    for (const TimingSample& t : frame) {
        auto it = std::find(names.begin(), names.end(), t.name);
        if (it == names.end()) {
            // New name: back-fill zeros for the frames before it first appeared.
            names.emplace_back(t.name);
            samples.emplace_back(frames, 0.0f);
            row.push_back(0.0f);
            it = std::prev(names.end());
        }
        row[static_cast<std::size_t>(it - names.begin())] += t.ms;
    }
    for (std::size_t i = 0; i < names.size(); ++i) {
        samples[i].push_back(row[i]);
    }
    ++frames;
}

void Engine::recordGpuPassTimings() {
    if (!m_renderer) return;
    // CPU timings are immediate: record every measured frame.
    m_cpuSectionSeries.add(m_cpuProfiler.last());
    m_cpuRenderPassSeries.add(m_renderer->lastCpuPassTimings());

    const std::uint64_t id = m_renderer->gpuTimingFrameId();
    if (id == m_lastGpuTimingId) return; // No newly completed GPU frame yet
    m_lastGpuTimingId = id;
    const std::vector<GpuPassTiming> gpu = m_renderer->lastGpuPassTimings();
    float total = 0.0f;
    for (const GpuPassTiming& t : gpu) {
        total += t.ms;
    }
    m_gpuPassSeries.add(gpu);
    m_gpuTotalSamples.push_back(total);
}

void Engine::writeSessionTelemetry(int totalFrames, double totalSeconds) const {
    if (m_projectRoot.empty() || totalFrames <= 0) {
        return;
    }
    const fs::path logsDir = m_projectRoot / "logs";
    std::error_code ec;
    fs::create_directories(logsDir, ec);
    const fs::path outPath = logsDir / "last_session_telemetry.json";

    const double avgMs = m_frameMsAccum / static_cast<double>(totalFrames);
    const double avgFps = avgMs > 0.01 ? (1000.0 / avgMs) : 0.0;
    const RendererInfo gpu = m_renderer ? m_renderer->info() : RendererInfo{};
    const SkySettings& sky = m_world.sky();

    nlohmann::json j;
    j["engineVersion"] = kEngineVersion;
    j["buildConfig"] = buildConfigName();
    j["runMode"] = m_config.benchmarkMode ? "benchmark" : (m_config.maxFrames > 0 ? "smoke-test" : "interactive");
    j["smokeTest"] = (m_config.maxFrames > 0 && !m_config.benchmarkMode);
    j["vsync"] = m_config.vsync;
    j["gpu"] = {
        {"renderer", gpu.gpuRenderer},
        {"vendor", gpu.gpuVendor},
        {"backend", gpu.backendName}
    };
    j["performance"] = {
        {"totalFrames", totalFrames},
        {"sessionSeconds", totalSeconds},
        {"avgFrameMs", avgMs},
        {"peakFrameMs", m_peakFrameMs},
        {"avgFps", avgFps},
        {"lastDrawCalls", m_renderer ? m_renderer->lastDrawCallCount() : 0},
        {"instancedBatches", m_renderer ? m_renderer->lastInstancedBatchCount() : 0},
        {"instancedProps", m_renderer ? m_renderer->lastInstancedPropCount() : 0},
        {"savedDrawCalls", m_renderer ? m_renderer->lastSavedDrawCalls() : 0}
    };
    j["performance"]["note"] =
        "avgFrameMs/peakFrameMs include cold-start frames. Compare versions ONLY with steadyState from a "
        "Release --benchmark run (VSync off); smoke-test numbers are dominated by the first-frame hitch.";
    j["steadyState"] = computeFrameStats(m_frameTimesMs, m_config.warmupFrames, m_config.vsync);
    if (!m_gpuTotalSamples.empty()) {
        // GPU time per render pass (timer queries). Unlike CPU frame time this shows WHERE
        // the GPU spends its time, so optimizations can target the expensive pass.
        nlohmann::json gpuTimes;
        gpuTimes["note"] = "GPU milliseconds per render pass (GL_TIME_ELAPSED), after warm-up. Excludes the ImGui overlay.";
        gpuTimes["frames"] = m_gpuTotalSamples.size();
        gpuTimes["total"] = summarizeSamples(m_gpuTotalSamples);
        gpuTimes["passes"] = summarizeSeries(m_gpuPassSeries.names, m_gpuPassSeries.samples);
        j["steadyState"]["gpu"] = gpuTimes;
    }
    if (m_cpuSectionSeries.frames > 0) {
        // CPU time per engine-loop section (exclusive: nested sections are not double-counted;
        // "other" = frame time not covered by any section). renderPasses splits "renderSubmit".
        nlohmann::json cpuTimes;
        cpuTimes["note"] = "CPU milliseconds per frame (mean includes frames where a section didn't run), after warm-up. "
                           "'present' includes waiting for the driver/GPU at buffer swap.";
        cpuTimes["frames"] = m_cpuSectionSeries.frames;
        cpuTimes["sections"] = summarizeSeries(m_cpuSectionSeries.names, m_cpuSectionSeries.samples);
        cpuTimes["renderPasses"] = summarizeSeries(m_cpuRenderPassSeries.names, m_cpuRenderPassSeries.samples);
        j["steadyState"]["cpu"] = cpuTimes;
    }
    if (m_config.benchmarkMode && j["steadyState"].value("measuredFrames", 0) > 0) {
        const auto& s = j["steadyState"];
        std::cout << std::fixed << std::setprecision(2)
                  << "[SAGE][Benchmark] " << s["measuredFrames"].get<std::size_t>() << " frames after "
                  << s["warmupFrames"].get<std::size_t>() << " warm-up | mean " << s["meanFrameMs"].get<double>()
                  << " ms | p50 " << s["p50FrameMs"].get<double>() << " | p95 " << s["p95FrameMs"].get<double>()
                  << " | p99 " << s["p99FrameMs"].get<double>() << " | max " << s["maxFrameMs"].get<double>()
                  << " ms (" << buildConfigName() << ", VSync " << (m_config.vsync ? "ON" : "OFF") << ")\n";
    }
    if (m_config.benchmarkMode && j["steadyState"].contains("gpu")) {
        const auto& gpuTimes = j["steadyState"]["gpu"];
        std::cout << std::fixed << std::setprecision(2) << "[SAGE][Benchmark][GPU] total p50 "
                  << gpuTimes["total"]["p50Ms"].get<double>() << " ms | mean per pass:";
        for (const auto& p : gpuTimes["passes"]) {
            std::cout << " " << p["name"].get<std::string>() << " " << p["meanMs"].get<double>();
        }
        std::cout << " ms\n";
    }
    if (m_config.benchmarkMode && j["steadyState"].contains("cpu")) {
        const auto& cpuTimes = j["steadyState"]["cpu"];
        std::cout << std::fixed << std::setprecision(2) << "[SAGE][Benchmark][CPU] mean per frame:";
        for (const auto& sec : cpuTimes["sections"]) {
            std::cout << " " << sec["name"].get<std::string>() << " " << sec["meanMs"].get<double>();
        }
        std::cout << " ms\n[SAGE][Benchmark][CPU] renderSubmit by pass:";
        for (const auto& pass : cpuTimes["renderPasses"]) {
            std::cout << " " << pass["name"].get<std::string>() << " " << pass["meanMs"].get<double>();
        }
        std::cout << " ms\n";
    }
    j["world"] = {
        {"entities", m_world.entityCount()},
        {"loadedModels", m_renderer ? m_renderer->loadedModelCount() : 0},
        {"grassClumps", m_renderer ? m_renderer->grassInstanceCount() : 0},
        {"lastCulledEntities", m_renderer ? m_renderer->lastCulledCount() : 0},
        {"activeRagdolls", m_world.activeRagdollCount()},
        {"joltBodies", m_physics.bodyCount()},
        {"dynamicBodies", m_physics.dynamicBodyCount()},
        {"pointLights", m_world.pointLights().size()},
        {"luaResources", m_lua.activeResourceCount()},
        {"luaReloads", m_lua.reloadCount()}
    };
    j["features"] = {
        {"terrain3D", m_world.terrain().enabled},
        {"instancedProps", sky.instancedPropsEnabled},
        {"grassInstanced", sky.grassEnabled},
        {"ssr", sky.ssrEnabled},
        {"godRays", sky.godRaysEnabled},
        {"cloudShadows", sky.cloudShadowsEnabled},
        {"fxaa", sky.fxaaEnabled},
        {"ssao", sky.ssaoEnabled},
        {"bloom", sky.bloomEnabled},
        {"shadows3Cascade", sky.shadowsEnabled}
    };

    if (const VoxelWorld* voxels = m_world.voxels()) {
        const VoxelStats vs = voxels->stats();
        j["voxels"] = {
            {"viewDistanceChunks", voxels->config().viewDistance},
            {"loadedChunks", vs.loadedChunks},
            {"meshedChunks", vs.meshedChunks},
            {"quads", vs.totalQuads},
            {"chunksGenerated", vs.chunksGenerated},
            {"chunksMeshed", vs.chunksMeshed},
            {"avgGenerateMsPerChunk", vs.avgGenerateMs},
            {"avgMeshMsPerChunk", vs.avgMeshMs},
            {"blockMemoryMB", static_cast<double>(vs.memoryBytes) / (1024.0 * 1024.0)},
            {"workerThreads", m_jobs ? m_jobs->threadCount() : 0u},
            {"initialLoadMs", m_voxelInitialLoadMs}
        };
    }

    std::ofstream out(outPath, std::ios::trunc);
    if (out.is_open()) {
        out << j.dump(2) << "\n";
        std::cout << "[SAGE][AI-Telemetry] Saved session metrics -> " << outPath.string() << "\n";
    }
}

void Engine::updateWindowTitle(double fps) {
    std::ostringstream oss;
    if (m_freeFlyMode) {
        oss << "SAGE 3D Free-Fly Camera (Drag Mouse + WASD/Q/E, Tab = Drive) | "
            << std::fixed << std::setprecision(0) << fps << " FPS";
    } else if (!m_scriptTitle.empty()) {
        oss << m_scriptTitle << " | " << std::fixed << std::setprecision(0) << fps << " FPS";
    } else {
        oss << m_config.appName
            << " | " << std::fixed << std::setprecision(0) << fps << " FPS"
            << " | F1 Editor | F5 Reload";
    }
    m_window.setTitle(oss.str());
}

int Engine::run() {
    if (!initialize()) {
        return 1;
    }

    // Measured runs (--benchmark, --smoke-test, --screenshot) load the voxel world around the
    // camera completely BEFORE the first frame, so the measurement is the steady game and not
    // chunks streaming in. Interactive play streams progressively instead.
    if (VoxelWorld* voxels = m_world.voxels(); voxels && m_config.maxFrames > 0) {
        if (m_config.overrideCamera) {
            m_world.camera().position = m_config.overrideCamPos;
            m_world.camera().target = m_config.overrideCamTarget;
        }
        const CameraState& cam = m_world.camera();
        voxels->setStreamingCenter(cam.position.x, cam.position.y, cam.position.z);
        const double t0 = Window::getTimeSeconds();
        const bool loaded = voxels->finishLoading(60.0);
        m_voxelInitialLoadMs = (Window::getTimeSeconds() - t0) * 1000.0;
        const VoxelStats vs = voxels->stats();
        std::cout << "[SAGE][Voxel] Pre-loaded " << vs.loadedChunks << " chunks (" << vs.totalQuads << " quads) in "
                  << static_cast<int>(m_voxelInitialLoadMs) << " ms" << (loaded ? "" : " (TIMED OUT)") << "\n";
    }

    m_running = true;

    double previousTime = Window::getTimeSeconds();
    double accumulator = 0.0;

    double fpsTimer = 0.0;
    double hotReloadTimer = 0.0;
    int fpsFrames = 0;
    int totalFrames = 0;

    constexpr double kMaxFrameDelta = 0.25;
    constexpr double kHotReloadInterval = 0.50;

    while (m_running && !m_window.shouldClose()) {
        const double currentTime = Window::getTimeSeconds();
        const double rawFrameDelta = currentTime - previousTime;
        // Simulation catch-up is clamped (avoids the "spiral of death" after a long hitch)...
        const double frameDelta = std::min(rawFrameDelta, kMaxFrameDelta);
        previousTime = currentTime;
        // ...but telemetry records the REAL frame time, otherwise every hitch reads as exactly 250 ms.
        m_lastFrameMs = static_cast<float>(rawFrameDelta * 1000.0);
        m_frameMsAccum += static_cast<double>(m_lastFrameMs);
        if (totalFrames > 1 && m_lastFrameMs > m_peakFrameMs) {
            m_peakFrameMs = m_lastFrameMs;
        }
        if (totalFrames > 0) {
            // Frame 0's delta is the gap between initialize() and the first loop pass, not a frame.
            m_frameTimesMs.push_back(m_lastFrameMs);
        }

        m_cpuProfiler.beginFrame();
        {
            CpuScope scope(m_cpuProfiler, "events");
            m_window.pollEvents(m_input);
        }

        if (m_window.wasResized()) {
            m_renderer->onResize(m_window.width(), m_window.height());
            m_gameUI.setViewport(m_window.width(), m_window.height());
            m_window.clearResizedFlag();
        }

        // Only handle Escape at engine level if no Lua resource is active (otherwise Lua manages Pause Menu!)
        if (m_input.wasKeyPressed(Key::Escape) && m_lua.activeResourceCount() == 0) {
            m_window.requestClose();
            break;
        }

        if (m_input.wasKeyPressed(Key::F1)) {
            m_editor.toggleVisible();
        }

        if (m_input.wasKeyPressed(Key::Tab)) {
            m_freeFlyMode = !m_freeFlyMode;
            if (m_freeFlyMode) {
                syncFreeFlyFromWorldCamera();
                std::cout << "[SAGE][Camera] Free-Fly 3D Camera ON\n";
            } else {
                std::cout << "[SAGE][Camera] Drive Camera ON\n";
            }
        }

        if (m_input.wasKeyPressed(Key::F5)) {
            std::cout << "\n[SAGE][HotReload] Manual reload triggered (F5)...\n";
            m_scriptTitle.clear();
            m_lua.reloadAll();
            if (m_renderer) {
                m_renderer->preloadModels(m_world);
            }
        }

        hotReloadTimer += frameDelta;
        if (hotReloadTimer >= kHotReloadInterval) {
            hotReloadTimer = 0.0;
            CpuScope scope(m_cpuProfiler, "hotReload");
            m_gameUI.checkHotReload();
            // A saved lang/*.json: new strings, and menus reload so @{key} text updates.
            if (m_localization.reloadIfChanged()) {
                declareLanguageSetting(m_settings, m_localization); // A new <code>.json adds a language
                m_gameUI.reloadDocuments();
            }
            if (!checkSceneHotReload() && m_lua.checkHotReload()) {
                m_scriptTitle.clear();
            }
        }

        if (m_freeFlyMode) {
            updateFreeFlyCamera(static_cast<float>(frameDelta));
        }

        accumulator += frameDelta;
        while (accumulator >= m_config.fixedTimeStep) {
            fixedTick(m_config.fixedTimeStep);
            m_input.endTick(); // Presses/mouse motion are seen by exactly one tick
            accumulator -= m_config.fixedTimeStep;
        }

        // Settings housekeeping: save ~1 s after the last change; mute in the background.
        if (m_settings.dirty()) {
            m_settingsSaveTimer += frameDelta;
            if (m_settingsSaveTimer > 1.0) {
                saveSettings();
                m_settingsSaveTimer = 0.0;
            }
        }
        if (!m_config.silentAudio) {
            m_audio.setMuted(m_settings.getBool("audio.muteUnfocused", true) && !m_window.hasFocus());
        }

        // (GPU pass timings are read a few frames late, see recordGpuPassTimings)
        // Shader time = simulation time + the not-yet-simulated remainder, so GPU water waves
        // stay in lock-step with the CPU buoyancy samples while still animating smoothly.
        m_renderTime = m_simTime + accumulator;
        // How far we are between the last tick and the next one (0..1) for render interpolation.
        m_interpAlpha = static_cast<float>(accumulator / m_config.fixedTimeStep);
        render(m_renderTime);

        // Frame rate limit (setting graphics.fpsLimit; 0 = off). Sleep most of the remaining
        // time, then spin the last ~1.5 ms for an even frame pace. Never in measured runs.
        if (const int fpsLimit = m_settings.getInt("graphics.fpsLimit", 0); fpsLimit > 0 && m_config.maxFrames == 0) {
            CpuScope scope(m_cpuProfiler, "fpsLimit");
            const double target = 1.0 / static_cast<double>(fpsLimit);
            for (double elapsed = Window::getTimeSeconds() - currentTime; elapsed < target;
                 elapsed = Window::getTimeSeconds() - currentTime) {
                const double remaining = target - elapsed;
                if (remaining > 0.002) std::this_thread::sleep_for(std::chrono::microseconds(static_cast<long long>((remaining - 0.0015) * 1e6)));
            }
        }

        m_cpuProfiler.endFrame();
        processRemoteCommands(); // Remote/MCP commands run here: between frames, on the main thread
        ++totalFrames;
        if (m_config.maxFrames > 0 && totalFrames > m_config.warmupFrames) {
            recordGpuPassTimings();
        }
        if (!m_config.screenshotPath.empty() && m_config.maxFrames > 0 && totalFrames == m_config.maxFrames) {
            // Re-render pure 3D world cleanly (no MENU overlay) & read back exact backbuffer PNG!
            renderWorldInterpolated({0.05f, 0.07f, 0.11f, 1.0f}, m_renderTime);
            if (m_config.screenshotIncludesUi) m_gameUI.render();
            m_renderer->captureScreenshot(m_config.screenshotPath);
        }
        ++fpsFrames;
        fpsTimer += frameDelta;
        if (fpsTimer >= 0.25) {
            const double fps = static_cast<double>(fpsFrames) / fpsTimer;
            m_smoothedFps = static_cast<float>(fps);
            updateWindowTitle(fps);
            fpsTimer = 0.0;
            fpsFrames = 0;
        }

        if (m_config.maxFrames > 0 && totalFrames >= m_config.maxFrames) {
            std::cout << "[SAGE] v" << kEngineVersion
                      << (m_config.benchmarkMode ? " Benchmark" : " Smoke test")
                      << " completed (" << totalFrames
                      << " frames, " << m_lua.activeResourceCount()
                      << " Lua resource(s), " << m_world.entityCount()
                      << " entities, " << m_renderer->loadedModelCount()
                      << " .glb model(s), " << m_renderer->lastInstancedBatchCount()
                      << " instanced batches (" << m_renderer->lastSavedDrawCalls()
                      << " draw calls saved), " << m_renderer->grassInstanceCount()
                      << " grass clumps, " << m_renderer->lastCulledCount()
                      << " culled, " << m_physics.bodyCount()
                      << " Jolt bodies, " << m_world.pointLights().size()
                      << " dynamic light(s)).\n";
            break;
        }
    }

    writeSessionTelemetry(totalFrames, Window::getTimeSeconds() - m_startTime);
    m_running = false;
    shutdown();
    std::cout << "[SAGE] Engine shut down cleanly.\n";
    return 0;
}

} // namespace sage
