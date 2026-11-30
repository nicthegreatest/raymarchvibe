#include "check.h"

#include "TransitionCache.h"

#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

const char* kTextA = "void A() {}";
const char* kTextB = "void B() {}";

// Literal copy of TransitionRenderer::EnsureProgram before this phase:
//   if (m_programs.count(type) != 0 && m_programs[type] != 0) return true;
// The production renderer is not in this binary (it links OpenGL). This copy
// is the before-fix witness for that type-only reuse rule.
struct OldTypeOnlyCache {
    std::unordered_map<std::string, uint64_t> programs;
    int compiles = 0;
    uint64_t next = 1;

    uint64_t Ensure(const std::string& type, const std::string& source) {
        (void)source;
        if (programs.count(type) != 0 && programs[type] != 0)
            return programs[type];
        ++compiles;
        const uint64_t token = next++;
        programs[type] = token;
        return token;
    }
};

struct FakePrograms {
    uint64_t next = 1;
    std::set<uint64_t> live;
    int compiles = 0;
    bool fail = false;

    uint64_t compile(const std::string& source, std::string& error) {
        ++compiles;
        // The cache is not a GLSL parser. Junk is a failed compile only when
        // this stand-in says so.
        if (fail || source.find("BAD") != std::string::npos) {
            error = "compile failed";
            return 0;
        }
        error.clear();
        const uint64_t token = next++;
        live.insert(token);
        return token;
    }

    void destroy(const std::vector<uint64_t>& tokens) {
        for (uint64_t token : tokens)
            CHECK(live.erase(token) == 1);
    }

    int count() const { return static_cast<int>(live.size()); }
};

struct Fixture {
    TransitionCache cache;
    FakePrograms programs;

    Fixture() {
        programs.destroy(cache.BumpGeneration());
        CHECK(cache.Generation() == 1);
    }

    ~Fixture() {
        programs.destroy(cache.Clear());
        CHECK(programs.count() == 0);
    }

    TransitionCache::CompileFn compiler() {
        return [this](const std::string& source, std::string& error) {
            return programs.compile(source, error);
        };
    }
};

bool SameList(const std::vector<std::string>& got, const std::vector<std::string>& expected) {
    return got == expected;
}

void TestOldTypeOnlyRule() {
    const std::string textA = kTextA;
    const std::string textB = kTextB;
    CHECK(TransitionCache::ContentRevision(textA) != TransitionCache::ContentRevision(textB));

    OldTypeOnlyCache old;
    const uint64_t p1 = old.Ensure("crossfade", textA);
    CHECK(p1 != 0);
    CHECK(old.compiles == 1);
    const uint64_t again = old.Ensure("crossfade", textB);
    CHECK(again == p1);
    CHECK(old.compiles == 1);
    CHECK(old.programs.size() == 1);
    CHECK(old.programs.count("crossfade") == 1);
}

void TestContentRevision() {
    CHECK(TransitionCache::ContentRevision("") == TransitionCache::ContentRevision(""));
    CHECK(TransitionCache::ContentRevision("") == 14695981039346656037ull);
    CHECK(TransitionCache::ContentRevision(kTextA) == TransitionCache::ContentRevision(kTextA));
    CHECK(TransitionCache::ContentRevision(kTextA) != TransitionCache::ContentRevision(kTextB));
    CHECK(TransitionCache::ContentRevision("ab") != TransitionCache::ContentRevision("ba"));
    CHECK(TransitionCache::ContentRevision("") != TransitionCache::ContentRevision(kTextA));
}

