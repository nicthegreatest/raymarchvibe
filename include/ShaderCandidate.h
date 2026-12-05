#pragma once

#include "ShaderStateIO.h"

#include <functional>
#include <string>
#include <vector>

// The mainImage search used everywhere else. A successful compile is what publishes it.
bool SourceUsesShadertoy(const std::string& source);
int PinCountForMode(bool shadertoy);
// Shadertoy mode is always 4. Standard mode covers the highest declared iChannel
// (iChannel2 → 3), at least 1 and at most 4. Channels outside 0..3 are ignored.
int PinCountForShader(bool shadertoy, const std::vector<int>& declaredChannels);

struct ShaderBundle {
    std::string source;
    bool shadertoyMode = false;
    int pinCount = 1;
    std::vector<int> inputIds;
    std::vector<ShaderControlState> controls;
    int programHandle = 0;

    bool operator==(const ShaderBundle& other) const;
};

enum class ControlValuePolicy {
    // Successful Apply, refresh, hot reload, and Reset. Tweaked values return to the source.
    SourceDefaults,
    // Duplicate and saved instance values, applied after the source has been parsed.
    CarryByNameAndType
};

struct CompileOutput {
    bool ok = false;
    int programHandle = 0;
    std::string log;
};

using ShaderCompileFn = std::function<CompileOutput(const std::string& source, bool shadertoyMode)>;
using ShaderReleaseFn = std::function<void(int programHandle)>;
using ShaderLocateFn = std::function<int(int programHandle, const std::string& name)>;

struct CandidateResult {
    bool committed = false;
    ShaderBundle live;
    std::string errorLog;
    std::string draftText;
    // Pins that a successful shrink must pass to the existing unlink path before the pin list shrinks.
    std::vector<int> pinsToDisconnect;
};

// On failure `live` is the bundle that was passed in. A program created for that attempt is released.
// The previous program is not released here; the caller releases it only after the commit sticks.
CandidateResult ApplyCandidate(const ShaderBundle& live,
                               const std::string& newText,
                               const ShaderCompileFn& compile,
                               ControlValuePolicy policy,
                               const ShaderReleaseFn& release,
                               const ShaderLocateFn& locate);

void AssignControlLocations(std::vector<ShaderControlState>& controls, int programHandle, const ShaderLocateFn& locate);

struct ShaderClonePlan {
    std::string appliedSource;
    ShaderOrigin origin;
    std::vector<ShaderControlState> values;
    bool copiesInputs = false;
    bool reusesId = false;
};

// Values are for a later apply, after the clone's own compile and parse. Locations are cleared.
ShaderClonePlan PlanShaderClone(const ShaderBundle& live, const ShaderOrigin& origin);
