#pragma once

// WorldSaves: the list of saved worlds of a game, one folder each (ADR 0006, docs/saves.md).
//
//   <user folder>/worlds/<id>/world.json      name, seed, dates, play time, the game's data
//   <user folder>/worlds/<id>/regions/*.sgr   changed chunks (ChunkStore)
//
// world.json is plain JSON so players and tools can read it; "game" is free for the game's
// own data (player position, inventory, story flags...). It is written to a .tmp file
// that then replaces the old one, so a crash never leaves it half-written.
//
// Headless (tests/test_world_saves.cpp).

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sage {

struct WorldInfo {
    std::string id;             // Folder name: lowercase letters, digits, '-' and '_'
    std::string name;           // What the player typed
    std::uint32_t seed = 0;
    std::int64_t created = 0;   // Unix time (seconds)
    std::int64_t lastPlayed = 0;
    double playSeconds = 0.0;
    nlohmann::json game = nlohmann::json::object();
};

class WorldSaves {
public:
    static constexpr int kFormatVersion = 1;

    explicit WorldSaves(std::filesystem::path root);
    const std::filesystem::path& root() const { return m_root; }
    std::filesystem::path folderOf(const std::string& id) const { return m_root / id; }

    // Every readable world, most recently played first. Unreadable ones are logged and skipped.
    std::vector<WorldInfo> list() const;
    // Creates the folder and world.json. The id is made from the name ("My World!" ->
    // "my-world", then "my-world-2"...). Returns false with `error` set on failure.
    bool create(const std::string& name, std::uint32_t seed, WorldInfo& out, std::string& error);
    bool read(const std::string& id, WorldInfo& out, std::string& error) const;
    bool write(const WorldInfo& info, std::string& error) const;
    // Deletes the world's folder (only folders that hold a world.json, inside root()).
    bool remove(const std::string& id, std::string& error);

    static bool isValidId(const std::string& id);
    static std::string idFromName(const std::string& name);
    static std::int64_t now();

private:
    std::filesystem::path m_root;
};

} // namespace sage