void TestC1StaleSuccessfulCache() {
    // The before-fix witness is TestOldTypeOnlyRule, above. It still returns P1
    // after the text changes. This cache does that on Ensure, then Reload installs B.
    Fixture fix;
    auto first = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    CHECK(first.installed);
    CHECK(first.compiled);
    const uint64_t p1 = first.token;
    CHECK(p1 != 0);
    const int compiles = fix.programs.compiles;

    // Ensure is the Begin path: the file changed, and nothing recompiles.
    CHECK(fix.cache.Ensure("crossfade") == p1);
    CHECK(!fix.cache.BeginLookup("crossfade").cut);
    CHECK(fix.cache.BeginLookup("crossfade").token == p1);
    CHECK(fix.programs.compiles == compiles);
    CHECK(fix.cache.IsCurrent("crossfade", kTextA));
    CHECK(!fix.cache.IsCurrent("crossfade", kTextB));
    CHECK(fix.programs.count() == 1);

    auto reloaded = fix.cache.Reload("crossfade", kTextB, fix.compiler());
    CHECK(reloaded.compiled);
    CHECK(reloaded.installed);
    CHECK(!reloaded.keptLastGood);
    const uint64_t p2 = reloaded.token;
    CHECK(p2 != 0);
    CHECK(p2 != p1);
    CHECK(reloaded.release.size() == 1);
    CHECK(reloaded.release[0] == p1);
    fix.programs.destroy(reloaded.release);

    TransitionCompiledKey key;
    CHECK(fix.cache.TryKey("crossfade", key));
    CHECK(key.slug == "crossfade");
    CHECK(key.revision == TransitionCache::ContentRevision(kTextB));
    CHECK(key.generation == fix.cache.Generation());
    CHECK(key.generation == 1);
    CHECK(fix.cache.Ensure("crossfade") == p2);
    CHECK(fix.cache.BeginLookup("crossfade").token == p2);
    CHECK(fix.cache.IsCurrent("crossfade", kTextB));
    CHECK(!fix.cache.IsCurrent("crossfade", kTextA));
    CHECK(fix.programs.count() == 1);
    CHECK(!fix.cache.HasFailure("crossfade"));
}

void TestC2InvalidReplacementKeepsLastGood() {
    Fixture fix;
    auto first = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    const uint64_t p1 = first.token;
    CHECK(p1 != 0);
    CHECK(fix.programs.count() == 1);

    fix.programs.fail = true;
    const int compiles = fix.programs.compiles;
    auto bad = fix.cache.Reload("crossfade", "void BAD() {}", fix.compiler());
    CHECK(bad.compiled);
    CHECK(bad.failed);
    CHECK(bad.keptLastGood);
    CHECK(bad.token == p1);
    CHECK(bad.release.empty());
    CHECK(fix.programs.compiles == compiles + 1);
    CHECK(fix.programs.count() == 1);
    CHECK(fix.cache.HasFailure("crossfade"));
    CHECK(fix.cache.ProgramCount() == 1);
    CHECK(!fix.cache.BeginLookup("crossfade").cut);
    CHECK(fix.cache.BeginLookup("crossfade").token == p1);
    CHECK(fix.cache.Ensure("crossfade") == p1);
    CHECK(fix.cache.IsCurrent("crossfade", kTextA));
    CHECK(!fix.cache.IsCurrent("crossfade", "void BAD() {}"));

    fix.programs.fail = false;
    auto recovered = fix.cache.Reload("crossfade", kTextB, fix.compiler());
    CHECK(recovered.installed);
    CHECK(recovered.compiled);
    CHECK(!recovered.keptLastGood);
    CHECK(!recovered.failed);
    CHECK(recovered.token != p1);
    CHECK(recovered.release.size() == 1);
    CHECK(recovered.release[0] == p1);
    fix.programs.destroy(recovered.release);
    CHECK(!fix.cache.HasFailure("crossfade"));
    CHECK(fix.cache.Ensure("crossfade") == recovered.token);
    CHECK(fix.cache.BeginLookup("crossfade").token == recovered.token);
    CHECK(fix.cache.IsCurrent("crossfade", kTextB));
    TransitionCompiledKey key;
    CHECK(fix.cache.TryKey("crossfade", key));
    CHECK(key.revision == TransitionCache::ContentRevision(kTextB));
    CHECK(key.generation == 1);
    CHECK(fix.programs.count() == 1);
}

