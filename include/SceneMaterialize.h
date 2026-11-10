#pragma once

#include "SceneDocument.h"

#include <memory>
#include <string>
#include <vector>

class Effect;

// Builds a candidate effect list. The caller swaps it into the live scene only after this returns
// true. On failure `out` is empty and the previous scene is still the caller's to keep.
bool BuildSceneEffects(const SceneDocument& document, int width, int height, std::vector<std::unique_ptr<Effect>>& out, std::string& error);
