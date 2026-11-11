#include "check.h"

#include "OfflineClock.h"
#include "RecorderErrorState.h"
#include "RecordingSession.h"
#include "RecordingTarget.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <set>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

namespace {

std::string ReadFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    std::string contents;
    input.seekg(0, std::ios::end);
    const auto length = input.tellg();
    if (length > 0)
        contents.resize(static_cast<std::size_t>(length));
    input.seekg(0, std::ios::beg);
    if (!contents.empty())
        input.read(contents.data(), static_cast<std::streamsize>(contents.size()));
    return contents;
}

void WriteFile(const std::filesystem::path& path, const std::string& bytes) {
    std::ofstream output(path, std::ios::binary);
    output << bytes;
}

class MapFs : public RecordingTarget::FsView {
public:
    std::set<std::string> files;
    std::set<std::string> dirs;
    bool exists(const std::string& absolute) const override {
        return files.count(absolute) != 0 || dirs.count(absolute) != 0;
    }
    bool isDirectory(const std::string& absolute) const override {
        return dirs.count(absolute) != 0;
    }
};

struct AlarmGuard {
    explicit AlarmGuard(unsigned seconds) { ::alarm(seconds); }
    ~AlarmGuard() { ::alarm(0); }
};

// The offline loop used to add 1/60, then seek, then read. This is that seek.
uint64_t LegacySeekAfterAdvance(double cursor, int rate, uint64_t totalFrames) {
    float time = static_cast<float>(cursor);
    time += 1.0f / 60.0f;
    const float duration = static_cast<float>(totalFrames) / static_cast<float>(rate);
    const float progress = time / duration;
    return static_cast<uint64_t>(progress * static_cast<float>(totalFrames));
}

uint64_t LegacySeekAt(float timeSeconds, int rate, uint64_t totalFrames) {
    const float duration = static_cast<float>(totalFrames) / static_cast<float>(rate);
    const float progress = timeSeconds / duration;
    return static_cast<uint64_t>(progress * static_cast<float>(totalFrames));
}

std::vector<float> ReadPadded(const std::vector<float>& source, int64_t begin, int frames) {
    std::vector<float> out(static_cast<std::size_t>(frames > 0 ? frames : 0), 0.f);
    for (int i = 0; i < frames; ++i) {
        const int64_t index = begin + static_cast<int64_t>(i);
        if (index >= 0 && static_cast<std::size_t>(index) < source.size())
            out[static_cast<std::size_t>(i)] = source[static_cast<std::size_t>(index)];
    }
    return out;
}

int CountValue(const std::vector<float>& samples, float value) {
    int count = 0;
    for (float sample : samples) {
        if (sample == value)
            ++count;
    }
    return count;
}

bool WaitUntil(const std::function<bool()>& pred, int ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (pred())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return pred();
}

struct CodeSink : RecordingTransport::Sink {
    TerminalStage fail = TerminalStage::None;
    int failCode = -5;
    bool blockSend = false;
    std::mutex mutex;
    std::condition_variable cv;
    bool enteredSend = false;
    bool releaseSend = false;

    int run(TerminalStage stage) override {
        if (blockSend && stage == TerminalStage::Send) {
            std::unique_lock<std::mutex> lock(mutex);
            enteredSend = true;
            cv.notify_all();
            cv.wait(lock, [this] { return releaseSend; });
        }
        if (stage == fail)
            return failCode;
        return 0;
    }
};

void ExpectImpulse(double cursor, int rate) {
    std::string error;
    OfflineClock clock;
    CHECK(clock.reset(cursor, rate, 1, OfflineClock::kStepHz, error));
    const int64_t origin = clock.cursorSamples();
    CHECK(origin >= 0);
    std::vector<float> source(static_cast<std::size_t>(origin) + 4, 0.f);
    source[static_cast<std::size_t>(origin)] = 1.f;

    const OfflineClock::Interval first = clock.current();
    CHECK(first.ok);
    CHECK(first.tick == 0);
    CHECK(first.pictureSeconds == cursor);
    CHECK(first.sourceBegin == origin);
    const std::vector<float> opening = ReadPadded(source, first.sourceBegin, first.audioFrames);
    CHECK(!opening.empty());
    CHECK(opening.front() == 1.f);

    int hits = 0;
    int blocks = 0;
    for (int i = 0; i < 4; ++i) {
        const OfflineClock::Interval interval = clock.current();
        CHECK(interval.tick == i);
        CHECK(interval.pictureSeconds == clock.pictureSecondsAt(i));
        const std::vector<float> block = ReadPadded(source, interval.sourceBegin, interval.audioFrames);
        hits += CountValue(block, 1.f);
        ++blocks;
        CHECK(clock.advance());
    }
    CHECK(blocks == 4);
    CHECK(hits == 1);
}

} // namespace

