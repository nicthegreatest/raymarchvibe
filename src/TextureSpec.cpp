#include "TextureSpec.h"

#include "ShaderPreprocess.h"

#include <cctype>
#include <nlohmann/json.hpp>

namespace {

bool IsIdent(unsigned char c) {
    return std::isalnum(c) != 0 || c == '_';
}

std::string Trim(const std::string& text) {
    size_t begin = 0;
    while (begin < text.size() && std::isspace(static_cast<unsigned char>(text[begin])) != 0)
        ++begin;
    size_t end = text.size();
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])) != 0)
        --end;
    return text.substr(begin, end - begin);
}

std::vector<std::string> SplitLines(const std::string& source) {
    std::vector<std::string> lines;
    std::string current;
    for (char c : source) {
        if (c == '\n') {
            if (!current.empty() && current.back() == '\r')
                current.pop_back();
            lines.push_back(std::move(current));
            current.clear();
            continue;
        }
        current.push_back(c);
    }
    if (!current.empty()) {
        if (current.back() == '\r')
            current.pop_back();
        lines.push_back(std::move(current));
    }
    return lines;
}

// Code before a real // comment, and the comment text after it.
// A // inside a block comment is not a line comment. Block state carries across lines.
void SplitCodeAndComment(const std::string& line, bool& inBlock, std::string& code, std::string& comment) {
    code.clear();
    comment.clear();
    for (size_t i = 0; i < line.size();) {
        if (inBlock) {
            if (i + 1 < line.size() && line[i] == '*' && line[i + 1] == '/') {
                inBlock = false;
                i += 2;
            } else {
                ++i;
            }
            continue;
        }
        if (i + 1 < line.size() && line[i] == '/' && line[i + 1] == '*') {
            inBlock = true;
            i += 2;
            continue;
        }
        if (i + 1 < line.size() && line[i] == '/' && line[i + 1] == '/') {
            comment = line.substr(i + 2);
            return;
        }
        code.push_back(line[i]);
        ++i;
    }
}

bool KeywordAt(const std::string& text, size_t pos, const char* keyword) {
    const size_t length = std::char_traits<char>::length(keyword);
    if (pos + length > text.size() || text.compare(pos, length, keyword) != 0)
        return false;
    if (pos > 0 && IsIdent(static_cast<unsigned char>(text[pos - 1])))
        return false;
    if (pos + length < text.size() && IsIdent(static_cast<unsigned char>(text[pos + length])))
        return false;
    return true;
}

size_t FindKeyword(const std::string& text, const char* keyword, size_t from) {
    for (size_t i = from; i < text.size(); ++i) {
        if (KeywordAt(text, i, keyword))
            return i;
    }
    return std::string::npos;
}

bool ChannelIndex(const std::string& name, int& channel) {
    if (name.size() != 9 || name.compare(0, 8, "iChannel") != 0)
        return false;
    if (name[8] < '0' || name[8] > '3')
        return false;
    channel = name[8] - '0';
    return true;
}

// `uniform <optional words> sampler2D iChannelN ;`
bool MatchSamplerCode(const std::string& code, int& channel) {
    const size_t uniformPos = FindKeyword(code, "uniform", 0);
    if (uniformPos == std::string::npos)
        return false;
    const size_t samplerPos = FindKeyword(code, "sampler2D", uniformPos + 7);
    if (samplerPos == std::string::npos)
        return false;
    size_t index = samplerPos + 9;
    while (index < code.size() && std::isspace(static_cast<unsigned char>(code[index])) != 0)
        ++index;
    if (index >= code.size() || !IsIdent(static_cast<unsigned char>(code[index])))
        return false;
    const size_t nameBegin = index;
    while (index < code.size() && IsIdent(static_cast<unsigned char>(code[index])))
        ++index;
    if (!ChannelIndex(code.substr(nameBegin, index - nameBegin), channel))
        return false;
    while (index < code.size() && std::isspace(static_cast<unsigned char>(code[index])) != 0)
        ++index;
    return index < code.size() && code[index] == ';';
}