void TestC3UnknownUnsafeAndCut() {
    Fixture fix;
    const int compiles = fix.programs.compiles;
    CHECK(fix.cache.EntryCount() == 0);

    CHECK(fix.cache.BeginLookup("missing").cut);
    CHECK(fix.cache.BeginLookup("missing").token == 0);
    CHECK(fix.cache.BeginLookup("").cut);
    CHECK(fix.cache.BeginLookup("foo/bar").cut);
    CHECK(fix.cache.BeginLookup("foo bar").cut);
    CHECK(fix.cache.BeginLookup("cut").cut);
    CHECK(fix.cache.Ensure("cut") == 0);
    CHECK(fix.cache.Ensure("") == 0);
    CHECK(fix.cache.Ensure("foo/bar") == 0);
    CHECK(fix.cache.Ensure("missing") == 0);

    auto cut = fix.cache.Reload("cut", kTextA, fix.compiler());
    CHECK(!cut.compiled);
    CHECK(!cut.installed);
    CHECK(cut.token == 0);
    auto empty = fix.cache.Reload("", kTextA, fix.compiler());
    CHECK(!empty.compiled);
    CHECK(empty.token == 0);
    auto slash = fix.cache.Reload("foo/bar", kTextA, fix.compiler());
    CHECK(!slash.compiled);
    auto space = fix.cache.Reload("name with space", kTextA, fix.compiler());
    CHECK(!space.compiled);

    auto missedSlash = fix.cache.MarkLookupFailure("foo/bar");
    CHECK(missedSlash.failed);
    CHECK(!missedSlash.compiled);
    CHECK(fix.cache.MarkLookupFailure("cut").token == 0);
    CHECK(fix.cache.MarkLookupFailure("").token == 0);

    CHECK(fix.programs.compiles == compiles);
    CHECK(fix.cache.EntryCount() == 0);
    CHECK(fix.cache.ProgramCount() == 0);
    CHECK(!fix.cache.HasFailure("cut"));
    CHECK(!fix.cache.HasFailure("foo/bar"));

    CHECK(!TransitionCache::IsSafeTypeName(""));
    CHECK(!TransitionCache::IsSafeTypeName("foo/bar"));
    CHECK(!TransitionCache::IsSafeTypeName("foo bar"));
    CHECK(!TransitionCache::IsSafeTypeName("foo.bar"));
    CHECK(!TransitionCache::IsSafeTypeName("foo\nbar"));
    CHECK(TransitionCache::IsSafeTypeName("cut"));
    CHECK(TransitionCache::IsSafeTypeName("wipe-2"));
    CHECK(TransitionCache::IsSafeTypeName("fade_through_black"));
}

void TestC4ActiveRunKeepsItsProgram() {
    Fixture fix;
    auto first = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    const uint64_t p1 = first.token;
    CHECK(fix.cache.StartRun(p1).empty());
    CHECK(fix.cache.RunActive());
    CHECK(fix.cache.ActiveToken() == p1);

    auto reloaded = fix.cache.Reload("crossfade", kTextB, fix.compiler());
    const uint64_t p2 = reloaded.token;
    CHECK(reloaded.installed);
    CHECK(reloaded.release.empty());
    CHECK(p2 != p1);
    CHECK(fix.cache.ActiveToken() == p1);
    CHECK(fix.cache.RunActive());
    CHECK(fix.cache.Ensure("crossfade") == p2);
    CHECK(fix.cache.BeginLookup("crossfade").token == p2);
    CHECK(fix.programs.count() == 2);
    CHECK(fix.cache.IsCurrent("crossfade", kTextB));
    CHECK(!fix.cache.IsCurrent("crossfade", kTextA));

    auto ended = fix.cache.EndRun();
    CHECK(ended.size() == 1);
    CHECK(ended[0] == p1);
    fix.programs.destroy(ended);
    CHECK(!fix.cache.RunActive());
    CHECK(fix.cache.ActiveToken() == 0);
    CHECK(fix.programs.count() == 1);
    CHECK(fix.cache.BeginLookup("crossfade").token == p2);

    // The next run uses the reloaded program. Finishing it keeps that program,
    // because the cache still holds it for the blend after this one.
    CHECK(fix.cache.StartRun(p2).empty());
    CHECK(fix.cache.ActiveToken() == p2);
    auto finished = fix.cache.EndRun();
    CHECK(finished.empty());
    CHECK(fix.programs.count() == 1);
    CHECK(fix.cache.Ensure("crossfade") == p2);

    // A Begin while a blend is active takes the cache as it is now, including
    // a Reload that already swapped, and drops the program the old run held.
    CHECK(fix.cache.StartRun(p2).empty());
    auto third = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    const uint64_t p3 = third.token;
    CHECK(p3 != p2);
    CHECK(third.release.empty());
    CHECK(fix.cache.ActiveToken() == p2);
    CHECK(fix.cache.Ensure("crossfade") == p3);
    auto switched = fix.cache.StartRun(p3);
    CHECK(switched.size() == 1);
    CHECK(switched[0] == p2);
    fix.programs.destroy(switched);
    CHECK(fix.cache.ActiveToken() == p3);
    CHECK(fix.programs.count() == 1);
    CHECK(fix.cache.Ensure("crossfade") == p3);
}

