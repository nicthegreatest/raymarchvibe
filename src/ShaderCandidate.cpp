#include "ShaderCandidate.h"

#include "TextureSpec.h"

bool SourceUsesShadertoy(const std::string& source) {
    return source.find("mainImage") != std::string::npos;
}

int PinCountForMode(bool shadertoy) {
    return shadertoy ? 4 : 1;
}

int PinCountForShader(bool shadertoy, const std::vector<int>& declaredChannels) {
    if (shadertoy)
        return 4;
    int highest = -1;
    for (int channel : declaredChannels) {
        if (channel < 0 || channel > 3)
            continue;
        if (channel > highest)
            highest = channel;
    }
    if (highest < 0)
        return 1;
    return highest + 1;
}

bool ShaderBundle::operator==(const ShaderBundle& other) const {
    return source == other.source && shadertoyMode == other.shadertoyMode && pinCount == other.pinCount
        && inputIds == other.inputIds && controls == other.controls && programHandle == other.programHandle;
}

void AssignControlLocations(std::vector<ShaderControlState>& controls, int programHandle, const ShaderLocateFn& locate) {
    if (!locate)
        return;
    for (ShaderControlState& control : controls)
        control.location = locate(programHandle, control.name);
}

CandidateResult ApplyCandidate(const ShaderBundle& live,
                               const std::string& newText,
                               const ShaderCompileFn& compile,
                               ControlValuePolicy policy,
                               const ShaderReleaseFn& release,
                               const ShaderLocateFn& locate) {
    CandidateResult result;
    result.live = live;
    result.draftText = newText;
    result.committed = false;

    const bool mode = SourceUsesShadertoy(newText);
    const CompileOutput compiled = compile ? compile(newText, mode) : CompileOutput{};
    if (!compiled.ok) {
        if (compiled.programHandle != 0 && release)
            release(compiled.programHandle);
        result.errorLog = compiled.log.empty() ? "Shader compile failed." : compiled.log;
        return result;
    }

    const ControlParse parsed = ParseUniformControls(newText);
    if (!parsed.ok) {
        if (compiled.programHandle != 0 && release)
            release(compiled.programHandle);
        result.errorLog = parsed.error.empty() ? "Shader control metadata failed." : parsed.error;
        return result;
    }

    std::vector<int> declaredChannels;
    if (!mode) {
        for (const SamplerDeclaration& decl : ParseSamplerDeclarations(newText))
            declaredChannels.push_back(decl.channel);
    }

    ShaderBundle next;
    next.source = newText;
    next.shadertoyMode = mode;
    next.pinCount = PinCountForShader(mode, declaredChannels);
    next.programHandle = compiled.programHandle;
    next.inputIds = live.inputIds;
    const int oldCount = live.pinCount;
    if (oldCount > next.pinCount) {
        for (int pin = next.pinCount; pin < oldCount; ++pin)
            result.pinsToDisconnect.push_back(pin);
    }
    next.inputIds.resize(static_cast<size_t>(next.pinCount), -1);
    if (policy == ControlValuePolicy::CarryByNameAndType)
        next.controls = CarryControlValues(parsed.controls, live.controls);
    else
        next.controls = parsed.controls;
    AssignControlLocations(next.controls, next.programHandle, locate);

    result.live = std::move(next);
    result.committed = true;
    return result;
}

ShaderClonePlan PlanShaderClone(const ShaderBundle& live, const ShaderOrigin& origin) {
    ShaderClonePlan plan;
    plan.appliedSource = live.source;
    plan.origin = origin;
    plan.copiesInputs = false;
    plan.reusesId = false;
    plan.values = live.controls;
    for (ShaderControlState& control : plan.values)
        control.location = -1;
    return plan;
}
