#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

// Revision-aware cache for transition fragment programs.
//
// The compiled key is (slug, content revision, GL context generation).
// Ensure reuses a successful program and does not compile. An edit is picked
// up only by Reload. A failed reload keeps the last good program when one
// exists. The blend that is already running keeps the program it started
// with; the next Begin sees the reloaded program.
//
// This unit does not call OpenGL. Callers pass program tokens in and delete
// the tokens this cache gives back. "cut" is never inserted.

struct TransitionCompiledKey {
    std::string slug;
    uint64_t revision = 0;
    uint64_t generation = 0;
};

struct TransitionCacheResult {
    bool compiled = false;
    bool installed = false;
    bool keptLastGood = false;
    bool failed = false;
    uint64_t token = 0;
    std::vector<uint64_t> release;
};

struct TransitionBeginLookup {
    bool cut = true;
    uint64_t token = 0;
};

class TransitionCache {
public:
    using CompileFn = std::function<uint64_t(const std::string& source, std::string& error)>;

    // FNV-1a 64 of the exact source text. The empty string is a defined revision.
    // A missing file is not empty text; callers record that with MarkLookupFailure.
    static uint64_t ContentRevision(const std::string& source);
    static bool IsSafeTypeName(const std::string& type);

    // Scan order: "cut", then any of the preferred stems that were provided,
    // then the remaining safe stems sorted. Unsafe names are dropped.
    static std::vector<std::string> DiscoverTypes(const std::vector<std::string>& stems);

    // True when `slug` is in the list DiscoverTypes just produced. A saved name
    // that is not offered is a cut. This does not remove a cached program.
    static bool IsOffered(const std::vector<std::string>& types, const std::string& slug);

    uint64_t Generation() const { return m_generation; }
    int EntryCount() const { return static_cast<int>(m_entries.size()); }
    int ProgramCount() const;
    bool HasFailure(const std::string& slug) const;

    // Begin path. Never compiles. Last good program at the current generation, or 0.
    uint64_t Ensure(const std::string& slug) const;
    bool IsCurrent(const std::string& slug, const std::string& source) const;
    bool TryKey(const std::string& slug, TransitionCompiledKey& out) const;
    TransitionBeginLookup BeginLookup(const std::string& slug) const;

    // Reads the supplied source. The same text at this generation is a hit and
    // does not call compile. Success replaces the slug's program. Failure keeps
    // the last good program when there is one and records the failure.
    // "cut", an empty slug, and an unsafe slug do not compile and do not insert.
    TransitionCacheResult Reload(const std::string& slug, const std::string& source, const CompileFn& compile);

    // The file was missing or unreadable. This is not ContentRevision("").
    // A last good program is kept. Nothing is compiled.
    TransitionCacheResult MarkLookupFailure(const std::string& slug);

    // Lets a later Begin retry a type that never compiled. Does not drop or
    // replace a successful program.
    void ClearFailureMarks();

    // The blend that is starting holds `token` until EndRun. A program already
    // held by the previous run is released when nothing else references it.
    // A mid-blend Begin passes the current cache token, so a Reload that already
    // swapped is what that new run uses.
    std::vector<uint64_t> StartRun(uint64_t token);
    std::vector<uint64_t> EndRun();
    uint64_t ActiveToken() const { return m_runActive ? m_runToken : 0; }
    bool RunActive() const { return m_runActive; }

    // Drops every token (cache and active run) without changing generation.
    // Shutdown uses this. The caller deletes the returned tokens.
    std::vector<uint64_t> Clear();

    // Clear, then advance the context generation. Programs from the old
    // generation are in the returned list and must not be used again.
    std::vector<uint64_t> BumpGeneration();

private:
    struct Entry {
        uint64_t token = 0;
        uint64_t revision = 0;
        uint64_t generation = 0;
        bool hasProgram = false;
        bool failed = false;
    };

    bool TokenReferenced(uint64_t token) const;
    std::vector<uint64_t> ReleaseUnreferenced(uint64_t token) const;
    std::vector<uint64_t> LiveTokens() const;

    uint64_t m_generation = 0;
    std::unordered_map<std::string, Entry> m_entries;
    uint64_t m_runToken = 0;
    bool m_runActive = false;
};