void TestC5DiscoverTypesAndScanKeepsSuccess() {
    const std::vector<std::string> stems = {
        "zoom_blur", "custom_b", "crossfade", "foo/bar", "custom_a",
        "fade_through_black", "luma_dissolve", "cut", "", "wipe-2", "has space", "custom_b"
    };
    const std::vector<std::string> expected = {
        "cut", "crossfade", "fade_through_black", "luma_dissolve", "zoom_blur",
        "custom_a", "custom_b", "wipe-2"
    };
    CHECK(SameList(TransitionCache::DiscoverTypes(stems), expected));

    const std::vector<std::string> cutOnly = {"cut"};
    CHECK(SameList(TransitionCache::DiscoverTypes({}), cutOnly));
    CHECK(SameList(TransitionCache::DiscoverTypes({"nope/nope", " "}), cutOnly));

    const std::vector<std::string> partialExpected = {"cut", "zoom_blur", "a", "m"};
    CHECK(SameList(TransitionCache::DiscoverTypes({"m", "zoom_blur", "a"}), partialExpected));

    const std::vector<std::string> deduped = {"cut", "crossfade", "a"};
    CHECK(SameList(TransitionCache::DiscoverTypes({"crossfade", "a", "crossfade"}), deduped));

    Fixture fix;
    auto installed = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    const uint64_t p1 = installed.token;
    const int compiles = fix.programs.compiles;
    CHECK(fix.cache.MarkLookupFailure("zoom_blur").token == 0);
    CHECK(fix.cache.HasFailure("zoom_blur"));
    CHECK(fix.cache.ProgramCount() == 1);

    // What ScanTypes does after it rebuilds the name list.
    fix.cache.ClearFailureMarks();
    CHECK(!fix.cache.HasFailure("zoom_blur"));
    CHECK(!fix.cache.HasFailure("crossfade"));
    CHECK(fix.cache.Ensure("crossfade") == p1);
    CHECK(fix.cache.BeginLookup("crossfade").token == p1);
    CHECK(fix.programs.compiles == compiles);
    CHECK(fix.programs.count() == 1);
    CHECK(fix.cache.ProgramCount() == 1);
    CHECK(fix.cache.IsCurrent("crossfade", kTextA));
    CHECK(!fix.cache.IsCurrent("crossfade", kTextB));
    TransitionCompiledKey key;
    CHECK(fix.cache.TryKey("crossfade", key));
    CHECK(key.revision == TransitionCache::ContentRevision(kTextA));
    CHECK(key.slug == "crossfade");

    // A failure recorded against a program that exists is cleared, and the program stays.
    CHECK(fix.cache.MarkLookupFailure("crossfade").keptLastGood);
    CHECK(fix.cache.HasFailure("crossfade"));
    fix.cache.ClearFailureMarks();
    CHECK(!fix.cache.HasFailure("crossfade"));
    CHECK(fix.cache.Ensure("crossfade") == p1);
    CHECK(fix.programs.compiles == compiles);

    const std::vector<std::string> offered = TransitionCache::DiscoverTypes({"crossfade", "custom_a"});
    CHECK(TransitionCache::IsOffered(offered, "cut"));
    CHECK(TransitionCache::IsOffered(offered, "crossfade"));
    CHECK(TransitionCache::IsOffered(offered, "custom_a"));
    CHECK(!TransitionCache::IsOffered(offered, "renamed_custom"));
    CHECK(!TransitionCache::IsOffered(offered, "foo/bar"));
    CHECK(!TransitionCache::IsOffered(offered, ""));

    // Renaming drops the name from the offered list. The cached program stays
    // (a scan does not evict it). Begin cuts because the name is not offered.
    auto renamed = fix.cache.Reload("renamed_custom", kTextA, fix.compiler());
    CHECK(renamed.token != 0);
    CHECK(fix.cache.Ensure("renamed_custom") == renamed.token);
    CHECK(!TransitionCache::IsOffered(offered, "renamed_custom"));
    CHECK(fix.cache.ProgramCount() == 2);
}

