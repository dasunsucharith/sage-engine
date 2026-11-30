// The command-line entry point. Built twice:
//  * sage.exe: the engine with every developer flag (--scene, --benchmark, --remote...).
//  * Game executables such as Shardfall.exe (CMake sage_add_game): the same code with
//    SAGE_GAME_ID defined. They start that game directly, have no console window, write
//    their log to the player's data folder and show a message box if they can't start.
//    Developer flags still work, e.g. Shardfall.exe --console --resolution 1920x1080.

#include "sage/engine.h"
#include "sage/platform/window.h"
#include "sage/version.h"

#include <charconv>
#include <cstdio>
#include <filesystem>
#ifdef _WIN32
#include <io.h>
#endif
#include <iostream>
#include <string>
#include <string_view>

namespace {

// Parses an optional positive integer argument following a flag (e.g. `--benchmark 900`).
// Returns true and advances `i` only when the next argv entry is a number.
bool parseOptionalCount(int argc, char* argv[], int& i, int& outValue) {
    if (i + 1 >= argc) {
        return false;
    }
    const std::string_view next(argv[i + 1]);
    int value = 0;
    const auto [ptr, ec] = std::from_chars(next.data(), next.data() + next.size(), value);
    if (ec != std::errc{} || ptr != next.data() + next.size() || value <= 0) {
        return false;
    }
    outValue = value;
    ++i;
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    sage::EngineConfig config;
    config.appName = std::string("SAGE Engine v") + sage::kEngineVersion;
    config.windowWidth = 1280;
    config.windowHeight = 720;

#ifdef SAGE_GAME_ID
    // ---- Game executable: start the game directly ----
    config.scenePath = SAGE_GAME_SCENE;
    config.onlyResource = SAGE_GAME_ID;
    config.gameId = SAGE_GAME_ID;
    config.appName = SAGE_GAME_TITLE;
    config.iconPath = SAGE_GAME_ICON;
    config.windowWidth = 1600;
    config.windowHeight = 900;
    // Work from the executable's folder, wherever the game was started from (shortcut,
    // Start menu, another drive), so its resources/ and assets/ are always found.
    {
        const std::string exeDir = sage::Window::executableDirectory();
        std::error_code ec;
        if (!exeDir.empty() && std::filesystem::exists(std::filesystem::path(exeDir) / "resources", ec)) {
            std::filesystem::current_path(exeDir, ec);
        }
    }
    // There is no console window: write the log to a file the player can send for help.
    bool keepConsole = false;
    for (int i = 1; i < argc; ++i) keepConsole |= std::string_view(argv[i]) == "--console";
    std::string logPath;
    if (!keepConsole) {
        const std::string dataDir = sage::Window::userDataDirectory(SAGE_GAME_ID);
        logPath = (dataDir.empty() ? std::string() : dataDir) + "log.txt";
#ifdef _WIN32
        FILE* redirected = nullptr;
        const bool opened = freopen_s(&redirected, logPath.c_str(), "w", stdout) == 0;
#else
        const bool opened = std::freopen(logPath.c_str(), "w", stdout) != nullptr;
#endif
        if (opened) {
            std::setvbuf(stdout, nullptr, _IONBF, 0); // Nothing lost if the game crashes
#ifdef _WIN32
            _dup2(_fileno(stdout), _fileno(stderr));
#else
            std::freopen(logPath.c_str(), "a", stderr);
#endif
        } else {
            logPath.clear();
        }
    }
#endif

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--smoke-test") {
            // Quick "does it boot & render" check. NOT a performance measurement:
            // 12 frames are dominated by the cold-start hitch. Use --benchmark for numbers.
            config.maxFrames = 12;
            config.warmupFrames = 2;
            config.silentAudio = true;
        } else if (arg == "--benchmark") {
            // Steady-state performance run: warm up, then measure N frames with VSync OFF
            // so frame times reflect real CPU+GPU cost instead of the monitor refresh rate.
            int measured = 600;
            parseOptionalCount(argc, argv, i, measured);
            config.benchmarkMode = true;
            config.warmupFrames = 120;
            // +1: frame 0 has no previous frame to measure against.
            config.maxFrames = config.warmupFrames + measured + 1;
            config.vsync = false;
            config.silentAudio = true;
        } else if (arg == "--scene" && i + 1 < argc) {
            config.scenePath = argv[++i];
        } else if (arg == "--resource" && i + 1 < argc) {
            config.onlyResource = argv[++i];
        } else if (arg == "--survival") {
            config.scenePath = "scenes/survival_island.json";
            config.onlyResource = "survival_game";
            config.gameId = "echo_island";
            config.appName = std::string("Wild Frontier: Echo Island (SAGE Engine v") + sage::kEngineVersion + ")";
        } else if (arg == "--shardfall") {
            // Shardfall (working title): the voxel game developed alongside the engine.
            config.scenePath = "scenes/shardfall.json";
            config.onlyResource = "shardfall";
            config.gameId = "shardfall";
            config.appName = std::string("Shardfall (SAGE Engine v") + sage::kEngineVersion + ")";
        } else if (arg == "--settings" && i + 1 < argc) {
            config.settingsPath = argv[++i]; // Use this settings.json (tests, portable installs)
        } else if (arg == "--worlds" && i + 1 < argc) {
            config.worldsPath = argv[++i]; // Saved worlds folder (tests, portable installs)
        } else if (arg == "--console") {
            // Game executables: keep log output in the console instead of log.txt
        } else if (arg == "--mute") {
            config.silentAudio = true;
        } else if (arg == "--no-vsync") {
            config.vsync = false;
        } else if (arg == "--resolution" && i + 1 < argc) {
            // e.g. --resolution 1920x1080 (window size; useful to test pixel-bound vs geometry-bound)
            const std::string_view res(argv[++i]);
            const auto x = res.find('x');
            int w = 0, h = 0;
            if (x != std::string_view::npos) {
                std::from_chars(res.data(), res.data() + x, w);
                std::from_chars(res.data() + x + 1, res.data() + res.size(), h);
            }
            if (w >= 320 && h >= 200 && w <= 7680 && h <= 4320) {
                config.windowWidth = w;
                config.windowHeight = h;
                config.resolutionFromCommandLine = true;
            } else {
                std::cerr << "[SAGE] --resolution expects WIDTHxHEIGHT, e.g. 1920x1080 (ignored)\n";
            }
        } else if (arg == "--remote") {
            // Localhost remote control for the MCP bridge (tools/sage_mcp). Optional port.
            int port = 47800;
            parseOptionalCount(argc, argv, i, port);
            if (port < 1024 || port > 65535) {
                std::cerr << "[SAGE] --remote port must be 1024..65535; using 47800\n";
                port = 47800;
            }
            config.remotePort = static_cast<std::uint16_t>(port);
        } else if (arg == "--no-light-tiles") {
            config.lightTileCulling = false;
        } else if (arg == "--no-interp") {
            config.renderInterpolation = false;
        } else if (arg == "--screenshot" && i + 1 < argc) {
            config.screenshotPath = argv[++i];
        } else if (arg == "--screenshot-ui" && i + 1 < argc) {
            config.screenshotPath = argv[++i]; // Like --screenshot, but includes the game menus/HUD
            config.screenshotIncludesUi = true;
        } else if (arg == "--cam" && i + 6 < argc) {
            try {
                config.overrideCamPos = {std::stof(argv[i + 1]), std::stof(argv[i + 2]), std::stof(argv[i + 3])};
                config.overrideCamTarget = {std::stof(argv[i + 4]), std::stof(argv[i + 5]), std::stof(argv[i + 6])};
                config.overrideCamera = true;
            } catch (const std::exception&) {
                std::cerr << "[SAGE] --cam expects 6 numbers: --cam px py pz tx ty tz (ignored)\n";
            }
            i += 6;
        } else {
            std::cerr << "[SAGE] Unknown argument ignored: " << arg << "\n";
        }
    }

    sage::Engine engine(config);
    const int result = engine.run();
#ifdef SAGE_GAME_ID
    if (result != 0) {
        sage::Window::showErrorBox(std::string(SAGE_GAME_TITLE) + " could not start",
                                   "Something went wrong while starting the game.\n\nDetails are in the log file:\n" +
                                       (logPath.empty() ? std::string("(no log file; run with --console)") : logPath));
    }
#endif
    return result;
}
