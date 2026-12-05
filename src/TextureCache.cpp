#include "TextureCache.h"

#include "stb_image.h"

#include <glad/glad.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <unordered_set>

#ifndef RAYMARCHVIBE_SOURCE_DIR
#define RAYMARCHVIBE_SOURCE_DIR ""
#endif

namespace {

void (*g_textureLog)(const std::string&) = nullptr;
std::unordered_set<std::string> g_warnedTextureKeys;

std::string FindTexturesRoot() {
    namespace fs = std::filesystem;
    const auto directory = [](const fs::path& path) {
        std::error_code ec;
        return fs::is_directory(path, ec);
    };
    const auto canonical = [](const fs::path& path) {
        std::error_code ec;
        const fs::path canon = fs::weakly_canonical(path, ec);
        return ec ? path.string() : canon.string();
    };

    if (directory("textures"))
        return canonical("textures");
    if (directory("../textures"))
        return canonical("../textures");
    const fs::path sourceRoot = fs::path(RAYMARCHVIBE_SOURCE_DIR) / "textures";
    if (std::string(RAYMARCHVIBE_SOURCE_DIR).size() > 0 && directory(sourceRoot))
        return sourceRoot.string();
    return "textures";
}

std::string CanonicalTexturePath(const std::string& path) {
    std::error_code ec;
    const std::filesystem::path canon = std::filesystem::weakly_canonical(path, ec);
    if (!ec && !canon.empty())
        return canon.string();
    return path;
}

class GlTextureCache {
public:
    static GlTextureCache& Instance() {
        static GlTextureCache cache;
        return cache;
    }

    TextureLease Acquire(const std::string& path, TextureWrap wrap, TextureFilter filter) {
        const std::string key = CanonicalTexturePath(path);
        return m_table.Acquire(key, static_cast<int>(wrap), static_cast<int>(filter),
            [](const std::string& loadPath, int wrapValue, int filterValue) {
                return UploadLinearTexture(loadPath, static_cast<TextureWrap>(wrapValue), static_cast<TextureFilter>(filterValue));
            });
    }

    void Release(TextureLease& lease) {
        m_table.Release(lease, [](int id) {
            if (id == 0)
                return;
            GLuint texture = static_cast<GLuint>(id);
            glDeleteTextures(1, &texture);
        });
    }

private:
    TextureCacheTable m_table;
};

} // namespace

void SetTextureWarningLog(void (*log)(const std::string&)) {
    g_textureLog = log;
}

void LogTextureLine(const std::string& line) {
    std::cerr << line << '\n';
    if (g_textureLog != nullptr)
        g_textureLog(line);
}

void ReportTextureWarningOnce(const std::string& key, const std::string& line) {
    if (!g_warnedTextureKeys.insert(key).second)
        return;
    LogTextureLine(line);
}

TextureLoadResult UploadLinearTexture(const std::string& path, TextureWrap wrap, TextureFilter filter) {
    TextureLoadResult result;
    if (path.empty())
        return result;

    stbi_set_flip_vertically_on_load(true);
    int width = 0;
    int height = 0;
    int channels = 0;
    unsigned char* data = stbi_load(path.c_str(), &width, &height, &channels, 4);
    if (data == nullptr || width <= 0 || height <= 0) {
        stbi_image_free(data);
        return result;
    }
    (void)channels;

    GLuint texture = 0;
    glGenTextures(1, &texture);
    if (texture == 0) {
        stbi_image_free(data);
        return result;
    }

    glBindTexture(GL_TEXTURE_2D, texture);
    // Plain linear GL_RGBA8. stb expands 1/2/3-channel files to RGBA so a shader
    // can read .r. No GL_SRGB* internal format: shaders decode albedo themselves.
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    stbi_image_free(data);

    const GLint wrapGl = static_cast<GLint>(TextureWrapGl(wrap));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrapGl);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrapGl);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, static_cast<GLint>(TextureMinFilterGl(filter)));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, static_cast<GLint>(TextureMagFilterGl(filter)));
    if (filter == TextureFilter::Mipmap)
        glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);

    result.id = static_cast<int>(texture);
    result.width = width;
    result.height = height;
    result.ok = true;
    return result;
}

const TextureManifest& TextureLibrary() {
    static TextureManifest cached;
    static bool loaded = false;
    if (loaded)
        return cached;
    loaded = true;

    const std::string path = FindTexturesRoot() + "/manifest.json";
    std::ifstream input(path);
    if (!input) {
        cached.ok = false;
        cached.error = "textures/manifest.json not found";
        return cached;
    }
    std::stringstream buffer;
    buffer << input.rdbuf();
    cached = ParseTextureManifest(buffer.str());
    if (!cached.ok) {
        if (!cached.error.empty())
            LogTextureLine(cached.error);
        cached.error = "textures/manifest.json not found";
    }
    return cached;
}

std::string ResolveAppTexture(const std::string& spec) {
    std::string manifestFile;
    if (!TexturePathHasExtension(spec)) {
        const TextureManifest& manifest = TextureLibrary();
        for (const ManifestTexture& entry : manifest.entries) {
            if (entry.id == spec) {
                manifestFile = entry.file;
                break;
            }
        }
    }

    TexturePathRequest request;
    request.spec = spec;
    request.manifestFile = manifestFile;
    const std::string root = FindTexturesRoot();
    if (!root.empty())
        request.texturesRoots.push_back(root);
    std::error_code cwdError;
    request.workingDirectory = std::filesystem::current_path(cwdError).string();
    return ResolveTexturePath(request, [](const std::string& path) {
        std::error_code existsError;
        return std::filesystem::is_regular_file(path, existsError);
    });
}

TextureLease AcquireCachedTexture(const std::string& path, TextureWrap wrap, TextureFilter filter) {
    return GlTextureCache::Instance().Acquire(path, wrap, filter);
}

void ReleaseCachedTexture(TextureLease& lease) {
    GlTextureCache::Instance().Release(lease);
}