void TestC6ContextGeneration() {
    Fixture fix;
    CHECK(fix.cache.Generation() == 1);
    auto first = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    const uint64_t p1 = first.token;
    TransitionCompiledKey key;
    CHECK(fix.cache.TryKey("crossfade", key));
    CHECK(key.generation == 1);
    CHECK(fix.cache.StartRun(p1).empty());

    auto dropped = fix.cache.BumpGeneration();
    CHECK(fix.cache.Generation() == 2);
    CHECK(dropped.size() == 1);
    CHECK(dropped[0] == p1);
    fix.programs.destroy(dropped);
    CHECK(fix.programs.count() == 0);
    CHECK(!fix.cache.RunActive());
    CHECK(fix.cache.ActiveToken() == 0);
    CHECK(fix.cache.Ensure("crossfade") == 0);
    CHECK(fix.cache.BeginLookup("crossfade").cut);
    CHECK(!fix.cache.TryKey("crossfade", key));
    CHECK(fix.cache.EntryCount() == 0);

    auto second = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    CHECK(second.installed);
    CHECK(second.token != 0);
    CHECK(second.token != p1);
    CHECK(fix.cache.TryKey("crossfade", key));
    CHECK(key.generation == 2);
    CHECK(key.revision == TransitionCache::ContentRevision(kTextA));
    CHECK(fix.cache.Ensure("crossfade") == second.token);
    CHECK(fix.programs.count() == 1);

    // Shutdown drops the tokens and does not burn a generation.
    const uint64_t generation = fix.cache.Generation();
    CHECK(fix.cache.StartRun(second.token).empty());
    auto cleared = fix.cache.Clear();
    CHECK(cleared.size() == 1);
    CHECK(cleared[0] == second.token);
    fix.programs.destroy(cleared);
    CHECK(fix.cache.Generation() == generation);
    CHECK(fix.programs.count() == 0);
    CHECK(!fix.cache.RunActive());
    CHECK(fix.cache.BeginLookup("crossfade").cut);
}

void TestC7FirstFailureThenRecover() {
    Fixture fix;
    fix.programs.fail = true;
    auto failed = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    CHECK(failed.compiled);
    CHECK(failed.failed);
    CHECK(failed.token == 0);
    CHECK(!failed.keptLastGood);
    CHECK(failed.release.empty());
    CHECK(fix.cache.HasFailure("crossfade"));
    CHECK(fix.cache.ProgramCount() == 0);
    CHECK(fix.cache.Ensure("crossfade") == 0);
    CHECK(fix.cache.BeginLookup("crossfade").cut);
    CHECK(fix.programs.count() == 0);

    // Reload retries while the failure mark is still set.
    fix.programs.fail = false;
    auto recovered = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    CHECK(recovered.installed);
    CHECK(recovered.token != 0);
    CHECK(!fix.cache.HasFailure("crossfade"));
    CHECK(!fix.cache.BeginLookup("crossfade").cut);
    CHECK(fix.cache.BeginLookup("crossfade").token == recovered.token);
    CHECK(fix.programs.count() == 1);

    // A later compile after the mark is cleared, with no last good program.
    fix.programs.destroy(fix.cache.Clear());
    CHECK(fix.programs.count() == 0);
    const uint64_t generation = fix.cache.Generation();
    fix.programs.fail = true;
    auto failedAgain = fix.cache.Reload("luma_dissolve", kTextA, fix.compiler());
    CHECK(failedAgain.token == 0);
    CHECK(fix.cache.BeginLookup("luma_dissolve").cut);
    fix.cache.ClearFailureMarks();
    CHECK(!fix.cache.HasFailure("luma_dissolve"));
    CHECK(fix.cache.EntryCount() == 0);
    fix.programs.fail = false;
    auto later = fix.cache.Reload("luma_dissolve", kTextB, fix.compiler());
    CHECK(later.installed);
    CHECK(later.token != 0);
    CHECK(fix.cache.Generation() == generation);
    CHECK(fix.cache.BeginLookup("luma_dissolve").token == later.token);
    CHECK(!fix.cache.HasFailure("luma_dissolve"));
    CHECK(fix.programs.count() == 1);
}

