#include "sage/voxel/world_saves.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>

namespace fs = std::filesystem;
using nlohmann::json;

namespace sage {

WorldSaves::WorldSaves(fs::path root) : m_root(std::move(root)) {}

std::int64_t WorldSaves::now() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

bool WorldSaves::isValidId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    return std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
    });
}

std::string WorldSaves::idFromName(const std::string& name) {
    std::string id;
    for (unsigned char c : name) {
        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
            id.push_back(static_cast<char>(c));
        } else if (!id.empty() && id.back() != '-') {
            id.push_back('-'); // Spaces, punctuation and non-ASCII letters become one '-'
        }
        if (id.size() >= 40) break;
    }
    while (!id.empty() && id.back() == '-') id.pop_back();
    return id.empty() ? "world" : id;
}

bool WorldSaves::read(const std::string& id, WorldInfo& out, std::string& error) const {
    if (!isValidId(id)) {
        error = "\"" + id + "\" is not a world id";
        return false;
    }
    const fs::path file = folderOf(id) / "world.json";
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        error = "no world.json in " + folderOf(id).string();
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        error = file.string() + " is not valid JSON";
        return false;
    }
    if (j.value("format", 0) > kFormatVersion) {
        error = file.string() + " was saved by a newer version of the game";
        return false;
    }
    WorldInfo w;
    w.id = id;
    w.name = j.value("name", id);
    w.seed = static_cast<std::uint32_t>(j.value("seed", std::int64_t{0}));
    w.created = j.value("created", std::int64_t{0});
    w.lastPlayed = j.value("lastPlayed", w.created);
    w.playSeconds = j.value("playSeconds", 0.0);
    if (j.contains("game") && j["game"].is_object()) w.game = j["game"];
    out = std::move(w);
    return true;
}

bool WorldSaves::write(const WorldInfo& w, std::string& error) const {
    if (!isValidId(w.id)) {
        error = "\"" + w.id + "\" is not a world id";
        return false;
    }
    const json j = {{"format", kFormatVersion}, {"name", w.name},           {"seed", w.seed},
                    {"created", w.created},     {"lastPlayed", w.lastPlayed}, {"playSeconds", w.playSeconds},
                    {"game", w.game}};
    const fs::path dir = folderOf(w.id);
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path file = dir / "world.json";
    fs::path tmp = file;
    tmp += ".tmp";
    {
        std::ofstream outFile(tmp, std::ios::binary | std::ios::trunc);
        if (!outFile) {
            error = "cannot write " + tmp.string();
            return false;
        }
        outFile << j.dump(2) << "\n";
        if (!outFile) {
            error = "disk full or write error in " + tmp.string();
            return false;
        }
    }
    fs::rename(tmp, file, ec);
    if (ec) {
        error = "cannot replace " + file.string() + ": " + ec.message();
        return false;
    }
    return true;
}

bool WorldSaves::create(const std::string& name, std::uint32_t seed, WorldInfo& out, std::string& error) {
    const std::string base = idFromName(name);
    std::string id = base;
    std::error_code ec;
    for (int n = 2; fs::exists(folderOf(id), ec); ++n) id = base + "-" + std::to_string(n);
    WorldInfo w;
    w.id = id;
    w.name = name.empty() ? "World" : name;
    w.seed = seed;
    w.created = w.lastPlayed = now();
    if (!write(w, error)) return false;
    out = std::move(w);
    return true;
}

std::vector<WorldInfo> WorldSaves::list() const {
    std::vector<WorldInfo> out;
    std::error_code ec;
    for (const auto& entry : fs::directory_iterator(m_root, ec)) {
        if (!entry.is_directory(ec)) continue;
        const std::string id = entry.path().filename().string();
        if (!isValidId(id) || !fs::exists(entry.path() / "world.json", ec)) continue;
        WorldInfo w;
        std::string error;
        if (read(id, w, error)) {
            out.push_back(std::move(w));
        } else {
            std::cerr << "[SAGE][Saves] Skipping world \"" << id << "\": " << error << "\n";
        }
    }
    std::sort(out.begin(), out.end(), [](const WorldInfo& a, const WorldInfo& b) {
        return a.lastPlayed != b.lastPlayed ? a.lastPlayed > b.lastPlayed : a.id < b.id;
    });
    return out;
}

bool WorldSaves::remove(const std::string& id, std::string& error) {
    if (!isValidId(id)) {
        error = "\"" + id + "\" is not a world id";
        return false;
    }
    const fs::path dir = folderOf(id);
    std::error_code ec;
    if (!fs::exists(dir / "world.json", ec)) {
        error = "no world \"" + id + "\"";
        return false;
    }
    fs::remove_all(dir, ec);
    if (ec) {
        error = "cannot delete " + dir.string() + ": " + ec.message();
        return false;
    }
    return true;
}

} // namespace sage
