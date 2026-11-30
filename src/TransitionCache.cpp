#include "TransitionCache.h"

#include <algorithm>
#include <cctype>

uint64_t TransitionCache::ContentRevision(const std::string& source) {
    // FNV-1a 64. Same width as the shader source revision, kept in this unit
    // so transition reloads do not depend on the shader preprocessor.
    uint64_t hash = 14695981039346656037ull;
    for (unsigned char character : source) {
        hash ^= character;
        hash *= 1099511628211ull;
    }
    return hash;
}

bool TransitionCache::IsSafeTypeName(const std::string& type) {
    if (type.empty()) return false;
    for (unsigned char character : type) {
        if (!(std::isalnum(character) || character == '_' || character == '-')) return false;
    }
    return true;
}

std::vector<std::string> TransitionCache::DiscoverTypes(const std::vector<std::string>& stems) {
    std::vector<std::string> found;
    found.reserve(stems.size());
    for (const std::string& stem : stems) {
        if (stem == "cut" || !IsSafeTypeName(stem)) continue;
        if (std::find(found.begin(), found.end(), stem) != found.end()) continue;
        found.push_back(stem);
    }

    std::vector<std::string> types;
    types.reserve(found.size() + 1);
    types.emplace_back("cut");
    const std::string preferred[] = {"crossfade", "fade_through_black", "luma_dissolve", "zoom_blur"};
    for (const std::string& name : preferred) {
        const auto it = std::find(found.begin(), found.end(), name);
        if (it == found.end()) continue;
        types.push_back(*it);
        found.erase(it);
    }
    std::sort(found.begin(), found.end());
    types.insert(types.end(), found.begin(), found.end());
    return types;
}

bool TransitionCache::IsOffered(const std::vector<std::string>& types, const std::string& slug) {
    return std::find(types.begin(), types.end(), slug) != types.end();
}

int TransitionCache::ProgramCount() const {
    int count = 0;
    for (const auto& item : m_entries) {
        const Entry& entry = item.second;
        if (entry.hasProgram && entry.token != 0 && entry.generation == m_generation)
            ++count;
    }
    return count;
}

bool TransitionCache::HasFailure(const std::string& slug) const {
    const auto it = m_entries.find(slug);
    return it != m_entries.end() && it->second.failed;
}

uint64_t TransitionCache::Ensure(const std::string& slug) const {
    if (slug == "cut" || !IsSafeTypeName(slug)) return 0;
    const auto it = m_entries.find(slug);
    if (it == m_entries.end()) return 0;
    const Entry& entry = it->second;
    if (!entry.hasProgram || entry.token == 0) return 0;
    if (entry.generation != m_generation) return 0;
    return entry.token;
}

bool TransitionCache::TryKey(const std::string& slug, TransitionCompiledKey& out) const {
    const auto it = m_entries.find(slug);
    if (it == m_entries.end()) return false;
    const Entry& entry = it->second;
    if (!entry.hasProgram || entry.token == 0) return false;
    if (entry.generation != m_generation) return false;
    out.slug = slug;
    out.revision = entry.revision;
    out.generation = entry.generation;
    return true;
}

bool TransitionCache::IsCurrent(const std::string& slug, const std::string& source) const {
    TransitionCompiledKey key;
    if (!TryKey(slug, key)) return false;
    return key.revision == ContentRevision(source) && key.generation == m_generation;
}

TransitionBeginLookup TransitionCache::BeginLookup(const std::string& slug) const {
    TransitionBeginLookup result;
    result.token = Ensure(slug);
    result.cut = result.token == 0;
    return result;
}

