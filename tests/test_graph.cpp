#include "check.h"
#include "test_node.h"

#include "EffectGraph.h"
#include "GraphAlgo.h"
#include "OutputNode.h"

#include <set>
#include <string>
#include <vector>

namespace {

int IndexOf(const std::vector<Effect*>& order, const Effect* node) {
    for (int index = 0; index < static_cast<int>(order.size()); ++index) {
        if (order[static_cast<size_t>(index)] == node)
            return index;
    }
    return -1;
}

bool IdsUnique(const std::vector<std::unique_ptr<Effect>>& scene) {
    std::set<int> ids;
    for (const auto& node : scene) {
        if (!node || !ids.insert(node->id).second)
            return false;
    }
    return !scene.empty();
}

int CyclePhrases(const std::string& error) {
    int count = 0;
    const std::string phrase = "Cycle rejected";
    std::size_t found = error.find(phrase);
    while (found != std::string::npos) {
        ++count;
        found = error.find(phrase, found + phrase.size());
    }
    return count;
}

void UnlinkDoesNotFetch() {
    TestNode source;
    const int fetchesBefore = source.fetches;
    const unsigned int livePreview = PreviewLinkedTexture(&source);
    CHECK(livePreview == source.texture);
    CHECK(source.fetches != fetchesBefore);

    TestNode consumer(1);
    consumer.SetInputEffect(0, &source);
    source.fetches = 0;
    consumer.SetInputEffect(0, nullptr);
    const unsigned int afterClear = PreviewLinkedTexture(consumer.GetInputEffect(0));
    CHECK(afterClear == 0);
    CHECK(source.fetches == 0);
}

void WholeNodeClearsShaderAndOutput() {
    auto source = std::make_unique<TestNode>(1);
    auto shader = std::make_unique<TestNode>(2);
    auto output = std::make_unique<OutputNode>();
    auto other = std::make_unique<TestNode>(1);
    shader->SetInputEffect(0, source.get());
    shader->SetInputEffect(1, other.get());
    output->SetInputEffect(0, source.get());
    source->SetInputEffect(0, other.get());

    std::vector<std::unique_ptr<Effect>> scene;
    const int sourceId = source->id;
    scene.push_back(std::move(source));
    scene.push_back(std::move(shader));
    scene.push_back(std::move(output));
    scene.push_back(std::move(other));

    ApplyUnlink(UnlinkKind::WholeNode, scene, sourceId, 0);

    CHECK(scene[1]->GetInputEffect(0) == nullptr);
    CHECK(scene[1]->GetInputEffect(1) != nullptr);
    CHECK(scene[2]->GetInputEffect(0) == nullptr);
    CHECK(scene[0]->GetInputEffect(0) == nullptr);
}

void PinUnlinkClearsOnlyThatPin() {
    auto consumer = std::make_unique<TestNode>(2);
    auto first = std::make_unique<TestNode>(0);
    auto second = std::make_unique<TestNode>(0);
    TestNode* firstRaw = first.get();
    TestNode* secondRaw = second.get();
    consumer->SetInputEffect(0, firstRaw);
    consumer->SetInputEffect(1, secondRaw);
    const int consumerId = consumer->id;

    std::vector<std::unique_ptr<Effect>> scene;
    scene.push_back(std::move(consumer));
    scene.push_back(std::move(first));
    scene.push_back(std::move(second));

    ApplyUnlink(UnlinkKind::Pin, scene, consumerId, 0);
    CHECK(scene[0]->GetInputEffect(0) == nullptr);
    CHECK(scene[0]->GetInputEffect(1) == secondRaw);
}

void CloneGrowsWithoutUseAfterFree() {
    std::vector<std::unique_ptr<Effect>> scene;
    scene.push_back(std::make_unique<TestNode>(1));
    scene[0]->name = "origin";
    scene[0]->transitionIn.type = "crossfade";
    const int sourceId = scene[0]->id;
    std::size_t capacity = scene.capacity();
    bool grew = false;
    std::size_t expectedSize = scene.size();

    for (int step = 0; step < 64; ++step) {
        DeferredClone slot;
        bool sawSource = false;
        for (const auto& node : scene) {
            if (node != nullptr) {
                sawSource = sawSource || node->id == sourceId;
                (void)node->GetEffectName().size();
            }
            if (node != nullptr && node->id == sourceId && !slot.pending)
                CaptureClone(slot, *node);
        }
        CHECK(sawSource);
        const std::size_t before = scene.size();
        CHECK(slot.pending);
        CHECK(scene.size() == before);
        Effect* clone = CommitClone(scene, slot);
        CHECK(clone != nullptr);
        ++expectedSize;
        CHECK(scene.size() == expectedSize);
        if (scene.capacity() > capacity)
            grew = true;
        capacity = scene.capacity();
    }

    CHECK(grew);
    CHECK(IdsUnique(scene));
    CHECK(scene.size() == expectedSize);
    CHECK(scene[0]->id == sourceId);
    CHECK(scene[0]->GetEffectName() == "origin");
    for (std::size_t index = 1; index < scene.size(); ++index) {
        CHECK(scene[index]->id != sourceId);
        CHECK(scene[index]->GetEffectName().find("(Copy)") != std::string::npos);
        CHECK(scene[index]->GetInputEffect(0) == nullptr);
        CHECK(scene[index]->transitionIn.type == "crossfade");
    }
}

void DeleteCloneRemovesOnlyTheClone() {
    std::vector<std::unique_ptr<Effect>> scene;
    scene.push_back(std::make_unique<TestNode>(0));
    bool sourceDestroyed = false;
    static_cast<TestNode*>(scene[0].get())->destroyedFlag = &sourceDestroyed;
    const int sourceId = scene[0]->id;

    DeferredClone slot;
    CaptureClone(slot, *scene[0]);
    Effect* clone = CommitClone(scene, slot);
    CHECK(clone != nullptr);
    bool cloneDestroyed = false;
    static_cast<TestNode*>(clone)->destroyedFlag = &cloneDestroyed;
    const int cloneId = clone->id;
    CHECK(cloneId != sourceId);

    std::string notifyState;
    DestroyNodeAfterNotify(scene, cloneId, [&](Effect* dying) {
        notifyState = dying != nullptr && static_cast<TestNode*>(dying)->alive ? "alive" : "dead";
        CHECK(dying->id == cloneId);
    });

    CHECK(notifyState == "alive");
    CHECK(cloneDestroyed);
    CHECK(!sourceDestroyed);
    CHECK(scene.size() == 1);
    CHECK(scene[0]->id == sourceId);
}

void OutputCloneGetsAFreshId() {
    OutputNode source;
    source.name = "Scene Output";
    source.transitionIn.type = "crossfade";
    source.startTime = 1.0f;
    source.endTime = 8.0f;
    TestNode upstream;
    source.SetInputEffect(0, &upstream);

    const std::unique_ptr<Effect> clone = source.Clone();
    auto* output = dynamic_cast<OutputNode*>(clone.get());
    CHECK(output != nullptr);
    CHECK(output->id != source.id);
    CHECK(output->GetEffectName().find("(Copy)") != std::string::npos);
    CHECK(output->transitionIn.type == source.transitionIn.type);
    CHECK(output->startTime == source.startTime);
    CHECK(output->endTime == source.endTime);
    CHECK(output->GetInputEffect() == nullptr);
    CHECK(source.GetInputEffect() == &upstream);
}

void OutputLookupTerminates() {
    OutputNode first;
    OutputNode second;
    first.SetInputEffect(0, &second);
    second.SetInputEffect(0, &first);
    CHECK(first.GetOutputTexture() == 0);
    CHECK(second.GetOutputTexture() == 0);

    TestNode picture;
    picture.fetches = 0;
    OutputNode through;
    through.SetInputEffect(0, &picture);
    const unsigned int shown = through.GetOutputTexture();
    CHECK(shown == picture.texture);
    CHECK(picture.fetches == 1);

    OutputNode outer;
    outer.SetInputEffect(0, &through);
    picture.fetches = 0;
    const unsigned int forwarded = outer.GetOutputTexture();
    CHECK(forwarded == picture.texture);
    CHECK(picture.fetches == 1);
}

void ChainGuardTerminates() {
    std::vector<ChainNode> loop(2);
    loop[0].id = 1;
    loop[0].isOutput = true;
    loop[0].inputId = 2;
    loop[1].id = 2;
    loop[1].isOutput = true;
    loop[1].inputId = 1;
    const ChainResult followed = FollowOutputChain(loop, 1, 4096);
    CHECK(followed.terminated);
    CHECK(followed.cycle);
    CHECK(followed.steps > 0);
    CHECK(followed.steps < 4096);

    int fetches = 0;
    struct Link {
        Link* input = nullptr;
    };
    Link left;
    Link right;
    left.input = &right;
    right.input = &left;
    bool hitCycle = false;
    const unsigned int texture = ForwardOutputTexture<Link>(
        &left,
        [](Link*) { return true; },
        [](Link* node) { return node->input; },
        [&](Link*) {
            ++fetches;
            return 3u;
        },
        4096,
        hitCycle);
    CHECK(hitCycle);
    CHECK(texture == 0);
    CHECK(fetches == 0);
}

void RejectCycleKeepsLegalInput(Effect& consumer, int pin, Effect* legal, Effect* illegal, std::vector<std::unique_ptr<Effect>>& scene) {
    std::string error;
    const bool linked = TrySetInput(scene, consumer, pin, illegal, error);
    CHECK(!linked);
    CHECK(CyclePhrases(error) == 1);
    CHECK(consumer.GetInputEffect(pin) == legal);
}

void CyclesAreRejected() {
    std::vector<std::unique_ptr<Effect>> shaderScene;
    shaderScene.push_back(std::make_unique<TestNode>(1));
    shaderScene.push_back(std::make_unique<TestNode>(1));
    TestNode* shaderA = static_cast<TestNode*>(shaderScene[0].get());
    TestNode* shaderB = static_cast<TestNode*>(shaderScene[1].get());
    std::string error;
    CHECK(TrySetInput(shaderScene, *shaderB, 0, shaderA, error));
    RejectCycleKeepsLegalInput(*shaderA, 0, nullptr, shaderB, shaderScene);

    std::vector<std::unique_ptr<Effect>> outputScene;
    outputScene.push_back(std::make_unique<OutputNode>());
    outputScene.push_back(std::make_unique<OutputNode>());
    OutputNode* outputA = static_cast<OutputNode*>(outputScene[0].get());
    OutputNode* outputB = static_cast<OutputNode*>(outputScene[1].get());
    CHECK(TrySetInput(outputScene, *outputB, 0, outputA, error));
    RejectCycleKeepsLegalInput(*outputA, 0, nullptr, outputB, outputScene);

    std::vector<std::unique_ptr<Effect>> mixed;
    mixed.push_back(std::make_unique<TestNode>(1));
    mixed.push_back(std::make_unique<OutputNode>());
    TestNode* mixedShader = static_cast<TestNode*>(mixed[0].get());
    OutputNode* mixedOutput = static_cast<OutputNode*>(mixed[1].get());
    CHECK(TrySetInput(mixed, *mixedOutput, 0, mixedShader, error));
    RejectCycleKeepsLegalInput(*mixedShader, 0, nullptr, mixedOutput, mixed);

    std::vector<std::unique_ptr<Effect>> chain;
    chain.push_back(std::make_unique<TestNode>(0));
    for (int index = 0; index < 40; ++index)
        chain.push_back(std::make_unique<TestNode>(1));
    TestNode* outside = static_cast<TestNode*>(chain[0].get());
    CHECK(TrySetInput(chain, *chain[1], 0, outside, error));
    for (int index = 2; index <= 40; ++index)
        CHECK(TrySetInput(chain, *chain[static_cast<size_t>(index)], 0, chain[static_cast<size_t>(index - 1)].get(), error));
    RejectCycleKeepsLegalInput(*chain[1], 0, outside, chain[40].get(), chain);
}

void FanInAndOutStayOrdered() {
    std::vector<std::unique_ptr<Effect>> scene;
    scene.push_back(std::make_unique<TestNode>(0));
    scene.push_back(std::make_unique<TestNode>(0));
    scene.push_back(std::make_unique<TestNode>(2));
    scene.push_back(std::make_unique<TestNode>(1));
    scene.push_back(std::make_unique<OutputNode>());
    std::string error;
    CHECK(TrySetInput(scene, *scene[2], 0, scene[0].get(), error));
    CHECK(TrySetInput(scene, *scene[2], 1, scene[1].get(), error));
    CHECK(TrySetInput(scene, *scene[3], 0, scene[2].get(), error));
    CHECK(TrySetInput(scene, *scene[4], 0, scene[3].get(), error));

    std::vector<Effect*> nodes;
    for (const auto& node : scene)
        nodes.push_back(node.get());
    const std::vector<Effect*> order = OrderScene(nodes, error);
    CHECK(error.empty());
    CHECK(order.size() == nodes.size());
    const int sourceA = IndexOf(order, scene[0].get());
    const int sourceB = IndexOf(order, scene[1].get());
    const int fanIn = IndexOf(order, scene[2].get());
    const int fanOut = IndexOf(order, scene[3].get());
    const int presented = IndexOf(order, scene[4].get());
    CHECK(sourceA >= 0 && sourceA < fanIn);
    CHECK(sourceB >= 0 && sourceB < fanIn);
    CHECK(fanIn < fanOut);
    CHECK(fanOut < presented);

    scene[2]->SetInputEffect(0, scene[3].get());
    const std::vector<Effect*> rejected = OrderScene(nodes, error);
    CHECK(rejected.empty());
    CHECK(CyclePhrases(error) == 1);
    int renders = 0;
    const bool present = !rejected.empty() && error.empty();
    if (present) {
        for (Effect* node : rejected)
            node->Render();
    }
    for (const auto& node : scene) {
        if (auto* test = dynamic_cast<TestNode*>(node.get()))
            renders += test->renders;
    }
    CHECK(!present);
    CHECK(renders == 0);
}

} // namespace

void TestGraph() {
    UnlinkDoesNotFetch();
    WholeNodeClearsShaderAndOutput();
    PinUnlinkClearsOnlyThatPin();
    CloneGrowsWithoutUseAfterFree();
    DeleteCloneRemovesOnlyTheClone();
    OutputCloneGetsAFreshId();
    OutputLookupTerminates();
    ChainGuardTerminates();
    CyclesAreRejected();
    FanInAndOutStayOrdered();
}
