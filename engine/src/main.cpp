#include "sage/engine.h"
#include "sage/version.h"

#include <charconv>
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
    return engine.run();
}