std::string JsonObjectText(const std::string& comment) {
    const size_t start = comment.find('{');
    if (start == std::string::npos)
        return {};
    int depth = 0;
    bool inString = false;
    bool escape = false;
    for (size_t i = start; i < comment.size(); ++i) {
        const char c = comment[i];
        if (inString) {
            if (escape)
                escape = false;
            else if (c == '\\')
                escape = true;
            else if (c == '"')
                inString = false;
            continue;
        }
        if (c == '"') {
            inString = true;
            continue;
        }
        if (c == '{')
            ++depth;
        else if (c == '}') {
            --depth;
            if (depth == 0)
                return comment.substr(start, i - start + 1);
        }
    }
    return comment.substr(start);
}

std::string JsonString(const nlohmann::json& object, const char* key) {
    if (!object.contains(key) || !object[key].is_string())
        return {};
    return object[key].get<std::string>();
}

void ReadWrapFilter(const nlohmann::json& object, TextureWrap& wrap, TextureFilter& filter, std::string& colorspace) {
    const std::string wrapName = JsonString(object, "wrap");
    if (!wrapName.empty())
        wrap = TextureWrapFromName(wrapName);
    const std::string filterName = JsonString(object, "filter");
    if (!filterName.empty())
        filter = TextureFilterFromName(filterName);
    const std::string space = JsonString(object, "colorspace");
    if (!space.empty())
        colorspace = space;
}

void ApplyComment(SamplerDeclaration& decl, const std::string& comment) {
    const std::string trimmed = Trim(comment);
    if (trimmed.empty())
        return;
    decl.hasComment = true;
    if (trimmed.find('{') == std::string::npos)
        return;
    const std::string jsonText = JsonObjectText(trimmed);
    try {
        const nlohmann::json object = nlohmann::json::parse(jsonText);
        if (!object.is_object()) {
            decl.parseError = true;
            return;
        }
        // "texture" is an alias for "default". An explicit default wins when both are set.
        std::string path = JsonString(object, "default");
        if (path.empty())
            path = JsonString(object, "texture");
        decl.defaultPath = path;
        decl.hasDefault = !path.empty();
        ReadWrapFilter(object, decl.wrap, decl.filter, decl.colorspace);
    } catch (const nlohmann::json::exception&) {
        decl.parseError = true;
        decl.hasDefault = false;
        decl.defaultPath.clear();
    }
}

std::string JoinPath(const std::string& root, const std::string& relative) {
    if (root.empty())
        return relative;
    if (relative.empty())
        return root;
    if (root.back() == '/' || root.back() == '\\')
        return root + relative;
    return root + "/" + relative;
}

bool IsAbsolutePath(const std::string& path) {
    return !path.empty() && path[0] == '/';
}

bool IsLibraryCategory(const std::string& spec) {
    const size_t slash = spec.find('/');
    if (slash == std::string::npos)
        return false;
    const std::string head = spec.substr(0, slash);
    return head == "noise" || head == "patterns" || head == "materials" || head == "cubemaps" || head == "volumes";
}

} // namespace

int TextureWrapGl(TextureWrap wrap) {
    switch (wrap) {
    case TextureWrap::Clamp: return kGlClampToEdge;
    case TextureWrap::Mirror: return kGlMirroredRepeat;
    case TextureWrap::Repeat: break;
    }
    return kGlRepeat;
}

int TextureMinFilterGl(TextureFilter filter) {
    switch (filter) {
    case TextureFilter::Nearest: return kGlNearest;
    case TextureFilter::Linear: return kGlLinear;
    case TextureFilter::Mipmap: break;
    }
    return kGlLinearMipmapLinear;
}

int TextureMagFilterGl(TextureFilter filter) {
    if (filter == TextureFilter::Nearest)
        return kGlNearest;
    return kGlLinear;
}

const char* TextureWrapName(TextureWrap wrap) {
    switch (wrap) {
    case TextureWrap::Clamp: return "clamp";
    case TextureWrap::Mirror: return "mirror";
    case TextureWrap::Repeat: break;
    }
    return "repeat";
}

const char* TextureFilterName(TextureFilter filter) {
    switch (filter) {
    case TextureFilter::Nearest: return "nearest";
    case TextureFilter::Linear: return "linear";
    case TextureFilter::Mipmap: break;
    }
    return "mipmap";
}

TextureWrap TextureWrapFromName(const std::string& name) {
    if (name == "clamp")
        return TextureWrap::Clamp;
    if (name == "mirror")
        return TextureWrap::Mirror;
    return TextureWrap::Repeat;
}

TextureFilter TextureFilterFromName(const std::string& name) {
    if (name == "nearest")
        return TextureFilter::Nearest;
    if (name == "linear")
        return TextureFilter::Linear;
    return TextureFilter::Mipmap;
}

