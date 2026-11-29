#include "renderer/gl_shaders.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

namespace sage {

namespace fs = std::filesystem;

bool ShaderLibrary::findShaderDirectory(const fs::path& projectRoot) {
    const fs::path candidates[] = {
        projectRoot / "engine" / "shaders",
        fs::path("engine") / "shaders",
        fs::path("..") / "engine" / "shaders",
    };
    std::error_code ec;
    for (const fs::path& c : candidates) {
        if (!c.empty() && fs::exists(c / "lit.frag", ec)) {
            m_dir = fs::weakly_canonical(c, ec);
            std::cout << "[SAGE][Shader] Loading shaders from " << m_dir.string() << " (hot reload on save)\n";
            return true;
        }
    }
    std::cerr << "[SAGE][Shader] Shader folder not found. Looked for lit.frag in:\n";
    for (const fs::path& c : candidates) {
        std::cerr << "    " << fs::absolute(c, ec).string() << "\n";
    }
    std::cerr << "  Run sage.exe from the project folder (the one containing engine/shaders).\n";
    return false;
}

bool ShaderLibrary::readSource(const std::string& file, std::string& out) {
    const fs::path path = m_dir / file;
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        std::cerr << "[SAGE][Shader] Cannot open " << path.string() << "\n";
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    std::error_code ec;
    m_fileTimes[file] = fs::last_write_time(path, ec);
    return true;
}

bool ShaderLibrary::loadExpanded(const std::string& file, std::string& out, std::vector<std::string>& files, int depth) {
    if (depth > 8) {
        std::cerr << "[SAGE][Shader] #include nesting too deep (cycle?) at " << file << "\n";
        return false;
    }
    std::string text;
    if (!readSource(file, text)) return false;
    const int sourceIndex = static_cast<int>(files.size());
    files.push_back(file);

    std::istringstream lines(text);
    std::string line;
    int lineNo = 0;
    while (std::getline(lines, line)) {
        ++lineNo;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t first = line.find_first_not_of(" \t");
        if (first != std::string::npos && line.compare(first, 8, "#include") == 0) {
            const std::size_t q0 = line.find('"', first);
            const std::size_t q1 = (q0 == std::string::npos) ? q0 : line.find('"', q0 + 1);
            if (q1 == std::string::npos) {
                std::cerr << "[SAGE][Shader] " << (m_dir / file).string() << ":" << lineNo
                          << ": expected #include \"file.glsl\"\n";
                return false;
            }
            const std::string inc = line.substr(q0 + 1, q1 - q0 - 1);
            if (std::find(files.begin(), files.end(), inc) == files.end()) { // Include each file once
                const int incIndex = static_cast<int>(files.size());
                out += "#line 1 " + std::to_string(incIndex) + "\n";
                if (!loadExpanded(inc, out, files, depth + 1)) {
                    std::cerr << "  (included from " << (m_dir / file).string() << ":" << lineNo << ")\n";
                    return false;
                }
            }
            out += "#line " + std::to_string(lineNo + 1) + " " + std::to_string(sourceIndex) + "\n";
            continue;
        }
        out += line;
        out += '\n';
    }
    return true;
}

GLuint ShaderLibrary::compile(GLenum type, const std::string& source, const std::string& file,
                              const std::vector<std::string>& files) {
    const GLuint shader = gl::createShader(type);
    const char* src = source.c_str();
    gl::shaderSource(shader, 1, &src, nullptr);
    gl::compileShader(shader);

    GLint success = 0;
    gl::getShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        GLint logLength = 0;
        gl::getShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
        std::vector<char> infoLog(static_cast<std::size_t>(logLength > 1 ? logLength : 1));
        gl::getShaderInfoLog(shader, static_cast<GLsizei>(infoLog.size()), nullptr, infoLog.data());
        std::cerr << "[SAGE][Shader] Compile error in " << (m_dir / file).string() << ":\n" << infoLog.data();
        if (files.size() > 1) {
            std::cerr << "  Error locations are \"source(line)\". Sources:";
            for (std::size_t i = 0; i < files.size(); ++i) std::cerr << "  " << i << " = " << files[i];
            std::cerr << "\n";
        } else {
            std::cerr << "  (line numbers refer to this file)\n";
        }
        gl::deleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint ShaderLibrary::buildProgram(const char* label, const char* vertFile, const char* fragFile) {
    std::string vertSrc;
    std::string fragSrc;
    std::vector<std::string> vertFiles;
    std::vector<std::string> fragFiles;
    if (!loadExpanded(vertFile, vertSrc, vertFiles, 0) || !loadExpanded(fragFile, fragSrc, fragFiles, 0)) {
        return 0;
    }
    const GLuint vs = compile(GL_VERTEX_SHADER, vertSrc, vertFile, vertFiles);
    const GLuint fs = compile(GL_FRAGMENT_SHADER, fragSrc, fragFile, fragFiles);
    if (!vs || !fs) {
        if (vs) gl::deleteShader(vs);
        if (fs) gl::deleteShader(fs);
        return 0;
    }

    const GLuint program = gl::createProgram();
    gl::attachShader(program, vs);
    gl::attachShader(program, fs);
    gl::linkProgram(program);
    gl::deleteShader(vs);
    gl::deleteShader(fs);

    GLint linked = 0;
    gl::getProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        GLint logLength = 0;
        gl::getProgramiv(program, GL_INFO_LOG_LENGTH, &logLength);
        std::vector<char> infoLog(static_cast<std::size_t>(logLength > 1 ? logLength : 1));
        gl::getProgramInfoLog(program, static_cast<GLsizei>(infoLog.size()), nullptr, infoLog.data());
        std::cerr << "[SAGE][Shader] Link error in program " << label << " (" << vertFile << " + " << fragFile
                  << "):\n" << infoLog.data() << "\n";
        gl::deleteProgram(program);
        return 0;
    }
    return program;
}

bool ShaderLibrary::pollForChanges(std::string& changedFile) {
    bool changed = false;
    std::error_code ec;
    for (auto& [file, time] : m_fileTimes) {
        const auto now = fs::last_write_time(m_dir / file, ec);
        if (!ec && now != time) {
            if (!changed) changedFile = file;
            time = now; // Re-arm: a failed rebuild won't retrigger until the next save
            changed = true;
        }
    }
    return changed;
}

} // namespace sage
