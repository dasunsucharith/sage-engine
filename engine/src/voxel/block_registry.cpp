#include "sage/voxel/block_registry.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>

namespace sage {

namespace fs = std::filesystem;

BlockRegistry::BlockRegistry() {
    BlockType air;
    air.name = "air";
    air.id = kAirBlock;
    air.solid = false;
    air.opaque = false;
    air.bevel = 0.0f;
    m_types.push_back(air);
    m_byName["air"] = kAirBlock;
    m_opaque.push_back(false);
    m_solid.push_back(false);
}

BlockId BlockRegistry::idOf(const std::string& name) const {
    const auto it = m_byName.find(name);
    return it == m_byName.end() ? kAirBlock : it->second;
}

std::uint16_t BlockRegistry::layerFor(const std::string& textureName) {
    const auto it = m_layerByName.find(textureName);
    if (it != m_layerByName.end()) return it->second;
    const auto layer = static_cast<std::uint16_t>(m_textureNames.size());
    m_textureNames.push_back(textureName);
    m_layerByName[textureName] = layer;
    return layer;
}

bool BlockRegistry::loadJson(const std::string& jsonText, const std::string& sourceName, std::string& error) {
    const nlohmann::json root = nlohmann::json::parse(jsonText, nullptr, false);
    if (root.is_discarded()) {
        error = sourceName + ": not valid JSON";
        return false;
    }
    if (!root.contains("blocks") || !root["blocks"].is_array()) {
        error = sourceName + ": expected an object with a \"blocks\" array";
        return false;
    }
    std::size_t index = 0;
    for (const auto& b : root["blocks"]) {
        const std::string where = sourceName + ": blocks[" + std::to_string(index++) + "]";
        if (!b.is_object() || !b.contains("name") || !b["name"].is_string()) {
            error = where + ": every block needs a \"name\" string";
            return false;
        }
        BlockType t;
        t.name = b["name"].get<std::string>();
        if (t.name.empty() || m_byName.count(t.name)) {
            error = where + ": block name '" + t.name + "' is empty or already used";
            return false;
        }
        if (m_types.size() >= 65535) {
            error = where + ": too many block types (limit 65535)";
            return false;
        }
        const auto readNumber = [&](const char* key, float& out, float lo, float hi) -> bool {
            if (!b.contains(key)) return true;
            if (!b[key].is_number()) {
                error = where + "." + key + ": expected a number";
                return false;
            }
            out = std::clamp(b[key].get<float>(), lo, hi);
            return true;
        };
        const auto readBool = [&](const char* key, bool& out) -> bool {
            if (!b.contains(key)) return true;
            if (!b[key].is_boolean()) {
                error = where + "." + key + ": expected true or false";
                return false;
            }
            out = b[key].get<bool>();
            return true;
        };
        if (!readNumber("bevel", t.bevel, 0.0f, 1.0f) || !readNumber("roughness", t.roughness, 0.04f, 1.0f) ||
            !readNumber("emissive", t.emissive, 0.0f, 1.0f) || !readNumber("hardness", t.hardness, 0.0f, 1000.0f) ||
            !readBool("solid", t.solid) || !readBool("opaque", t.opaque)) {
            return false;
        }

        if (b.contains("sound")) {
            if (!b["sound"].is_string() || b["sound"].get<std::string>().empty()) {
                error = where + ".sound: expected a sound group name such as \"grass\", \"stone\" or \"wood\"";
                return false;
            }
            t.sound = b["sound"].get<std::string>();
        }

        // Textures: "texture": "name" for all faces, or "textures": {top, bottom, side, or per face}.
        std::string all = t.name;
        if (b.contains("texture")) {
            if (!b["texture"].is_string()) {
                error = where + ".texture: expected a texture name string";
                return false;
            }
            all = b["texture"].get<std::string>();
        }
        std::array<std::string, 6> faces;
        faces.fill(all);
        if (b.contains("textures")) {
            const auto& tex = b["textures"];
            if (!tex.is_object()) {
                error = where + ".textures: expected an object like {\"top\": ..., \"side\": ..., \"bottom\": ...}";
                return false;
            }
            const auto take = [&](const char* key, std::initializer_list<Face> targets) -> bool {
                if (!tex.contains(key)) return true;
                if (!tex[key].is_string()) {
                    error = where + ".textures." + key + ": expected a texture name string";
                    return false;
                }
                for (Face f : targets) faces[static_cast<int>(f)] = tex[key].get<std::string>();
                return true;
            };
            if (!take("all", {Face::PosX, Face::NegX, Face::PosY, Face::NegY, Face::PosZ, Face::NegZ}) ||
                !take("side", {Face::PosX, Face::NegX, Face::PosZ, Face::NegZ}) ||
                !take("top", {Face::PosY}) || !take("bottom", {Face::NegY}) ||
                !take("east", {Face::PosX}) || !take("west", {Face::NegX}) ||
                !take("south", {Face::PosZ}) || !take("north", {Face::NegZ})) {
                return false;
            }
        }
        for (int f = 0; f < 6; ++f) t.faceLayers[static_cast<std::size_t>(f)] = layerFor(faces[static_cast<std::size_t>(f)]);

        t.id = static_cast<BlockId>(m_types.size());
        m_byName[t.name] = t.id;
        m_opaque.push_back(t.opaque);
        m_solid.push_back(t.solid);
        m_types.push_back(std::move(t));
    }
    return true;
}

bool BlockRegistry::loadFile(const fs::path& file, std::string& error) {
    std::ifstream in(file, std::ios::binary);
    if (!in.is_open()) {
        error = file.string() + ": cannot open file";
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return loadJson(ss.str(), file.string(), error);
}

bool BlockRegistry::loadDirectory(const fs::path& dir, std::string& error) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) {
        error = dir.string() + ": block folder not found";
        return false;
    }
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".json") files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    if (files.empty()) {
        error = dir.string() + ": no *.json block files in this folder";
        return false;
    }
    for (const fs::path& f : files) {
        if (!loadFile(f, error)) return false;
    }
    return true;
}

} // namespace sage
