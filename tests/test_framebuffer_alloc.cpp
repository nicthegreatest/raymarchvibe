#include "check.h"

#include "FramebufferAlloc.h"

#include <set>
#include <string>

namespace {

// ShaderEffect.cpp is not in this binary. This is a literal copy of
// ShaderEffect::ResizeFrameBuffer before this phase: store the new size,
// delete the live objects, allocate three new names, and on an incomplete
// framebuffer store 0 without deleting those new names.
//
// One failed resize therefore destroys the last picture and strands the three
// new names (live count returns to 3, output is 0). The phase brief's
// "live count 6" on that single step would also keep the previous target.
// The function does not: it deletes it. The retry is what reaches 6, because
// the stored ids are 0 and the first three stranded names cannot be deleted.

struct OldTarget {
    std::uint32_t fbo = 0;
    std::uint32_t colour = 0;
    std::uint32_t depth = 0;
    int width = 0;
    int height = 0;
};

struct FakeGl {
    enum class Fault { None, Incomplete, Partial, Empty };

    std::uint32_t next = 1;
    std::set<std::uint32_t> live;
    int allocations = 0;
    int completeChecks = 0;
    int deleteCalls = 0;
    int zeroDeletes = 0;
    Fault fault = Fault::None;
    int faultBudget = 0;
    int lastWidth = 0;
    int lastHeight = 0;

    std::uint32_t Mint() {
        const std::uint32_t id = next++;
        live.insert(id);
        return id;
    }

    void DeleteOne(std::uint32_t token) {
        ++deleteCalls;
        if (token == 0) {
            ++zeroDeletes;
            return;
        }
        const auto found = live.find(token);
        CHECK(found != live.end());
        if (found != live.end())
            live.erase(found);
    }

    void Delete(std::uint32_t fbo, std::uint32_t colour, std::uint32_t depth) {
        DeleteOne(fbo);
        DeleteOne(colour);
        DeleteOne(depth);
    }

    FramebufferObjects Allocate(int width, int height) {
        lastWidth = width;
        lastHeight = height;
        ++allocations;
        if (fault == Fault::Empty && faultBudget > 0) {
            --faultBudget;
            return {};
        }
        if (fault == Fault::Partial && faultBudget > 0) {
            --faultBudget;
            FramebufferObjects objects;
            objects.fbo = Mint();
            objects.colour = Mint();
            return objects;
        }
        FramebufferObjects objects;
        objects.fbo = Mint();
        objects.colour = Mint();
        objects.depthStencil = Mint();
        return objects;
    }

    FramebufferCompleteness Complete(std::uint32_t fbo, std::uint32_t colour, std::uint32_t depth) {
        ++completeChecks;
        FramebufferCompleteness result;
        if (fault == Fault::Incomplete && faultBudget > 0) {
            --faultBudget;
            result.status = "GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT";
            return result;
        }
        result.complete = fbo != 0 && colour != 0 && depth != 0
            && live.count(fbo) == 1 && live.count(colour) == 1 && live.count(depth) == 1;
        if (!result.complete)
            result.status = "GL_FRAMEBUFFER_INCOMPLETE_MISSING_ATTACHMENT";
        return result;
    }