void TestDistinctSlugsSameTextAndJunk() {
    Fixture fix;
    auto first = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    const uint64_t p1 = first.token;
    const int compiles = fix.programs.compiles;
    auto again = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    CHECK(!again.compiled);
    CHECK(!again.installed);
    CHECK(again.token == p1);
    CHECK(again.release.empty());
    CHECK(fix.programs.compiles == compiles);
    CHECK(fix.cache.IsCurrent("crossfade", kTextA));

    fix.programs.fail = true;
    auto bad = fix.cache.Reload("crossfade", "nope", fix.compiler());
    CHECK(bad.keptLastGood);
    CHECK(bad.token == p1);
    CHECK(fix.cache.HasFailure("crossfade"));
    fix.programs.fail = false;
    auto cleared = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    CHECK(!cleared.compiled);
    CHECK(cleared.token == p1);
    CHECK(!fix.cache.HasFailure("crossfade"));
    CHECK(fix.programs.compiles == compiles + 1);
    CHECK(fix.programs.count() == 1);

    auto other = fix.cache.Reload("zoom_blur", kTextA, fix.compiler());
    CHECK(other.installed);
    CHECK(other.token != p1);
    CHECK(other.release.empty());
    CHECK(fix.cache.Ensure("crossfade") == p1);
    CHECK(fix.cache.Ensure("zoom_blur") == other.token);
    CHECK(fix.cache.IsCurrent("zoom_blur", kTextA));
    CHECK(fix.programs.count() == 2);

    // Unbalanced text is accepted when the compiler accepts it.
    auto junkOk = fix.cache.Reload("luma_dissolve", "{{{{", fix.compiler());
    CHECK(junkOk.installed);
    CHECK(junkOk.token != 0);
    CHECK(junkOk.token != p1);
    CHECK(junkOk.token != other.token);

    auto junkBad = fix.cache.Reload("wipe-2", "void BAD() {}", fix.compiler());
    CHECK(junkBad.compiled);
    CHECK(junkBad.failed);
    CHECK(junkBad.token == 0);
    CHECK(!junkBad.keptLastGood);
    CHECK(fix.cache.HasFailure("wipe-2"));
    CHECK(fix.cache.BeginLookup("wipe-2").cut);
    CHECK(fix.cache.ProgramCount() == 3);
    CHECK(fix.programs.count() == 3);
}

void TestMissingFileIsNotEmptyText() {
    Fixture fix;
    CHECK(fix.programs.compiles == 0);
    auto missing = fix.cache.MarkLookupFailure("crossfade");
    CHECK(missing.failed);
    CHECK(!missing.compiled);
    CHECK(missing.token == 0);
    CHECK(!missing.keptLastGood);
    CHECK(fix.programs.compiles == 0);
    CHECK(fix.cache.HasFailure("crossfade"));
    CHECK(fix.cache.ProgramCount() == 0);
    CHECK(fix.cache.EntryCount() == 1);
    CHECK(fix.cache.BeginLookup("crossfade").cut);

    fix.cache.ClearFailureMarks();
    CHECK(fix.cache.EntryCount() == 0);
    auto installed = fix.cache.Reload("crossfade", kTextA, fix.compiler());
    const uint64_t p1 = installed.token;
    const uint64_t revision = TransitionCache::ContentRevision(kTextA);
    auto gone = fix.cache.MarkLookupFailure("crossfade");
    CHECK(gone.keptLastGood);
    CHECK(!gone.compiled);
    CHECK(gone.token == p1);
    CHECK(fix.programs.compiles == 1);
    CHECK(fix.cache.HasFailure("crossfade"));
    TransitionCompiledKey key;
    CHECK(fix.cache.TryKey("crossfade", key));
    CHECK(key.revision == revision);
    CHECK(fix.cache.BeginLookup("crossfade").token == p1);
    CHECK(fix.programs.count() == 1);

    TransitionCache emptyCache;
    FakePrograms emptyPrograms;
    emptyPrograms.destroy(emptyCache.BumpGeneration());
    CHECK(emptyCache.Generation() == 1);
    int sawEmpty = 0;
    auto empty = emptyCache.Reload("crossfade", "", [&](const std::string& source, std::string& error) {
        CHECK(source.empty());
        ++sawEmpty;
        return emptyPrograms.compile(source, error);
    });
    CHECK(sawEmpty == 1);
    CHECK(empty.installed);
    CHECK(empty.compiled);
    CHECK(emptyPrograms.compiles == 1);
    TransitionCompiledKey emptyKey;
    CHECK(emptyCache.TryKey("crossfade", emptyKey));
    CHECK(emptyKey.revision == TransitionCache::ContentRevision(""));
    CHECK(emptyKey.revision != revision);
    emptyPrograms.destroy(emptyCache.Clear());
    CHECK(emptyPrograms.count() == 0);
}

} // namespace

void TestTransitionCache() {
    TestContentRevision();
    TestOldTypeOnlyRule();
    TestC1StaleSuccessfulCache();
    TestC2InvalidReplacementKeepsLastGood();
    TestC3UnknownUnsafeAndCut();
    TestC4ActiveRunKeepsItsProgram();
    TestC5DiscoverTypesAndScanKeepsSuccess();
    TestC6ContextGeneration();
    TestC7FirstFailureThenRecover();
    TestDistinctSlugsSameTextAndJunk();
    TestMissingFileIsNotEmptyText();
}