std::vector<SamplerDeclaration> ParseSamplerDeclarations(const std::string& source) {
    const std::vector<std::string> lines = SplitLines(source);
    const ClassifiedSource classified = ClassifyLines(source);
    const bool statesMatch = classified.lines.size() == lines.size();

    std::vector<SamplerDeclaration> decls;
    bool inBlock = false;
    for (size_t lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
        std::string code;
        std::string comment;
        SplitCodeAndComment(lines[lineIndex], inBlock, code, comment);
        if (statesMatch) {
            const ClassifiedLine& classifiedLine = classified.lines[lineIndex];
            if (classifiedLine.state == LineState::Inactive || classifiedLine.commentOnly)
                continue;
        }
        int channel = 0;
        if (!MatchSamplerCode(code, channel))
            continue;
        SamplerDeclaration decl;
        decl.channel = channel;
        ApplyComment(decl, comment);
        bool replaced = false;
        for (SamplerDeclaration& existing : decls) {
            if (existing.channel != channel)
                continue;
            existing = decl;
            replaced = true;
            break;
        }
        if (!replaced)
            decls.push_back(decl);
    }
    return decls;
}

TextureManifest ParseTextureManifest(const std::string& jsonText) {
    TextureManifest manifest;
    try {
        const nlohmann::json root = nlohmann::json::parse(jsonText);
        if (!root.is_object() || !root.contains("textures") || !root["textures"].is_array()) {
            manifest.error = "Texture manifest has no textures array.";
            return manifest;
        }
        for (const nlohmann::json& item : root["textures"]) {
            if (!item.is_object())
                continue;
            if (JsonString(item, "kind") != "2d")
                continue;
            const std::string id = JsonString(item, "id");
            if (id.empty())
                continue;
            ManifestTexture entry;
            entry.id = id;
            entry.category = JsonString(item, "category");
            entry.file = JsonString(item, "file");
            if (entry.file.empty())
                entry.file = id + ".png";
            entry.description = JsonString(item, "description");
            entry.colorspace = JsonString(item, "colorspace");
            if (item.contains("width") && item["width"].is_number_integer())
                entry.width = item["width"].get<int>();
            if (item.contains("height") && item["height"].is_number_integer())
                entry.height = item["height"].get<int>();
            ReadWrapFilter(item, entry.wrap, entry.filter, entry.colorspace);
            if (item.contains("sampler_hint") && item["sampler_hint"].is_object())
                ReadWrapFilter(item["sampler_hint"], entry.wrap, entry.filter, entry.colorspace);
            bool seenCategory = entry.category.empty();
            for (const std::string& category : manifest.categories) {
                if (category == entry.category)
                    seenCategory = true;
            }
            if (!seenCategory)
                manifest.categories.push_back(entry.category);
            manifest.entries.push_back(std::move(entry));
        }
        manifest.ok = true;
    } catch (const nlohmann::json::exception& exception) {
        manifest = TextureManifest{};
        manifest.error = exception.what();
    }
    return manifest;
}

std::vector<TextureOverrideSpec> ParseTextureOverrideList(const std::string& jsonText) {
    std::vector<TextureOverrideSpec> overrides;
    if (Trim(jsonText).empty())
        return overrides;
    try {
        const nlohmann::json root = nlohmann::json::parse(jsonText);
        if (!root.is_array())
            return overrides;
        for (const nlohmann::json& item : root) {
            if (!item.is_object() || !item.contains("pin") || !item["pin"].is_number_integer())
                continue;
            const int pin = item["pin"].get<int>();
            if (pin < 0 || pin > 3)
                continue;
            const std::string texture = JsonString(item, "texture");
            if (texture.empty())
                continue;
            TextureOverrideSpec spec;
            spec.pin = pin;
            spec.set = true;
            spec.texture = texture;
            spec.wrap = TextureWrapFromName(JsonString(item, "wrap"));
            spec.filter = TextureFilterFromName(JsonString(item, "filter"));
            overrides.push_back(std::move(spec));
        }
    } catch (const nlohmann::json::exception&) {
        return {};
    }
    return overrides;
}

