#include "check.h"

#include "ShaderCandidate.h"
#include "TextureSpec.h"

#include <string>
#include <vector>

namespace {

const char* kTemplate =
    "uniform sampler2D iChannel0;   // {\"widget\":\"texture\",\"default\":\"noise/rgba_256\",\"filter\":\"linear\",\"wrap\":\"repeat\",\"colorspace\":\"linear\"}\n"
    "uniform sampler2D iChannel1;   // {\"widget\":\"texture\",\"default\":\"materials/rock_tiles_512\",\"filter\":\"mipmap\",\"wrap\":\"repeat\",\"colorspace\":\"srgb\"}\n"
    "uniform sampler2D iChannel2;   // {\"widget\":\"texture\",\"default\":\"noise/blue_128\",\"filter\":\"nearest\",\"wrap\":\"repeat\",\"colorspace\":\"linear\"}\n";

// Copied from textures/manifest.json, the noise/rgba_256 entry.
const char* kUniformExample =
    "uniform sampler2D u_rgba; // {\"widget\":\"texture\",\"default\":\"noise/rgba_256\",\"filter\":\"linear\",\"wrap\":\"repeat\",\"colorspace\":\"linear\"}";

const char* kSameJsonOnChannel =
    "uniform sampler2D iChannel0; // {\"widget\":\"texture\",\"default\":\"noise/rgba_256\",\"filter\":\"linear\",\"wrap\":\"repeat\",\"colorspace\":\"linear\"}";

const SamplerDeclaration* FindChannel(const std::vector<SamplerDeclaration>& decls, int channel) {
    for (const SamplerDeclaration& decl : decls) {
        if (decl.channel == channel)
            return &decl;
    }
    return nullptr;
}

void ParseTemplateLines() {
    const std::vector<SamplerDeclaration> decls = ParseSamplerDeclarations(kTemplate);
    CHECK(decls.size() == 3);

    const SamplerDeclaration* channel0 = FindChannel(decls, 0);
    const SamplerDeclaration* channel1 = FindChannel(decls, 1);
    const SamplerDeclaration* channel2 = FindChannel(decls, 2);
    CHECK(channel0 != nullptr);
    CHECK(channel1 != nullptr);
    CHECK(channel2 != nullptr);
    CHECK(channel0->hasComment);
    CHECK(channel0->hasDefault);
    CHECK(!channel0->parseError);
    CHECK(channel0->defaultPath == "noise/rgba_256");
    CHECK(channel0->filter == TextureFilter::Linear);
    CHECK(channel0->wrap == TextureWrap::Repeat);
    CHECK(channel0->colorspace == "linear");
    CHECK(channel1->defaultPath == "materials/rock_tiles_512");
    CHECK(channel1->filter == TextureFilter::Mipmap);
    CHECK(channel1->colorspace == "srgb");
    CHECK(channel2->defaultPath == "noise/blue_128");
    CHECK(channel2->filter == TextureFilter::Nearest);
}

void ParseEdges() {
    const std::vector<SamplerDeclaration> bare = ParseSamplerDeclarations("uniform sampler2D iChannel2;\n");
    CHECK(bare.size() == 1);
    CHECK(bare[0].channel == 2);
    CHECK(!bare[0].hasComment);
    CHECK(!bare[0].hasDefault);
    CHECK(!bare[0].parseError);
    CHECK(bare[0].wrap == TextureWrap::Repeat);
    CHECK(bare[0].filter == TextureFilter::Mipmap);

    const std::vector<SamplerDeclaration> broken = ParseSamplerDeclarations(
        "uniform sampler2D iChannel1; // {not json\n");
    CHECK(broken.size() == 1);
    CHECK(broken[0].channel == 1);
    CHECK(broken[0].parseError);
    CHECK(!broken[0].hasDefault);

    const std::vector<SamplerDeclaration> alias = ParseSamplerDeclarations(
        "uniform sampler2D iChannel0; // {\"texture\":\"noise/blue_128\",\"wrap\":\"clamp\",\"filter\":\"nearest\",\"colorspace\":\"srgb\"}\n");
    CHECK(alias.size() == 1);
    CHECK(alias[0].defaultPath == "noise/blue_128");
    CHECK(alias[0].wrap == TextureWrap::Clamp);
    CHECK(alias[0].filter == TextureFilter::Nearest);
    CHECK(alias[0].colorspace == "srgb");
    CHECK(!alias[0].parseError);

    const std::vector<SamplerDeclaration> unknownWrap = ParseSamplerDeclarations(
        "uniform sampler2D iChannel0; // {\"default\":\"noise/rgba_256\",\"wrap\":\"potato\",\"filter\":\"linear\"}\n");
    CHECK(unknownWrap.size() == 1);
    CHECK(unknownWrap[0].wrap == TextureWrap::Repeat);
    CHECK(unknownWrap[0].filter == TextureFilter::Linear);
    CHECK(unknownWrap[0].defaultPath == "noise/rgba_256");

    const std::vector<SamplerDeclaration> ignored = ParseSamplerDeclarations(
        "uniform samplerCube iChannel0; // {\"default\":\"cubemaps/sunset_gradient\"}\n"
        "uniform sampler3D iChannel1;\n"
        "uniform sampler2D u_rgba; // {\"default\":\"noise/rgba_256\"}\n"
        "uniform sampler2D iChannel10;\n");
    CHECK(ignored.empty());

    const std::vector<SamplerDeclaration> hidden = ParseSamplerDeclarations(
        "#if 0\n"
        "uniform sampler2D iChannel3; // {\"default\":\"noise/blue_128\"}\n"
        "#endif\n"
        "uniform sampler2D iChannel0;\n");
    CHECK(hidden.size() == 1);
    CHECK(hidden[0].channel == 0);

    const std::vector<SamplerDeclaration> lastWins = ParseSamplerDeclarations(
        "uniform sampler2D iChannel0; // {\"default\":\"noise/gray_64\"}\n"
        "uniform sampler2D iChannel0; // {\"default\":\"noise/rgba_256\",\"filter\":\"nearest\"}\n");
    CHECK(lastWins.size() == 1);
    CHECK(lastWins[0].defaultPath == "noise/rgba_256");
    CHECK(lastWins[0].filter == TextureFilter::Nearest);
}

void ParseUniformExample() {
    const std::vector<SamplerDeclaration> named = ParseSamplerDeclarations(kUniformExample);
    CHECK(named.empty());

    const std::vector<SamplerDeclaration> channel = ParseSamplerDeclarations(kSameJsonOnChannel);
    CHECK(channel.size() == 1);
    CHECK(channel[0].channel == 0);
    CHECK(channel[0].hasDefault);
    CHECK(channel[0].defaultPath == "noise/rgba_256");
    CHECK(channel[0].filter == TextureFilter::Linear);
    CHECK(channel[0].wrap == TextureWrap::Repeat);
    CHECK(channel[0].colorspace == "linear");
}

void ManifestRoundTrip() {
    const char* json =
        "{"
        "\"textures\":["
        "{\"id\":\"noise/rgba_256\",\"kind\":\"2d\",\"category\":\"noise\",\"file\":\"noise/rgba_256.png\","
        "\"width\":256,\"height\":256,\"description\":\"rgba noise\","
        "\"sampler_hint\":{\"default\":\"noise/rgba_256\",\"filter\":\"linear\",\"wrap\":\"repeat\",\"colorspace\":\"linear\"}},"
        "{\"id\":\"materials/rock_tiles_512\",\"kind\":\"2d\",\"category\":\"materials\",\"file\":\"materials/rock_tiles_512.png\","
        "\"width\":512,\"height\":512,"
        "\"sampler_hint\":{\"filter\":\"mipmap\",\"wrap\":\"repeat\",\"colorspace\":\"srgb\"}},"
        "{\"id\":\"cubemaps/neon_city_night\",\"kind\":\"cube\",\"category\":\"cubemaps\"},"
        "{\"id\":\"volumes/noise3d_gray_32\",\"kind\":\"volume\",\"category\":\"volumes\"}"
        "]}";
    const TextureManifest manifest = ParseTextureManifest(json);
    CHECK(manifest.ok);
    CHECK(manifest.error.empty());
    CHECK(manifest.entries.size() == 2);
    CHECK(manifest.categories.size() == 2);
    CHECK(manifest.categories[0] == "noise");
    CHECK(manifest.categories[1] == "materials");
    CHECK(manifest.entries[0].id == "noise/rgba_256");
    CHECK(manifest.entries[0].file == "noise/rgba_256.png");
    CHECK(manifest.entries[0].category == "noise");
    CHECK(manifest.entries[0].width == 256);
    CHECK(manifest.entries[0].height == 256);
    CHECK(manifest.entries[0].description == "rgba noise");
    CHECK(manifest.entries[0].wrap == TextureWrap::Repeat);
    CHECK(manifest.entries[0].filter == TextureFilter::Linear);
    CHECK(manifest.entries[0].colorspace == "linear");
    CHECK(manifest.entries[1].id == "materials/rock_tiles_512");
    CHECK(manifest.entries[1].filter == TextureFilter::Mipmap);
    CHECK(manifest.entries[1].colorspace == "srgb");

    const TextureManifest broken = ParseTextureManifest("{");
    CHECK(!broken.ok);
    CHECK(broken.entries.empty());
    CHECK(!broken.error.empty());
}

void WrapFilterNames() {
    CHECK(TextureWrapFromName("repeat") == TextureWrap::Repeat);
    CHECK(TextureWrapFromName("clamp") == TextureWrap::Clamp);
    CHECK(TextureWrapFromName("mirror") == TextureWrap::Mirror);
    CHECK(TextureWrapFromName("potato") == TextureWrap::Repeat);
    CHECK(TextureFilterFromName("nearest") == TextureFilter::Nearest);
    CHECK(TextureFilterFromName("linear") == TextureFilter::Linear);
    CHECK(TextureFilterFromName("mipmap") == TextureFilter::Mipmap);
    CHECK(TextureFilterFromName("nope") == TextureFilter::Mipmap);
    CHECK(std::string(TextureWrapName(TextureWrapFromName("clamp"))) == "clamp");
    CHECK(std::string(TextureFilterName(TextureFilterFromName("nearest"))) == "nearest");
    CHECK(TextureWrapGl(TextureWrap::Repeat) != TextureWrapGl(TextureWrap::Clamp));
    CHECK(TextureWrapGl(TextureWrap::Clamp) != TextureWrapGl(TextureWrap::Mirror));
    CHECK(TextureMinFilterGl(TextureFilter::Nearest) != TextureMinFilterGl(TextureFilter::Linear));
    CHECK(TextureMinFilterGl(TextureFilter::Mipmap) != TextureMinFilterGl(TextureFilter::Linear));
    CHECK(TextureMagFilterGl(TextureFilter::Mipmap) == TextureMagFilterGl(TextureFilter::Linear));
    CHECK(TextureMagFilterGl(TextureFilter::Nearest) != TextureMagFilterGl(TextureFilter::Linear));
}

void PinCounts() {
    CHECK(PinCountForShader(true, {}) == 4);
    CHECK(PinCountForShader(true, {2}) == 4);
    CHECK(PinCountForShader(false, {}) == 1);
    CHECK(PinCountForShader(false, {0}) == 1);
    CHECK(PinCountForShader(false, {2}) == 3);
    CHECK(PinCountForShader(false, {0, 2}) == 3);
    CHECK(PinCountForShader(false, {3}) == 4);
    CHECK(PinCountForShader(false, {9, -1}) == 1);
    CHECK(PinCountForMode(true) == 4);
    CHECK(PinCountForMode(false) == 1);
}

CompileOutput OkProgram(const std::string&, bool) {
    CompileOutput output;
    output.ok = true;
    output.programHandle = 3;
    return output;
}

void ReleaseNothing(int) {}

int LocateNothing(int, const std::string&) { return -1; }

void PinCountKeepsExistingLinks() {
    ShaderBundle live;
    live.source = "void mainImage(out vec4 c, in vec2 f) {}\n";
    live.shadertoyMode = true;
    live.pinCount = 4;
    live.inputIds = {10, 20, 30, 40};
    live.programHandle = 1;

    const std::string channel2 = "uniform sampler2D iChannel2;\nvoid main() {}\n";
    const CandidateResult shrunk = ApplyCandidate(live, channel2, OkProgram, ControlValuePolicy::SourceDefaults, ReleaseNothing, LocateNothing);
    CHECK(shrunk.committed);
    CHECK(!shrunk.live.shadertoyMode);
    CHECK(shrunk.live.pinCount == 3);
    CHECK(shrunk.pinsToDisconnect.size() == 1);
    CHECK(shrunk.pinsToDisconnect[0] == 3);
    CHECK(shrunk.live.inputIds.size() == 3);
    CHECK(shrunk.live.inputIds[0] == 10);
    CHECK(shrunk.live.inputIds[1] == 20);
    CHECK(shrunk.live.inputIds[2] == 30);

    const std::string none = "void main() {}\n";
    const CandidateResult onePin = ApplyCandidate(live, none, OkProgram, ControlValuePolicy::SourceDefaults, ReleaseNothing, LocateNothing);
    CHECK(onePin.committed);
    CHECK(onePin.live.pinCount == 1);
    CHECK(onePin.live.inputIds.size() == 1);
    CHECK(onePin.live.inputIds[0] == 10);
    CHECK(onePin.pinsToDisconnect.size() == 3);

    const std::string toy = "void mainImage(out vec4 c, in vec2 f) {}\nuniform sampler2D iChannel0;\n";
    ShaderBundle standard = live;
    standard.shadertoyMode = false;
    standard.pinCount = 1;
    standard.inputIds = {10};
    const CandidateResult shadertoy = ApplyCandidate(standard, toy, OkProgram, ControlValuePolicy::SourceDefaults, ReleaseNothing, LocateNothing);
    CHECK(shadertoy.committed);
    CHECK(shadertoy.live.shadertoyMode);
    CHECK(shadertoy.live.pinCount == 4);
    CHECK(shadertoy.pinsToDisconnect.empty());
    CHECK(shadertoy.live.inputIds[0] == 10);

    const std::string brokenComment = "uniform sampler2D iChannel0; // {not json\nvoid main() {}\n";
    const CandidateResult stillCompiles = ApplyCandidate(standard, brokenComment, OkProgram, ControlValuePolicy::SourceDefaults, ReleaseNothing, LocateNothing);
    CHECK(stillCompiles.committed);
    CHECK(stillCompiles.live.pinCount == 1);
}

void ResolvePaths() {
    const auto exists = [](const std::string& path) {
        return path == "/repo/textures/noise/rgba_256.png"
            || path == "/repo/shaders/foo.png"
            || path == "/abs/pic.png";
    };

    TexturePathRequest request;
    request.texturesRoots = {"/repo/textures"};
    request.workingDirectory = "/repo";

    request.spec = "noise/rgba_256";
    request.manifestFile = "noise/rgba_256.png";
    CHECK(ResolveTexturePath(request, exists) == "/repo/textures/noise/rgba_256.png");

    request.manifestFile.clear();
    CHECK(ResolveTexturePath(request, exists) == "/repo/textures/noise/rgba_256.png");

    request.spec = "shaders/foo.png";
    CHECK(ResolveTexturePath(request, exists) == "/repo/shaders/foo.png");

    request.spec = "/abs/pic.png";
    CHECK(ResolveTexturePath(request, exists) == "/abs/pic.png");

    request.spec = "/missing/file.png";
    CHECK(ResolveTexturePath(request, exists) == "/missing/file.png");

    request.spec = "noise/missing.png";
    CHECK(ResolveTexturePath(request, exists) == "/repo/textures/noise/missing.png");

    request.spec = "shaders/missing.png";
    CHECK(ResolveTexturePath(request, exists) == "/repo/shaders/missing.png");

    request.texturesRoots = {"/absent", "/repo/textures"};
    request.spec = "noise/rgba_256";
    request.manifestFile = "noise/rgba_256.png";
    CHECK(ResolveTexturePath(request, exists) == "/repo/textures/noise/rgba_256.png");
}

void CacheRefcount() {
    int loads = 0;
    int deleted = -1;
    const auto load = [&loads](const std::string&, int, int) {
        ++loads;
        TextureLoadResult result;
        result.ok = true;
        result.id = loads;
        result.width = 8;
        result.height = 8;
        return result;
    };
    const auto destroy = [&deleted](int id) { deleted = id; };

    TextureCacheTable table;
    TextureLease first = table.Acquire("/tex/a.png", 0, 2, load);
    TextureLease second = table.Acquire("/tex/a.png", 0, 2, load);
    CHECK(loads == 1);
    CHECK(first.held);
    CHECK(second.held);
    CHECK(first.ok);
    CHECK(first.id == second.id);
    CHECK(first.id == 1);
    CHECK(first.width == 8);
    CHECK(table.EntryCount() == 1);
    CHECK(table.RefCount("/tex/a.png", 0, 2) == 2);

    table.Release(first, destroy);
    CHECK(deleted == -1);
    CHECK(!first.held);
    CHECK(first.id == 0);
    CHECK(table.RefCount("/tex/a.png", 0, 2) == 1);

    table.Release(second, destroy);
    CHECK(deleted == 1);
    CHECK(table.EntryCount() == 0);
    CHECK(table.RefCount("/tex/a.png", 0, 2) == 0);

    deleted = -1;
    TextureLease nearest = table.Acquire("/tex/a.png", 0, 0, load);
    CHECK(loads == 2);
    CHECK(nearest.id == 2);
    CHECK(nearest.id != 1);
    CHECK(table.EntryCount() == 1);
    table.Release(nearest, destroy);
    CHECK(deleted == 2);
    CHECK(table.EntryCount() == 0);
}

void CacheFailedLoadIsNotKept() {
    int loads = 0;
    int deletes = 0;
    const auto load = [&loads](const std::string&, int, int) {
        ++loads;
        return TextureLoadResult{};
    };
    const auto destroy = [&deletes](int) { ++deletes; };

    TextureCacheTable table;
    TextureLease first = table.Acquire("/missing.png", 0, 2, load);
    TextureLease second = table.Acquire("/missing.png", 0, 2, load);
    CHECK(loads == 2);
    CHECK(!first.held);
    CHECK(!first.ok);
    CHECK(first.id == 0);
    CHECK(!second.held);
    table.Release(first, destroy);
    table.Release(second, destroy);
    CHECK(deletes == 0);
    CHECK(table.EntryCount() == 0);
}

void OverrideList() {
    const char* json = "[{\"pin\":1,\"texture\":\"noise/blue_128\",\"wrap\":\"repeat\",\"filter\":\"nearest\"}]";
    const std::vector<TextureOverrideSpec> list = ParseTextureOverrideList(json);
    CHECK(list.size() == 1);
    CHECK(list[0].pin == 1);
    CHECK(list[0].set);
    CHECK(list[0].texture == "noise/blue_128");
    CHECK(list[0].wrap == TextureWrap::Repeat);
    CHECK(list[0].filter == TextureFilter::Nearest);
    CHECK(ParseTextureOverrideList("").empty());
    CHECK(ParseTextureOverrideList("null").empty());
    CHECK(ParseTextureOverrideList("[{\"pin\":9,\"texture\":\"noise/blue_128\"}]").empty());
}

} // namespace

void TestTextures() {
    ParseTemplateLines();
    ParseEdges();
    ParseUniformExample();
    ManifestRoundTrip();
    WrapFilterNames();
    PinCounts();
    PinCountKeepsExistingLinks();
    ResolvePaths();
    CacheRefcount();
    CacheFailedLoadIsNotKept();
    OverrideList();
}
