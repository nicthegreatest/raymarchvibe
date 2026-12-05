#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

// Sampler state for a declared iChannel, a library pick, or an Image Loader.
// GL constants below match OpenGL 3.3. This header does not include GL.

enum class TextureWrap {
    Repeat = 0,
    Clamp = 1,
    Mirror = 2
};

enum class TextureFilter {
    Nearest = 0,
    Linear = 1,
    Mipmap = 2
};

constexpr int kGlRepeat = 0x2901;
constexpr int kGlClampToEdge = 0x812F;
constexpr int kGlMirroredRepeat = 0x8370;
constexpr int kGlNearest = 0x2600;
constexpr int kGlLinear = 0x2601;
constexpr int kGlLinearMipmapLinear = 0x2703;

int TextureWrapGl(TextureWrap wrap);
int TextureMinFilterGl(TextureFilter filter);
int TextureMagFilterGl(TextureFilter filter);
const char* TextureWrapName(TextureWrap wrap);
const char* TextureFilterName(TextureFilter filter);
TextureWrap TextureWrapFromName(const std::string& name);
TextureFilter TextureFilterFromName(const std::string& name);

struct SamplerDeclaration {
    int channel = 0;
    std::string defaultPath;
    TextureWrap wrap = TextureWrap::Repeat;
    TextureFilter filter = TextureFilter::Mipmap;
    std::string colorspace;
    bool hasComment = false;
    bool hasDefault = false;
    bool parseError = false;
};

// Standard-mode `uniform sampler2D iChannel0` .. `iChannel3` only.
// samplerCube, sampler3D, and any other name are ignored.
// A malformed JSON comment sets parseError and leaves no default. The channel still counts.
std::vector<SamplerDeclaration> ParseSamplerDeclarations(const std::string& source);

struct ManifestTexture {
    std::string id;
    std::string category;
    std::string file;
    std::string description;
    std::string colorspace;
    int width = 0;
    int height = 0;
    TextureWrap wrap = TextureWrap::Repeat;
    TextureFilter filter = TextureFilter::Mipmap;
};

struct TextureManifest {
    bool ok = false;
    std::string error;
    // First-seen order of 2D entries. Cube and volume entries are dropped.
    std::vector<std::string> categories;
    std::vector<ManifestTexture> entries;
};

TextureManifest ParseTextureManifest(const std::string& jsonText);

struct TextureOverrideSpec {
    int pin = -1;
    bool set = false;
    std::string texture;
    TextureWrap wrap = TextureWrap::Repeat;
    TextureFilter filter = TextureFilter::Mipmap;
};

// A missing or unusable document is an empty list. Pin is the iChannel index.
std::vector<TextureOverrideSpec> ParseTextureOverrideList(const std::string& jsonText);

// True when `spec` names a file (a dot in the last path segment). Library ids have none.
bool TexturePathHasExtension(const std::string& spec);

struct TexturePathRequest {
    std::string spec;
    // Manifest `file` for a library id. Empty when the id is not in the manifest.
    std::string manifestFile;
    std::vector<std::string> texturesRoots;
    std::string workingDirectory;
};

// Picks a concrete path. `exists` chooses among candidates. A missing file still
// returns the path that should be opened, so the caller can warn once and bind the dummy.
std::string ResolveTexturePath(const TexturePathRequest& request, const std::function<bool(const std::string&)>& exists);

struct TextureLoadResult {
    int id = 0;
    int width = 0;
    int height = 0;
    bool ok = false;
};

struct TextureLease {
    std::string path;
    int wrap = 0;
    int filter = 0;
    int id = 0;
    int width = 0;
    int height = 0;
    bool ok = false;
    bool held = false;
};

// Refcount table. Load and delete are injected so tests do not need GL.
// The same path with a different wrap or filter is a different entry.
class TextureCacheTable {
public:
    using LoadFn = std::function<TextureLoadResult(const std::string& path, int wrap, int filter)>;
    using DeleteFn = std::function<void(int id)>;

    TextureLease Acquire(const std::string& path, int wrap, int filter, const LoadFn& load);
    void Release(TextureLease& lease, const DeleteFn& destroy);

    int EntryCount() const { return static_cast<int>(m_entries.size()); }
    int RefCount(const std::string& path, int wrap, int filter) const;

private:
    struct Key {
        std::string path;
        int wrap = 0;
        int filter = 0;
        bool operator<(const Key& other) const;
    };
    struct Entry {
        int refs = 0;
        int id = 0;
        int width = 0;
        int height = 0;
        bool ok = false;
    };
    std::map<Key, Entry> m_entries;
};