bool TexturePathHasExtension(const std::string& spec) {
    const size_t slash = spec.find_last_of("/\\");
    const size_t dot = spec.find_last_of('.');
    if (dot == std::string::npos)
        return false;
    if (slash != std::string::npos && dot < slash)
        return false;
    if (dot + 1 >= spec.size())
        return false;
    if (dot == 0 || (slash != std::string::npos && dot == slash + 1))
        return false;
    return true;
}

std::string ResolveTexturePath(const TexturePathRequest& request, const std::function<bool(const std::string&)>& exists) {
    const std::string& spec = request.spec;
    if (spec.empty())
        return {};
    if (IsAbsolutePath(spec))
        return spec;

    const bool hasExtension = TexturePathHasExtension(spec);
    // A library id has no extension. The manifest file wins; otherwise `<id>.png`.
    const std::string relative = !hasExtension
        ? (request.manifestFile.empty() ? spec + ".png" : request.manifestFile)
        : spec;

    std::vector<std::string> candidates;
    if (!hasExtension) {
        if (request.texturesRoots.empty())
            candidates.push_back(JoinPath(request.workingDirectory, relative));
        for (const std::string& root : request.texturesRoots)
            candidates.push_back(JoinPath(root, relative));
    } else if (IsLibraryCategory(spec)) {
        // `noise/rgba_256.png` lives under the textures root. The working dir is the fallback.
        for (const std::string& root : request.texturesRoots)
            candidates.push_back(JoinPath(root, spec));
        candidates.push_back(JoinPath(request.workingDirectory, spec));
    } else {
        // `shaders/foo.png` is project-relative. A textures-root hit still wins if it is the one that exists.
        candidates.push_back(JoinPath(request.workingDirectory, spec));
        for (const std::string& root : request.texturesRoots)
            candidates.push_back(JoinPath(root, spec));
    }

    if (exists) {
        for (const std::string& candidate : candidates) {
            if (exists(candidate))
                return candidate;
        }
    }
    if (!candidates.empty())
        return candidates.front();
    return JoinPath(request.workingDirectory, spec);
}

bool TextureCacheTable::Key::operator<(const Key& other) const {
    if (path != other.path)
        return path < other.path;
    if (wrap != other.wrap)
        return wrap < other.wrap;
    return filter < other.filter;
}

TextureLease TextureCacheTable::Acquire(const std::string& path, int wrap, int filter, const LoadFn& load) {
    TextureLease lease;
    lease.path = path;
    lease.wrap = wrap;
    lease.filter = filter;
    if (path.empty())
        return lease;

    Key key;
    key.path = path;
    key.wrap = wrap;
    key.filter = filter;
    const auto found = m_entries.find(key);
    if (found != m_entries.end()) {
        ++found->second.refs;
        lease.id = found->second.id;
        lease.width = found->second.width;
        lease.height = found->second.height;
        lease.ok = found->second.ok;
        lease.held = true;
        return lease;
    }

    TextureLoadResult loaded;
    if (load)
        loaded = load(path, wrap, filter);
    // A failed load is not stored. The next acquire tries the file again, so a
    // texture that appears later is picked up, and a miss does not stick forever.
    if (!loaded.ok || loaded.id == 0)
        return lease;

    Entry entry;
    entry.refs = 1;
    entry.id = loaded.id;
    entry.width = loaded.width;
    entry.height = loaded.height;
    entry.ok = true;
    lease.id = entry.id;
    lease.width = entry.width;
    lease.height = entry.height;
    lease.ok = true;
    lease.held = true;
    m_entries.emplace(key, entry);
    return lease;
}

void TextureCacheTable::Release(TextureLease& lease, const DeleteFn& destroy) {
    if (!lease.held) {
        lease = TextureLease{};
        return;
    }
    Key key;
    key.path = lease.path;
    key.wrap = lease.wrap;
    key.filter = lease.filter;
    lease = TextureLease{};
    const auto found = m_entries.find(key);
    if (found == m_entries.end())
        return;
    if (found->second.refs > 0)
        --found->second.refs;
    if (found->second.refs > 0)
        return;
    const int storedId = found->second.id;
    m_entries.erase(found);
    if (storedId != 0 && destroy)
        destroy(storedId);
}

int TextureCacheTable::RefCount(const std::string& path, int wrap, int filter) const {
    Key key;
    key.path = path;
    key.wrap = wrap;
    key.filter = filter;
    const auto found = m_entries.find(key);
    if (found == m_entries.end())
        return 0;
    return found->second.refs;
}
