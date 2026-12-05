#pragma once

#include "TextureSpec.h"

#include <string>

// GL texture upload and the one shared cache. Paths are resolved against the
// textures library (./textures, ../textures, then the source tree).

TextureLoadResult UploadLinearTexture(const std::string& path, TextureWrap wrap, TextureFilter filter);

const TextureManifest& TextureLibrary();
std::string ResolveAppTexture(const std::string& spec);

TextureLease AcquireCachedTexture(const std::string& path, TextureWrap wrap, TextureFilter filter);
void ReleaseCachedTexture(TextureLease& lease);

// Console hook. The line has no trailing newline. A null hook still prints to stderr.
void SetTextureWarningLog(void (*log)(const std::string& line));
void LogTextureLine(const std::string& line);
// The same key is printed once per process, so a missing file does not warn every frame.
void ReportTextureWarningOnce(const std::string& key, const std::string& line);