TransitionCacheResult TransitionCache::Reload(const std::string& slug, const std::string& source, const CompileFn& compile) {
    TransitionCacheResult result;
    if (slug == "cut" || !IsSafeTypeName(slug))
        return result;

    const uint64_t revision = ContentRevision(source);
    uint64_t previous = 0;
    bool haveLastGood = false;
    const auto it = m_entries.find(slug);
    if (it != m_entries.end() && it->second.hasProgram && it->second.token != 0 && it->second.generation == m_generation) {
        previous = it->second.token;
        haveLastGood = true;
        if (it->second.revision == revision) {
            // The installed program is already this text. Do not compile again.
            it->second.failed = false;
            result.token = previous;
            return result;
        }
    }

    result.compiled = true;
    std::string error;
    const uint64_t token = compile ? compile(source, error) : 0;
    if (token == 0) {
        result.failed = true;
        if (haveLastGood) {
            m_entries[slug].failed = true;
            result.keptLastGood = true;
            result.token = previous;
            return result;
        }
        Entry failed;
        failed.failed = true;
        m_entries[slug] = failed;
        return result;
    }

    Entry entry;
    entry.token = token;
    entry.revision = revision;
    entry.generation = m_generation;
    entry.hasProgram = true;
    entry.failed = false;
    m_entries[slug] = entry;
    result.installed = true;
    result.token = token;
    if (haveLastGood && previous != token)
        result.release = ReleaseUnreferenced(previous);
    return result;
}

TransitionCacheResult TransitionCache::MarkLookupFailure(const std::string& slug) {
    TransitionCacheResult result;
    result.failed = true;
    if (slug == "cut" || !IsSafeTypeName(slug))
        return result;

    const auto it = m_entries.find(slug);
    if (it != m_entries.end() && it->second.hasProgram && it->second.token != 0 && it->second.generation == m_generation) {
        it->second.failed = true;
        result.keptLastGood = true;
        result.token = it->second.token;
        return result;
    }

    Entry failed;
    failed.failed = true;
    m_entries[slug] = failed;
    return result;
}

void TransitionCache::ClearFailureMarks() {
    for (auto it = m_entries.begin(); it != m_entries.end(); ) {
        it->second.failed = false;
        if (!it->second.hasProgram)
            it = m_entries.erase(it);
        else
            ++it;
    }
}

std::vector<uint64_t> TransitionCache::StartRun(uint64_t token) {
    const uint64_t previous = m_runActive ? m_runToken : 0;
    m_runToken = token;
    m_runActive = token != 0;
    if (previous == 0 || previous == token)
        return {};
    return ReleaseUnreferenced(previous);
}

std::vector<uint64_t> TransitionCache::EndRun() {
    if (!m_runActive)
        return {};
    const uint64_t previous = m_runToken;
    m_runActive = false;
    m_runToken = 0;
    return ReleaseUnreferenced(previous);
}

std::vector<uint64_t> TransitionCache::Clear() {
    const std::vector<uint64_t> released = LiveTokens();
    m_entries.clear();
    m_runActive = false;
    m_runToken = 0;
    return released;
}

std::vector<uint64_t> TransitionCache::BumpGeneration() {
    std::vector<uint64_t> released = Clear();
    ++m_generation;
    return released;
}

bool TransitionCache::TokenReferenced(uint64_t token) const {
    if (token == 0) return false;
    if (m_runActive && m_runToken == token) return true;
    for (const auto& item : m_entries) {
        const Entry& entry = item.second;
        if (entry.hasProgram && entry.token == token && entry.generation == m_generation)
            return true;
    }
    return false;
}

std::vector<uint64_t> TransitionCache::ReleaseUnreferenced(uint64_t token) const {
    if (token == 0 || TokenReferenced(token))
        return {};
    return {token};
}

std::vector<uint64_t> TransitionCache::LiveTokens() const {
    std::vector<uint64_t> tokens;
    auto add = [&tokens](uint64_t token) {
        if (token == 0) return;
        if (std::find(tokens.begin(), tokens.end(), token) != tokens.end()) return;
        tokens.push_back(token);
    };
    for (const auto& item : m_entries) {
        if (item.second.hasProgram)
            add(item.second.token);
    }
    if (m_runActive)
        add(m_runToken);
    return tokens;
}