    int LiveCount() const { return static_cast<int>(live.size()); }
    bool IsLive(std::uint32_t token) const { return token != 0 && live.count(token) == 1; }
};

void ResizeOldRule(FakeGl& gl, OldTarget& target, int width, int height, bool complete) {
    if (width <= 0 || height <= 0)
        return;
    target.width = width;
    target.height = height;
    if (target.fbo != 0) gl.DeleteOne(target.fbo);
    if (target.colour != 0) gl.DeleteOne(target.colour);
    if (target.depth != 0) gl.DeleteOne(target.depth);
    target.fbo = gl.Mint();
    target.colour = gl.Mint();
    target.depth = gl.Mint();
    if (!complete) {
        target.fbo = 0;
        target.colour = 0;
        target.depth = 0;
    }
}

FramebufferTarget Install(FakeGl& gl, int width, int height) {
    FramebufferTarget target;
    target.fbo = gl.Mint();
    target.colour = gl.Mint();
    target.depthStencil = gl.Mint();
    target.width = width;
    target.height = height;
    target.complete = true;
    target.generation = 1;
    return target;
}

FramebufferResizeResult Resize(FakeGl& gl, const FramebufferTarget& current, int width, int height) {
    return ResizeTarget(
        current, width, height,
        [&](int requestWidth, int requestHeight) { return gl.Allocate(requestWidth, requestHeight); },
        [&](std::uint32_t fbo, std::uint32_t colour, std::uint32_t depth) {
            return gl.Complete(fbo, colour, depth);
        },
        [&](std::uint32_t fbo, std::uint32_t colour, std::uint32_t depth) { gl.Delete(fbo, colour, depth); });
}

struct BlendRun {
    bool active = false;
    bool holdsSnapshot = false;
    bool cancelled = false;
    std::uint32_t snapshot = 0;
    FramebufferBorrow borrowed;
};

// Callback order: a blend that still borrows the node texture is cancelled
// before the node target is resized. A snapshot copy is its own token.
bool CancelRawBorrowBeforeResize(BlendRun& run) {
    if (!run.active || run.holdsSnapshot)
        return false;
    run.active = false;
    run.cancelled = true;
    run.borrowed = {};
    return true;
}

void TestF1BeforeFixWitnessAndLastGood() {
    FakeGl oldGl;
    OldTarget old;
    old.fbo = oldGl.Mint();
    old.colour = oldGl.Mint();
    old.depth = oldGl.Mint();
    old.width = 800;
    old.height = 600;
    const std::uint32_t oldF = old.fbo;
    const std::uint32_t oldT = old.colour;
    const std::uint32_t oldR = old.depth;
    CHECK(oldGl.LiveCount() == 3);

    ResizeOldRule(oldGl, old, 1920, 1080, false);
    CHECK(old.width == 1920);
    CHECK(old.height == 1080);
    CHECK(old.fbo == 0);
    CHECK(old.colour == 0);
    CHECK(old.depth == 0);
    CHECK(!oldGl.IsLive(oldF));
    CHECK(!oldGl.IsLive(oldT));
    CHECK(!oldGl.IsLive(oldR));
    CHECK(oldGl.LiveCount() == 3);
    const std::set<std::uint32_t> stranded = oldGl.live;
    CHECK(stranded.size() == 3);
    CHECK(stranded.count(oldT) == 0);

    ResizeOldRule(oldGl, old, 1920, 1080, false);
    CHECK(old.colour == 0);
    CHECK(oldGl.LiveCount() == 6);
    for (std::uint32_t token : stranded)
        CHECK(oldGl.IsLive(token));

    FakeGl gl;
    FramebufferTarget current = Install(gl, 800, 600);
    const std::uint32_t keptF = current.fbo;
    const std::uint32_t keptT = current.colour;
    const std::uint32_t keptR = current.depthStencil;
    gl.fault = FakeGl::Fault::Incomplete;
    gl.faultBudget = 1;
    const auto failed = Resize(gl, current, 1920, 1080);
    current = failed.target;
    CHECK(!failed.ok);
    CHECK(!failed.leaked);
    CHECK(!failed.retired.Any());
    CHECK(failed.error == "GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT");
    CHECK(current.fbo == keptF);
    CHECK(current.colour == keptT);
    CHECK(current.depthStencil == keptR);
    CHECK(current.width == 800);
    CHECK(current.height == 600);
    CHECK(current.complete);
    CHECK(gl.LiveCount() == 3);
    CHECK(gl.IsLive(keptF));
    CHECK(gl.IsLive(keptT));
    CHECK(gl.IsLive(keptR));
    CHECK(BorrowIsLive(BorrowColour(current), current));
}

void TestF2RepeatedFailuresThenSuccess() {
    FakeGl gl;
    FramebufferTarget current = Install(gl, 800, 600);
    const std::uint32_t keptF = current.fbo;
    const std::uint32_t keptT = current.colour;
    const std::uint32_t keptR = current.depthStencil;
    const FramebufferBorrow borrowed = BorrowColour(current);
    gl.fault = FakeGl::Fault::Incomplete;
    gl.faultBudget = 5;

    const int widths[] = {1920, 1280, 1920, 640, 1};
    const int heights[] = {1080, 720, 1080, 480, 1};
    for (int i = 0; i < 5; ++i) {
        const auto failed = Resize(gl, current, widths[i], heights[i]);
        current = failed.target;
        CHECK(!failed.ok);
        CHECK(!failed.leaked);
        CHECK(current.fbo == keptF);
        CHECK(current.colour == keptT);
        CHECK(current.depthStencil == keptR);
        CHECK(current.width == 800);
        CHECK(current.height == 600);
        CHECK(gl.LiveCount() == 3);
        CHECK(gl.IsLive(keptT));
        CHECK(BorrowIsLive(borrowed, current));
    }

    gl.fault = FakeGl::Fault::None;
    const auto swapped = Resize(gl, current, 1920, 1080);
    current = swapped.target;
    CHECK(swapped.ok);
    CHECK(!swapped.leaked);
    CHECK(swapped.retired.fbo == keptF);
    CHECK(swapped.retired.colour == keptT);
    CHECK(swapped.retired.depthStencil == keptR);
    CHECK(current.width == 1920);
    CHECK(current.height == 1080);
    CHECK(current.colour != keptT);
    CHECK(gl.LiveCount() == 3);
    CHECK(!gl.IsLive(keptF));
    CHECK(!gl.IsLive(keptT));
    CHECK(!gl.IsLive(keptR));
    CHECK(gl.IsLive(current.fbo));
    CHECK(gl.IsLive(current.colour));
    CHECK(gl.IsLive(current.depthStencil));
    CHECK(!BorrowIsLive(borrowed, current));
    CHECK(BorrowIsLive(BorrowColour(current), current));
}

void TestF3FirstAllocationFailsThenRecovers() {
    // The ShaderEffect constructor stores 800x600 and does not allocate.
    // A failed first resize leaves that size, so Load() retries the same request.
    FakeGl gl;
    FramebufferTarget current;
    current.width = 800;
    current.height = 600;
    CHECK(!current.complete);
    CHECK(gl.LiveCount() == 0);

    gl.fault = FakeGl::Fault::Incomplete;
    gl.faultBudget = 1;
    const auto failed = Resize(gl, current, 800, 600);
    current = failed.target;
    CHECK(!failed.ok);
    CHECK(!failed.leaked);
    CHECK(current.fbo == 0);
    CHECK(current.colour == 0);
    CHECK(current.depthStencil == 0);
    CHECK(current.width == 800);
    CHECK(current.height == 600);
    CHECK(!current.complete);
    CHECK(gl.LiveCount() == 0);

    gl.fault = FakeGl::Fault::None;
    const auto installed = Resize(gl, current, 800, 600);
    current = installed.target;
    CHECK(installed.ok);
    CHECK(!installed.leaked);
    CHECK(!installed.retired.Any());
    CHECK(current.complete);
    CHECK(current.width == 800);
    CHECK(current.height == 600);
    CHECK(current.colour != 0);
    CHECK(gl.LiveCount() == 3);
    CHECK(gl.IsLive(current.fbo));
    CHECK(gl.IsLive(current.colour));
    CHECK(gl.IsLive(current.depthStencil));
    CHECK(gl.allocations == 2);
}

void TestF4NonPositiveSizes() {
    FakeGl gl;
    FramebufferTarget current = Install(gl, 800, 600);
    const FramebufferTarget before = current;
    const int allocations = gl.allocations;
    const int deletes = gl.deleteCalls;

    const auto zero = Resize(gl, current, 0, 0);
    const auto negativeWidth = Resize(gl, current, -1, 600);
    const auto negativeHeight = Resize(gl, current, 800, -5);
    CHECK(!zero.ok);
    CHECK(!negativeWidth.ok);
    CHECK(!negativeHeight.ok);
    CHECK(zero.error == "invalid size");
    CHECK(negativeWidth.error == "invalid size");
    CHECK(negativeHeight.error == "invalid size");
    CHECK(zero.target.fbo == before.fbo);
    CHECK(zero.target.colour == before.colour);
    CHECK(zero.target.depthStencil == before.depthStencil);
    CHECK(zero.target.width == 800);
    CHECK(zero.target.height == 600);
    CHECK(negativeWidth.target.colour == before.colour);
    CHECK(negativeHeight.target.width == 800);
    CHECK(negativeHeight.target.height == 600);
    CHECK(gl.allocations == allocations);
    CHECK(gl.deleteCalls == deletes);
    CHECK(gl.LiveCount() == 3);
    CHECK(gl.completeChecks == 0);

    FramebufferTarget empty;
    empty.width = 800;
    empty.height = 600;
    const auto emptyZero = Resize(gl, empty, 0, 0);
    const auto emptyNegative = Resize(gl, empty, -4, -8);
    CHECK(!emptyZero.ok);
    CHECK(emptyZero.target.fbo == 0);
    CHECK(emptyZero.target.colour == 0);
    CHECK(emptyZero.target.width == 800);
    CHECK(emptyZero.target.height == 600);
    CHECK(emptyNegative.target.width == 800);
    CHECK(emptyNegative.target.height == 600);
    CHECK(gl.allocations == allocations);
    CHECK(gl.LiveCount() == 3);

    FakeGl oldGl;
    OldTarget old;
    old.fbo = oldGl.Mint();
    old.colour = oldGl.Mint();
    old.depth = oldGl.Mint();
    old.width = 800;
    old.height = 600;
    const std::uint32_t kept = old.colour;
    ResizeOldRule(oldGl, old, 0, 0, false);
    CHECK(old.colour == kept);
    CHECK(old.width == 800);
    CHECK(old.height == 600);
    CHECK(oldGl.LiveCount() == 3);
}

void TestF5SameSizeCompleteIsNoOp() {
    FakeGl gl;
    FramebufferTarget current = Install(gl, 800, 600);
    const int allocations = gl.allocations;
    const int deletes = gl.deleteCalls;
    const int completes = gl.completeChecks;
    const auto same = Resize(gl, current, 800, 600);
    CHECK(same.ok);
    CHECK(same.error.empty());
    CHECK(!same.leaked);
    CHECK(!same.retired.Any());
    CHECK(same.target.fbo == current.fbo);
    CHECK(same.target.colour == current.colour);
    CHECK(same.target.depthStencil == current.depthStencil);
    CHECK(same.target.width == 800);
    CHECK(same.target.height == 600);
    CHECK(same.target.generation == current.generation);
    CHECK(gl.allocations == allocations);
    CHECK(gl.deleteCalls == deletes);
    CHECK(gl.completeChecks == completes);
    CHECK(gl.LiveCount() == 3);
}

void TestF6SuccessfulResizeRetiresOldTarget() {
    FakeGl gl;
    FramebufferTarget current = Install(gl, 800, 600);
    const FramebufferBorrow borrowed = BorrowColour(current);
    const std::uint32_t oldF = current.fbo;
    const std::uint32_t oldT = current.colour;
    const std::uint32_t oldR = current.depthStencil;
    const auto swapped = Resize(gl, current, 1920, 1080);
    CHECK(swapped.ok);
    CHECK(!swapped.leaked);
    CHECK(swapped.error.empty());
    CHECK(swapped.retired.fbo == oldF);
    CHECK(swapped.retired.colour == oldT);
    CHECK(swapped.retired.depthStencil == oldR);
    CHECK(swapped.target.width == 1920);
    CHECK(swapped.target.height == 1080);
    CHECK(swapped.target.complete);
    CHECK(swapped.target.generation == current.generation + 1);
    CHECK(swapped.target.colour != oldT);
    CHECK(gl.lastWidth == 1920);
    CHECK(gl.lastHeight == 1080);
    CHECK(gl.LiveCount() == 3);
    CHECK(!gl.IsLive(oldF));
    CHECK(!gl.IsLive(oldT));
    CHECK(!gl.IsLive(oldR));
    CHECK(gl.IsLive(swapped.target.fbo));
    CHECK(gl.IsLive(swapped.target.colour));
    CHECK(gl.IsLive(swapped.target.depthStencil));
    CHECK(!BorrowIsLive(borrowed, swapped.target));
    CHECK(BorrowIsLive(BorrowColour(swapped.target), swapped.target));
}

void TestF7ResizeDuringBlend() {
    FakeGl gl;
    FramebufferTarget node = Install(gl, 800, 600);

    BlendRun snap;
    snap.active = true;
    snap.holdsSnapshot = true;
    snap.snapshot = gl.Mint();
    CHECK(snap.snapshot != node.colour);
    const FramebufferBorrow rawOfNode = BorrowColour(node);
    CHECK(!CancelRawBorrowBeforeResize(snap));
    CHECK(snap.active);
    CHECK(!snap.cancelled);
    auto resized = Resize(gl, node, 1920, 1080);
    node = resized.target;
    CHECK(resized.ok);
    CHECK(gl.IsLive(snap.snapshot));
    CHECK(snap.snapshot != node.colour);
    CHECK(!gl.IsLive(rawOfNode.token));
    CHECK(!BorrowIsLive(rawOfNode, node));
    CHECK(gl.LiveCount() == 4);
    CHECK(BorrowIsLive(BorrowColour(node), node));

    FramebufferTarget nodeB = Install(gl, 800, 600);
    BlendRun raw;
    raw.active = true;
    raw.borrowed = BorrowColour(nodeB);
    const FramebufferBorrow leftover = raw.borrowed;
    CHECK(gl.IsLive(leftover.token));
    CHECK(CancelRawBorrowBeforeResize(raw));
    CHECK(raw.cancelled);
    CHECK(!raw.active);
    CHECK(raw.borrowed.token == 0);
    auto swapped = Resize(gl, nodeB, 1920, 1080);
    nodeB = swapped.target;
    CHECK(swapped.ok);
    CHECK(!gl.IsLive(leftover.token));
    CHECK(!BorrowIsLive(leftover, nodeB));
    CHECK(gl.IsLive(nodeB.colour));
    CHECK(BorrowIsLive(BorrowColour(nodeB), nodeB));

    FramebufferTarget nodeC = Install(gl, 800, 600);
    BlendRun held;
    held.active = true;
    held.borrowed = BorrowColour(nodeC);
    held.holdsSnapshot = true;
    held.snapshot = gl.Mint();
    gl.fault = FakeGl::Fault::Incomplete;
    gl.faultBudget = 1;
    const auto failed = Resize(gl, nodeC, 1920, 1080);
    nodeC = failed.target;
    CHECK(!failed.ok);
    CHECK(held.active);
    CHECK(!held.cancelled);
    CHECK(BorrowIsLive(held.borrowed, nodeC));
    CHECK(gl.IsLive(held.borrowed.token));
    CHECK(gl.IsLive(held.snapshot));
    CHECK(nodeC.width == 800);
    CHECK(nodeC.height == 600);
    CHECK(nodeC.colour == held.borrowed.token);
}

void TestF8IndependentNodesAndRemoval() {
    FakeGl gl;
    FramebufferTarget a = Install(gl, 800, 600);
    FramebufferTarget b = Install(gl, 800, 600);
    CHECK(a.fbo != b.fbo);
    CHECK(a.colour != b.colour);
    CHECK(a.depthStencil != b.depthStencil);
    CHECK(gl.LiveCount() == 6);

    const std::uint32_t bF = b.fbo;
    const std::uint32_t bT = b.colour;
    const std::uint32_t bR = b.depthStencil;
    gl.fault = FakeGl::Fault::Incomplete;
    gl.faultBudget = 1;
    const auto failed = Resize(gl, a, 1920, 1080);
    a = failed.target;
    CHECK(!failed.ok);
    CHECK(gl.LiveCount() == 6);
    CHECK(b.fbo == bF);
    CHECK(b.colour == bT);
    CHECK(b.depthStencil == bR);
    CHECK(gl.IsLive(bT));

    const std::uint32_t previousColour = a.colour;
    const auto swapped = Resize(gl, a, 1920, 1080);
    a = swapped.target;
    CHECK(swapped.ok);
    CHECK(a.colour != previousColour);
    CHECK(!gl.IsLive(previousColour));
    CHECK(b.fbo == bF);
    CHECK(b.colour == bT);
    CHECK(b.depthStencil == bR);
    CHECK(gl.IsLive(bF));
    CHECK(gl.IsLive(bT));
    CHECK(gl.IsLive(bR));
    CHECK(gl.LiveCount() == 6);

    const FramebufferBorrow borrowA = BorrowColour(a);
    const std::uint32_t retiredF = a.fbo;
    const std::uint32_t retiredT = a.colour;
    const std::uint32_t retiredR = a.depthStencil;
    const FramebufferRetired retired = ReleaseTarget(a);
    CHECK(retired.fbo == retiredF);
    CHECK(retired.colour == retiredT);
    CHECK(retired.depthStencil == retiredR);
    gl.Delete(retired.fbo, retired.colour, retired.depthStencil);
    CHECK(!a.complete);
    CHECK(a.fbo == 0);
    CHECK(a.colour == 0);
    CHECK(a.depthStencil == 0);
    CHECK(!BorrowIsLive(borrowA, a));
    CHECK(!gl.IsLive(borrowA.token));
    CHECK(!gl.IsLive(retiredF));
    CHECK(!gl.IsLive(retiredR));
    CHECK(gl.IsLive(bT));
    CHECK(b.colour == bT);
    CHECK(gl.LiveCount() == 3);

    const FramebufferTarget c = Install(gl, 800, 600);
    CHECK(c.fbo != retiredF);
    CHECK(c.colour != retiredT);
    CHECK(c.depthStencil != retiredR);
    CHECK(c.colour != previousColour);
    CHECK(c.fbo != bF);
    CHECK(c.colour != bT);
    CHECK(c.depthStencil != bR);
    CHECK(c.fbo > retiredF);
    CHECK(c.colour > retiredT);
    CHECK(c.depthStencil > retiredR);
    CHECK(gl.IsLive(c.fbo));
    CHECK(gl.IsLive(c.colour));
    CHECK(gl.IsLive(c.depthStencil));
    CHECK(b.fbo == bF);
    CHECK(b.colour == bT);
    CHECK(gl.IsLive(bT));
    CHECK(gl.LiveCount() == 6);
}

void TestPartialEmptyAndZeroDelete() {
    FakeGl gl;
    FramebufferTarget current = Install(gl, 800, 600);
    const std::uint32_t kept = current.colour;
    gl.fault = FakeGl::Fault::Partial;
    gl.faultBudget = 1;
    const int completes = gl.completeChecks;
    const auto partial = Resize(gl, current, 1920, 1080);
    current = partial.target;
    CHECK(!partial.ok);
    CHECK(!partial.leaked);
    CHECK(partial.error == "allocation failed");
    CHECK(gl.completeChecks == completes);
    CHECK(gl.LiveCount() == 3);
    CHECK(current.colour == kept);
    CHECK(current.width == 800);
    CHECK(current.height == 600);

    gl.fault = FakeGl::Fault::Empty;
    gl.faultBudget = 1;
    const auto empty = Resize(gl, current, 1, 1);
    current = empty.target;
    CHECK(!empty.ok);
    CHECK(!empty.leaked);
    CHECK(empty.error == "allocation failed");
    CHECK(gl.LiveCount() == 3);
    CHECK(current.colour == kept);

    const int live = gl.LiveCount();
    const int zerosBefore = gl.zeroDeletes;
    gl.Delete(0, 0, 0);
    CHECK(gl.LiveCount() == live);
    // The partial candidate above already deleted one zero depth token.
    CHECK(gl.zeroDeletes == zerosBefore + 3);

    FakeGl bare;
    bare.Delete(0, 0, 0);
    CHECK(bare.LiveCount() == 0);
    CHECK(bare.zeroDeletes == 3);

    FakeGl leaked;
    FramebufferTarget held = Install(leaked, 800, 600);
    leaked.fault = FakeGl::Fault::Incomplete;
    leaked.faultBudget = 1;
    const auto unreleased = ResizeTarget(
        held, 1920, 1080,
        [&](int width, int height) { return leaked.Allocate(width, height); },
        [&](std::uint32_t fbo, std::uint32_t colour, std::uint32_t depth) {
            return leaked.Complete(fbo, colour, depth);
        },
        FramebufferDeleteFn{});
    CHECK(!unreleased.ok);
    CHECK(unreleased.leaked);
    CHECK(unreleased.target.colour == held.colour);
    CHECK(leaked.LiveCount() == 6);
}

void TestFailureNoteDedup() {
    FramebufferFailureNote note;
    CHECK(note.Remember(1920, 1080, "GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT"));
    CHECK(!note.Remember(1920, 1080, "GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT"));
    CHECK(note.Remember(1280, 720, "GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT"));
    CHECK(note.Remember(1280, 720, "allocation failed"));
    CHECK(!note.Remember(1280, 720, "allocation failed"));
    note.Clear();
    CHECK(note.Remember(1280, 720, "allocation failed"));
    CHECK(note.Remember(0, 0, "invalid size"));
    CHECK(!note.Remember(0, 0, "invalid size"));
    note.Clear();
    CHECK(note.Remember(0, 0, "invalid size"));
}

} // namespace

void TestFramebufferAlloc() {
    TestF1BeforeFixWitnessAndLastGood();
    TestF2RepeatedFailuresThenSuccess();
    TestF3FirstAllocationFailsThenRecovers();
    TestF4NonPositiveSizes();
    TestF5SameSizeCompleteIsNoOp();
    TestF6SuccessfulResizeRetiresOldTarget();
    TestF7ResizeDuringBlend();
    TestF8IndependentNodesAndRemoval();
    TestPartialEmptyAndZeroDelete();
    TestFailureNoteDedup();
}