void TestRecordingPhase5() {
    const std::filesystem::path root = std::filesystem::temp_directory_path()
        / ("raymarchvibe-p5-" + std::to_string(static_cast<long long>(::getpid())));
    std::error_code removeError;
    std::filesystem::remove_all(root, removeError);
    std::filesystem::create_directories(root);
    const RecordingTarget::RealFs real;

    {
        const std::string twoHundred(200, 'a');
        const std::string aboutThreeHundred(300, 'b');
        const std::string named = twoHundred + ".mp4";
        const std::string longer = aboutThreeHundred + ".mp4";
        CHECK(named.size() > 127);
        CHECK(longer.size() > 300);
        const std::string cut = RecordingTarget::LegacyTruncate127(longer);
        CHECK(cut.size() == 127);
        CHECK(cut != longer);
        CHECK(longer.compare(0, cut.size(), cut) == 0);

        const RecordingTarget::Verdict kept = RecordingTarget::MakeAbsolute(named, root);
        CHECK(kept.ok);
        CHECK(kept.text.size() == named.size());
        CHECK(kept.absolute.find(named) != std::string::npos);
        CHECK(kept.absolute.size() > 127);

        const RecordingTarget::Verdict keptLong = RecordingTarget::MakeAbsolute(longer, root);
        CHECK(keptLong.ok);
        CHECK(keptLong.text == longer);
        CHECK(keptLong.absolute.size() > keptLong.text.size());

        const RecordingTarget::ExtensionResult ext = RecordingTarget::WithExtension(named, "mov");
        CHECK(ext.ok);
        CHECK(ext.text.size() > 127);
        CHECK(ext.text.size() == named.size() - std::string("mp4").size() + std::string("mov").size());
        CHECK(ext.text.find(twoHundred) == 0);

        std::string embedded = "out";
        embedded.push_back('\0');
        embedded += ".mp4";
        const RecordingTarget::Verdict rejected = RecordingTarget::AcceptText(embedded);
        CHECK(!rejected.ok);
        CHECK(rejected.message.find("null") != std::string::npos);
        CHECK(RecordingTarget::AcceptText("").ok == false);
    }

    {
        MapFs map;
        const RecordingTarget::Verdict missing = RecordingTarget::MakeAbsolute("fresh.mp4", root);
        CHECK(missing.ok);
        map.dirs.insert(std::filesystem::path(missing.absolute).parent_path().string());
        RecordingTarget::OverwritePrompt prompt(missing.text);
        const RecordingTarget::StartDecision started = prompt.request(map, root);
        CHECK(started.kind == RecordingTarget::StartKind::Start);
        CHECK(!started.replace);
        CHECK(started.absolute == missing.absolute);
        CHECK(!prompt.asking());

        map.files.insert(missing.absolute);
        prompt.setText(missing.text);
        const RecordingTarget::StartDecision asked = prompt.request(map, root);
        CHECK(asked.kind == RecordingTarget::StartKind::Ask);
        CHECK(prompt.asking());
        CHECK(prompt.approvedAbsolute() == missing.absolute);
        CHECK(prompt.approvedText() == missing.text);

        prompt.setText(missing.text + ".other");
        const RecordingTarget::ConfirmDecision refused = prompt.confirm(root);
        CHECK(refused.kind == RecordingTarget::ConfirmKind::Refuse);
        CHECK(refused.message.find("changed") != std::string::npos);
        CHECK(!prompt.asking());
        const RecordingTarget::ConfirmDecision again = prompt.confirm(root);
        CHECK(again.kind == RecordingTarget::ConfirmKind::Refuse);

        prompt.setText(missing.text);
        CHECK(prompt.request(map, root).kind == RecordingTarget::StartKind::Ask);
        prompt.cancel();
        CHECK(!prompt.asking());
        CHECK(prompt.confirm(root).kind == RecordingTarget::ConfirmKind::Refuse);

        CHECK(prompt.request(map, root).kind == RecordingTarget::StartKind::Ask);
        const std::string other = "brand-new.mp4";
        prompt.setText(other);
        const RecordingTarget::StartDecision restarted = prompt.request(map, root);
        CHECK(restarted.kind == RecordingTarget::StartKind::Start);
        CHECK(!restarted.replace);
        CHECK(restarted.absolute.find(other) != std::string::npos);
        CHECK(restarted.absolute != missing.absolute);
    }

    {
        const std::filesystem::path target = root / "existing.mp4";
        const std::string previous = "previous-bytes";
        WriteFile(target, previous);
        RecordingTarget::OverwritePrompt prompt(target.string());
        const RecordingTarget::StartDecision asked = prompt.request(real, root);
        CHECK(asked.kind == RecordingTarget::StartKind::Ask);
        CHECK(prompt.approvedAbsolute() == target.string() || prompt.approvedAbsolute() == asked.absolute);

        const std::filesystem::path other = root / "changed.mp4";
        prompt.setText(other.string());
        const RecordingTarget::ConfirmDecision refused = prompt.confirm(root);
        CHECK(refused.kind == RecordingTarget::ConfirmKind::Refuse);
        CHECK(ReadFile(target) == previous);
        CHECK(!std::filesystem::exists(other));

        prompt.setText(target.string());
        CHECK(prompt.request(real, root).kind == RecordingTarget::StartKind::Ask);
        prompt.cancel();
        CHECK(ReadFile(target) == previous);

        const std::filesystem::path appeared = root / "appeared.mp4";
        RecordingTarget::OverwritePrompt late(appeared.string());
        const RecordingTarget::StartDecision clear = late.request(real, root);
        CHECK(clear.kind == RecordingTarget::StartKind::Start);
        CHECK(!clear.replace);
        WriteFile(appeared, previous);
        RecordingTarget::PartialResult created = RecordingTarget::CreatePartial(clear.absolute, false, "");
        CHECK(created.ok);
        CHECK(created.partial.target == clear.absolute);
        CHECK(created.partial.partialPath.find(".partial-") != std::string::npos);
        WriteFile(created.partial.partialPath, "new-bytes");
        const RecordingTarget::PublishResult blocked = RecordingTarget::Publish(created.partial);
        CHECK(!blocked.ok);
        CHECK(!blocked.published);
        CHECK(ReadFile(appeared) == previous);
        const RecordingTarget::DiscardResult removed = RecordingTarget::Discard(created.partial);
        CHECK(removed.removed);
        CHECK(ReadFile(appeared) == previous);
        CHECK(!std::filesystem::exists(created.partial.partialPath));

        prompt.setText(target.string());
        const RecordingTarget::StartDecision approved = prompt.request(real, root);
        CHECK(approved.kind == RecordingTarget::StartKind::Ask);
        const RecordingTarget::ConfirmDecision replace = prompt.confirm(root);
        CHECK(replace.kind == RecordingTarget::ConfirmKind::Replace);
        CHECK(replace.absolute == approved.absolute);
        RecordingTarget::PartialResult staged = RecordingTarget::CreatePartial(replace.absolute, true, replace.absolute);
        CHECK(staged.ok);
        WriteFile(staged.partial.partialPath, "replacement");
        const RecordingTarget::DiscardResult held = RecordingTarget::Discard(staged.partial, RecordingTarget::DiscardFault::RemoveFails);
        CHECK(!held.removed);
        CHECK(ReadFile(target) == previous);
        CHECK(std::filesystem::exists(held.partialPath));
        const std::string failed = RecordingTarget::FailedMessage("could not finish the file", held);
        CHECK(failed.find("Recording failed:") == 0);
        CHECK(failed.find("Recording saved") == std::string::npos);
        CHECK(failed.find(held.partialPath) != std::string::npos);
        CHECK(failed.find("left unchanged") != std::string::npos);
        std::filesystem::remove(held.partialPath);

        RecordingTarget::PartialResult finished = RecordingTarget::CreatePartial(replace.absolute, true, replace.absolute);
        CHECK(finished.ok);
        WriteFile(finished.partial.partialPath, "replacement");
        const RecordingTarget::PublishResult published = RecordingTarget::Publish(finished.partial);
        CHECK(published.ok);
        CHECK(published.published);
        CHECK(published.message == RecordingTarget::SavedMessage(replace.absolute));
        CHECK(ReadFile(target) == "replacement");
        CHECK(!std::filesystem::exists(finished.partial.partialPath));

        // Drives without hard links fall back to a no-replace rename.
        {
            const std::filesystem::path fresh = root / "nolink-fresh.mp4";
            RecordingTarget::PartialResult staged2 = RecordingTarget::CreatePartial(fresh.string(), false, "");
            CHECK(staged2.ok);
            WriteFile(staged2.partial.partialPath, "fallback-bytes");
            const RecordingTarget::PublishResult viaRename =
                RecordingTarget::Publish(staged2.partial, RecordingTarget::PublishFault::LinkFails);
            CHECK(viaRename.ok);
            CHECK(viaRename.published);
            CHECK(viaRename.message == RecordingTarget::SavedMessage(fresh.string()));
            CHECK(ReadFile(fresh) == "fallback-bytes");
            CHECK(!std::filesystem::exists(staged2.partial.partialPath));

            const std::filesystem::path taken = root / "nolink-taken.mp4";
            RecordingTarget::PartialResult staged3 = RecordingTarget::CreatePartial(taken.string(), false, "");
            CHECK(staged3.ok);
            WriteFile(taken, "keep-me");
            WriteFile(staged3.partial.partialPath, "intruder");
            const RecordingTarget::PublishResult refused =
                RecordingTarget::Publish(staged3.partial, RecordingTarget::PublishFault::LinkFails);
            CHECK(!refused.ok);
            CHECK(!refused.published);
            CHECK(refused.message.find("already exists") != std::string::npos);
            CHECK(ReadFile(taken) == "keep-me");
            CHECK(std::filesystem::exists(staged3.partial.partialPath));
            CHECK(RecordingTarget::Discard(staged3.partial).removed);

            const std::filesystem::path stuck = root / "nolink-stuck.mp4";
            RecordingTarget::PartialResult staged4 = RecordingTarget::CreatePartial(stuck.string(), false, "");
            CHECK(staged4.ok);
            WriteFile(staged4.partial.partialPath, "stuck-bytes");
            const RecordingTarget::PublishResult both =
                RecordingTarget::Publish(staged4.partial, RecordingTarget::PublishFault::LinkAndNoReplaceFail);
            CHECK(!both.ok);
            CHECK(!both.published);
            CHECK(both.message.find("already exists") == std::string::npos);
            CHECK(both.message.find("Could not move the finished recording") == 0);
            CHECK(!std::filesystem::exists(stuck));
            CHECK(RecordingTarget::Discard(staged4.partial).removed);
        }

        // A creation error other than "name taken" stops the retries with that error.
        {
            RecordingTarget::PartialResult missing =
                RecordingTarget::CreatePartial((root / "no-such-folder" / "x.mp4").string(), false, "");
            CHECK(!missing.ok);
            CHECK(missing.message.find("folder") != std::string::npos);

            const std::filesystem::path locked = root / "locked";
            std::filesystem::create_directory(locked);
            std::filesystem::permissions(locked, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec);
            if (::geteuid() != 0) {
                RecordingTarget::PartialResult denied =
                    RecordingTarget::CreatePartial((locked / "x.mp4").string(), false, "");
                CHECK(!denied.ok);
                CHECK(denied.message.find(std::strerror(EACCES)) != std::string::npos);
                CHECK(std::filesystem::is_empty(locked));
            }
            std::filesystem::permissions(locked, std::filesystem::perms::owner_all);
        }

        const std::filesystem::path left = root / "left.mp4";
        const std::filesystem::path right = root / "right.mp4";
        WriteFile(left, "L");
        WriteFile(right, "R");
        RecordingTarget::PartialResult first = RecordingTarget::CreatePartial(left.string(), false, "");
        RecordingTarget::PartialResult second = RecordingTarget::CreatePartial(right.string(), false, "");
        CHECK(first.ok);
        CHECK(second.ok);
        CHECK(first.partial.partialPath != second.partial.partialPath);
        WriteFile(first.partial.partialPath, "one");
        WriteFile(second.partial.partialPath, "two");
        CHECK(ReadFile(first.partial.partialPath) == "one");
        CHECK(ReadFile(second.partial.partialPath) == "two");
        CHECK(ReadFile(left) == "L");
        CHECK(ReadFile(right) == "R");

        std::string exclusiveError;
        CHECK(!RecordingTarget::ExclusiveCreate(left.string(), exclusiveError));
        CHECK(ReadFile(left) == "L");
        RecordingTarget::Discard(first.partial);
        RecordingTarget::Discard(second.partial);
    }

    {
        std::filesystem::path dir = root / "deep";
        std::filesystem::create_directories(dir);
        const std::string leaf = "taken.mp4";
        while (dir.string().size() + 1 + leaf.size() < 300)
            dir /= "n";
        std::filesystem::create_directories(dir);
        const std::string full = (dir / leaf).string();
        CHECK(full.size() >= 300);
        RecordingTarget::PartialResult created = RecordingTarget::CreatePartial(full, false, "");
        CHECK(created.ok);
        CHECK(created.partial.target == full);
        WriteFile(created.partial.partialPath, "long-path");
        const RecordingTarget::PublishResult published = RecordingTarget::Publish(created.partial);
        CHECK(published.ok);
        CHECK(ReadFile(full) == "long-path");
        CHECK(published.message == RecordingTarget::SavedMessage(full));

        const std::string huge(300, 'h');
        const std::string hugeName = huge + ".mp4";
        const RecordingTarget::Verdict verdict = RecordingTarget::MakeAbsolute(hugeName, root);
        CHECK(verdict.ok);
        CHECK(verdict.text.size() == hugeName.size());
        const std::string shortened = RecordingTarget::LegacyTruncate127(hugeName);
        RecordingTarget::PartialResult refused = RecordingTarget::CreatePartial(verdict.absolute, false, "");
        if (refused.ok) {
            CHECK(refused.partial.target == verdict.absolute);
            RecordingTarget::Discard(refused.partial);
        } else {
            CHECK(!refused.message.empty());
            bool sawCut = false;
            for (const auto& entry : std::filesystem::directory_iterator(root)) {
                if (entry.path().filename().string() == shortened)
                    sawCut = true;
            }
            CHECK(!sawCut);
        }
    }

    {
        RecorderErrorState errors;
        errors.beginTake(3);
        CHECK(errors.accepting(3));
        CHECK(!errors.failed());
        CHECK(!errors.note(3, TerminalStage::Send, -11, -11, -22, "again"));
        CHECK(!errors.note(3, TerminalStage::Receive, -22, -11, -22, "end"));
        CHECK(!errors.failed());
        std::atomic<int> go{0};
        const std::string alpha = "alpha failure";
        const std::string beta = "beta failure";
        std::thread first([&] {
            while (go.load() == 0)
                std::this_thread::yield();
            errors.noteFailure(3, TerminalStage::Send, alpha);
        });
        std::thread second([&] {
            while (go.load() == 0)
                std::this_thread::yield();
            errors.noteFailure(3, TerminalStage::Mux, beta);
        });
        go.store(1);
        first.join();
        second.join();
        const std::string reason = errors.reason();
        CHECK(reason == alpha || reason == beta);
        CHECK(errors.failedTakeId() == 3);
        CHECK(errors.statusText() == "Recording failed: " + reason);
        CHECK(errors.statusText().find("saved") == std::string::npos);
        CHECK(!errors.noteFailure(3, TerminalStage::Close, "later"));
        CHECK(errors.reason() == reason);
        CHECK(!errors.noteFailure(9, TerminalStage::Send, "other take"));
        CHECK(errors.failedTakeId() == 3);
        CHECK(!errors.accepting(3));
        CHECK(VideoWaitDone(errors, 3, true, false));
        CHECK(AudioWaitDone(errors, 3, true, false));
        errors.beginTake(4);
        CHECK(!errors.failed());
        CHECK(errors.accepting(4));
        CHECK(ClassifyCodec(0, -11, -22) == CodecClass::Ok);
        CHECK(ClassifyCodec(-11, -11, -22) == CodecClass::Again);
        CHECK(ClassifyCodec(-22, -11, -22) == CodecClass::End);
        CHECK(ClassifyCodec(-5, -11, -22) == CodecClass::Fail);
    }

    {
        AlarmGuard alarm(60);
        const TerminalStage stages[] = {
            TerminalStage::Send, TerminalStage::Receive, TerminalStage::Mux,
            TerminalStage::Flush, TerminalStage::Trailer, TerminalStage::Close
        };
        uint64_t takeId = 40;
        for (TerminalStage stage : stages) {
            CodeSink sink;
            sink.fail = stage;
            RecordingTransport transport;
            const std::string savedPath = "memory-" + std::to_string(takeId) + ".mp4";
            transport.start(takeId, &sink, savedPath, -11, -22, 4, 8);
            CHECK(transport.capture(0, 1));
            CHECK(transport.capture(1, 2));
            if (stage == TerminalStage::Send || stage == TerminalStage::Receive || stage == TerminalStage::Mux) {
                CHECK(WaitUntil([&] { return transport.errors().failed(); }, 2000));
                CHECK(transport.isRecording());
                CHECK(transport.errors().failedTakeId() == takeId);
                CHECK(transport.errors().statusText().find("failed") != std::string::npos);
                CHECK(transport.errors().statusText().find("saved") == std::string::npos);
            }
            const RecordingTransport::Report report = transport.stop();
            CHECK(!report.ok);
            CHECK(!report.published);
            CHECK(report.takeId == takeId);
            CHECK(report.joinCount == 1);
            CHECK(report.message.find("failed") != std::string::npos);
            CHECK(report.message.find(TerminalStageName(stage)) != std::string::npos);
            CHECK(report.message.find("Recording saved") == std::string::npos);
            const RecordingTransport::Report second = transport.stop();
            CHECK(second.joinCount == 1);

            CodeSink good;
            const uint64_t retryId = takeId + 1000;
            transport.start(retryId, &good, savedPath, -11, -22, 4, 8);
            CHECK(!transport.errors().failed());
            CHECK(transport.capture(0, 7));
            CHECK(transport.capture(1, 8));
            const RecordingTransport::Report saved = transport.stop();
            CHECK(saved.ok);
            CHECK(saved.published);
            CHECK(saved.takeId == retryId);
            CHECK(saved.joinCount == 1);
            CHECK(saved.message == RecordingTarget::SavedMessage(savedPath));
            int sevens = 0;
            int eights = 0;
            for (int marker : saved.markers) {
                if (marker == 7)
                    ++sevens;
                if (marker == 8)
                    ++eights;
            }
            CHECK(sevens == 1);
            CHECK(eights == 1);
            ++takeId;
        }

        CodeSink ordinary;
        RecordingTransport transport;
        transport.start(7, &ordinary, "ordinary.mp4", -11, -22, 8, 8);
        CHECK(transport.capture(0, 100));
        CHECK(transport.capture(1, 101));
        CHECK(transport.capture(2, 102));
        const RecordingTransport::Report stopped = transport.stop();
        CHECK(stopped.ok);
        CHECK(stopped.markers.size() == 3);
        CHECK(stopped.markers[0] == 100);
        CHECK(stopped.markers[1] == 101);
        CHECK(stopped.markers[2] == 102);
        const RecordingTransport::Report repeated = transport.stop();
        CHECK(repeated.joinCount == 1);
        CHECK(repeated.markers.size() == 3);

        CodeSink gate;
        gate.blockSend = true;
        gate.fail = TerminalStage::Send;
        RecordingTransport blocked;
        blocked.start(11, &gate, "blocked.mp4", -11, -22, 1, 4);
        CHECK(blocked.capture(0, 1));
        CHECK(blocked.capture(1, 2));
        {
            std::unique_lock<std::mutex> lock(gate.mutex);
            gate.cv.wait_for(lock, std::chrono::seconds(2), [&] { return gate.enteredSend; });
            CHECK(gate.enteredSend);
        }
        // The worker has popped the only queued picture and is stuck in send, so the
        // queue is empty. Fill it again, then the next capture has to wait.
        CHECK(blocked.capture(2, 2));
        std::packaged_task<bool()> task([&] { return blocked.capture(3, 3); });
        std::future<bool> waiting = task.get_future();
        std::thread producer(std::move(task));
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        CHECK(waiting.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready);
        {
            std::lock_guard<std::mutex> lock(gate.mutex);
            gate.releaseSend = true;
        }
        gate.cv.notify_all();
        CHECK(waiting.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
        if (waiting.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
            CHECK(waiting.get() == false);
            producer.join();
        }
        CHECK(blocked.isRecording());
        CHECK(blocked.errors().failed());
        const RecordingTransport::Report failed = blocked.stop();
        CHECK(!failed.ok);
        CHECK(failed.joinCount == 1);
        CHECK(blocked.stop().joinCount == 1);

        CodeSink audio;
        RecordingTransport callbackTake;
        callbackTake.start(12, &audio, "audio.mp4", -11, -22, 2, 1);
        CHECK(callbackTake.pushAudioBlocking(1));
        callbackTake.injectFailure("the encoder stopped");
        std::atomic<bool> held{false};
        std::thread holder([&] {
            callbackTake.whileQueueLocked([&] {
                held.store(true);
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
            });
        });
        CHECK(WaitUntil([&] { return held.load(); }, 1000));
        const auto started = std::chrono::steady_clock::now();
        const bool pushed = callbackTake.pushAudioCallback(1);
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started);
        CHECK(!pushed);
        CHECK(elapsed.count() < 100);
        holder.join();
        std::packaged_task<bool()> audioTask([&] { return callbackTake.pushAudioBlocking(1); });
        std::future<bool> audioWait = audioTask.get_future();
        std::thread audioThread(std::move(audioTask));
        CHECK(audioWait.wait_for(std::chrono::seconds(2)) == std::future_status::ready);
        if (audioWait.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready) {
            CHECK(audioWait.get() == false);
            audioThread.join();
        }
        const RecordingTransport::Report audioStop = callbackTake.stop();
        CHECK(!audioStop.ok);
        CHECK(audioStop.message.find("saved") == std::string::npos);

        CodeSink again;
        again.fail = TerminalStage::Send;
        again.failCode = -11;
        RecordingTransport retryCode;
        retryCode.start(13, &again, "again.mp4", -11, -22, 4, 4);
        CHECK(retryCode.capture(0, 1));
        CHECK(retryCode.capture(1, 2));
        const RecordingTransport::Report againReport = retryCode.stop();
        CHECK(againReport.ok);
        CHECK(againReport.message == RecordingTarget::SavedMessage("again.mp4"));
    }

    {
        for (int rate : {44100, 48000}) {
            ExpectImpulse(0.0, rate);
            ExpectImpulse(1.5, rate);
            const uint64_t totalFrames = static_cast<uint64_t>(rate) * 180ull;
            for (double cursor : {0.0, 1.5}) {
                std::string error;
                OfflineClock clock;
                CHECK(clock.reset(cursor, rate, 1, 60, error));
                int64_t remainder = 0;
                const RecordingSession::PullSpan span = RecordingSession::FramesForTake(rate, 1, remainder);
                CHECK(span.ok);
                const int64_t legacy = static_cast<int64_t>(LegacySeekAfterAdvance(cursor, rate, totalFrames));
                CHECK(legacy - clock.cursorSamples() == span.frames);
                CHECK(clock.current().sourceBegin == clock.cursorSamples());
            }
        }

        std::string error;
        OfflineClock silentClock;
        CHECK(silentClock.reset(0.0, 48000, 1, 60, error));
        const std::vector<float> silent(1000, 0.f);
        int silentSamples = 0;
        for (int i = 0; i < 3; ++i) {
            const OfflineClock::Interval interval = silentClock.current();
            const std::vector<float> block = ReadPadded(silent, interval.sourceBegin, interval.audioFrames);
            CHECK(CountValue(block, 0.f) == interval.audioFrames);
            silentSamples += interval.audioFrames;
            CHECK(silentClock.advance());
        }
        CHECK(silentSamples > 0);

        OfflineClock shortClock;
        CHECK(shortClock.reset(0.0, 44100, 1, 60, error));
        const std::vector<float> shortSource(3, 1.f);
        int kept = 0;
        int requested = 0;
        int shortBlocks = 0;
        for (int i = 0; i < 3; ++i) {
            const OfflineClock::Interval interval = shortClock.current();
            const std::vector<float> block = ReadPadded(shortSource, interval.sourceBegin, interval.audioFrames);
            kept += CountValue(block, 1.f);
            requested += interval.audioFrames;
            ++shortBlocks;
            CHECK(shortClock.advance());
        }
        CHECK(shortBlocks == 3);
        CHECK(kept == 3);
        CHECK(requested > kept);

        OfflineClock eofClock;
        CHECK(eofClock.reset(0.0, 48000, 2, 60, error));
        const std::vector<float> empty;
        int eofFrames = 0;
        for (int i = 0; i < 2; ++i) {
            const OfflineClock::Interval interval = eofClock.current();
            CHECK(interval.audioSampleCount == static_cast<std::size_t>(interval.audioFrames) * 2);
            const std::vector<float> block = ReadPadded(empty, interval.sourceBegin, interval.audioFrames);
            CHECK(CountValue(block, 0.f) == interval.audioFrames);
            eofFrames += interval.audioFrames;
            CHECK(eofClock.advance());
        }
        CHECK(eofFrames > 0);

        OfflineClock tail;
        UnreadCapture pictures;
        CHECK(tail.reset(1.5, 48000, 1, 60, error));
        std::vector<int64_t> ticks;
        int64_t independent = 0;
        int64_t remainder = 0;
        for (int i = 0; i < 3; ++i) {
            const OfflineClock::Interval interval = tail.current();
            const UnreadCapture::Item ready = pictures.issue(interval.tick, static_cast<int>(interval.tick));
            if (ready.present)
                ticks.push_back(ready.tick);
            const RecordingSession::PullSpan span = RecordingSession::FramesForTake(48000, 1, remainder);
            independent += span.frames;
            CHECK(tail.advance());
        }
        const UnreadCapture::Item last = pictures.finish();
        CHECK(last.present);
        ticks.push_back(last.tick);
        const UnreadCapture::Item none = pictures.finish();
        CHECK(!none.present);
        CHECK(ticks.size() == 3);
        CHECK(ticks[0] == 0);
        CHECK(ticks[1] == 1);
        CHECK(ticks[2] == 2);
        CHECK(tail.current().sourceBegin - tail.cursorSamples() == independent);

        OfflineClock menu;
        OfflineClock hotkey;
        CHECK(menu.reset(1.5, 44100, 2, 60, error));
        CHECK(hotkey.reset(1.5, 44100, 2, 60, error));
        CHECK(menu.current().sourceBegin == hotkey.current().sourceBegin);
        CHECK(menu.current().pictureSeconds == hotkey.current().pictureSeconds);
        CHECK(menu.current().audioFrames == hotkey.current().audioFrames);

        CHECK(!menu.reset(0.0, 48000, 1, 30, error));
        CHECK(!error.empty());
        CHECK(!menu.armed());
        CHECK(menu.reset(0.0, 48000, 1, 60, error));

        constexpr int kTicks = 10 * 60 * 60;
        OfflineClock drift;
        CHECK(drift.reset(0.0, 48000, 1, 60, error));
        bool drifted = false;
        int64_t consumed = 0;
        int64_t formula = 0;
        int64_t formulaRemainder = 0;
        for (int i = 0; i < kTicks; ++i) {
            const OfflineClock::Interval interval = drift.current();
            if (!interval.ok || interval.tick != i || interval.sourceBegin != consumed
                || interval.pictureSeconds != drift.pictureSecondsAt(i))
                drifted = true;
            const RecordingSession::PullSpan span = RecordingSession::FramesForTake(48000, 1, formulaRemainder);
            formula += span.frames;
            consumed += interval.audioFrames;
            if (!drift.advance())
                drifted = true;
        }
        CHECK(!drifted);
        CHECK(consumed == formula);
        int64_t oneSecond = 0;
        int64_t secondRemainder = 0;
        for (int i = 0; i < 60; ++i) {
            const RecordingSession::PullSpan span = RecordingSession::FramesForTake(48000, 1, secondRemainder);
            oneSecond += span.frames;
        }
        CHECK(oneSecond == 48000);
        CHECK(consumed == oneSecond * (kTicks / 60));
        float accumulated = 0.f;
        for (int i = 0; i < kTicks; ++i)
            accumulated += 1.0f / 60.0f;
        CHECK(static_cast<double>(accumulated) != drift.pictureSecondsAt(kTicks));

        const int rate = 48000;
        const uint64_t total = static_cast<uint64_t>(rate) * 600ull;
        int mismatches = 0;
        int64_t sequential = 0;
        int64_t reseekRemainder = 0;
        for (int tick = 0; tick < 6000; ++tick) {
            const float time = static_cast<float>(static_cast<double>(tick) / 60.0);
            const uint64_t seeked = LegacySeekAt(time, rate, total);
            if (seeked != static_cast<uint64_t>(sequential))
                ++mismatches;
            const RecordingSession::PullSpan span = RecordingSession::FramesForTake(rate, 1, reseekRemainder);
            sequential += span.frames;
        }
        CHECK(mismatches > 0);

        const OfflineClock::Interval held = drift.current();
        const OfflineClock::Interval again = drift.current();
        CHECK(held.sourceBegin == again.sourceBegin);
        CHECK(held.tick == again.tick);
    }

    std::filesystem::remove_all(root, removeError);
}
