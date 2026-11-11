#ifndef RAYMARCHVIBE_RECORDING_TARGET_H
#define RAYMARCHVIBE_RECORDING_TARGET_H

#include <filesystem>
#include <string>

// Where a recording is allowed to write. No FFmpeg and no GL.
//
// The edit buffer is a string, never a fixed array. A path that cannot be used
// is rejected with a message. It is never shortened.
//
// Overwrite permission is one exact absolute path, captured when the question
// is asked. Confirming starts that path only when the text is still the same.
// Cancelling, editing, or asking again drops the permission.
//
// The encoder writes an exclusively created sibling
// "<stem>.partial-<pid>-<n><ext>". On a successful finish that file is moved
// onto the target: a non-replacing link when overwrite was not approved, and a
// replacing rename only for the approved path. On failure or abort the target
// bytes stay as they were. The partial file is removed. If it cannot be
// removed it keeps the partial name and the status says where it is.
namespace RecordingTarget {

// The old filename box. Tests use this to show the cut the app used to make.
std::string LegacyTruncate127(const std::string& text);

struct Verdict {
    bool ok = false;
    std::string text;
    std::string absolute;
    std::string message;
};

struct FsView {
    virtual ~FsView() = default;
    virtual bool exists(const std::string& absolute) const = 0;
    virtual bool isDirectory(const std::string& absolute) const = 0;
};

class RealFs : public FsView {
public:
    bool exists(const std::string& absolute) const override;
    bool isDirectory(const std::string& absolute) const override;
};

Verdict AcceptText(const std::string& text);
Verdict MakeAbsolute(const std::string& text, const std::filesystem::path& base);

enum class StartKind {
    Start,
    Ask,
    Refuse
};

struct StartDecision {
    StartKind kind = StartKind::Refuse;
    std::string absolute;
    std::string text;
    std::string message;
    bool replace = false;
};

StartDecision DecideStart(const std::string& text, const FsView& fs, const std::filesystem::path& base);

enum class ConfirmKind {
    Replace,
    Refuse
};

struct ConfirmDecision {
    ConfirmKind kind = ConfirmKind::Refuse;
    std::string absolute;
    std::string message;
};

// approvedText is the edit buffer captured with the question. approvedAbsolute
// is the absolute path captured at the same moment.
ConfirmDecision ConfirmOverwrite(const std::string& currentText,
                                 const std::string& approvedText,
                                 const std::string& approvedAbsolute,
                                 const std::filesystem::path& base);

struct ExtensionResult {
    bool ok = false;
    std::string text;
    std::string message;
};

// Replaces the final extension. Does not shorten the path.
ExtensionResult WithExtension(const std::string& text, const std::string& extension);

// The question, bound to the path captured by request().
class OverwritePrompt {
public:
    explicit OverwritePrompt(std::string text = "output.mp4");

    void setText(std::string text);
    const std::string& text() const { return m_text; }
    // The filename field writes here. The string grows; it is never a fixed buffer.
    std::string& editBuffer() { return m_text; }

    StartDecision request(const FsView& fs, const std::filesystem::path& base);
    ConfirmDecision confirm(const std::filesystem::path& base);
    void cancel();

    bool asking() const { return m_asking; }
    const std::string& approvedAbsolute() const { return m_approvedAbsolute; }
    const std::string& approvedText() const { return m_approvedText; }

private:
    std::string m_text;
    bool m_asking = false;
    std::string m_approvedAbsolute;
    std::string m_approvedText;
};

struct Partial {
    bool live = false;
    std::string target;
    std::string partialPath;
    bool replace = false;
    std::string approved;
};

struct PartialResult {
    bool ok = false;
    Partial partial;
    std::string message;
};

// Creates the partial file with O_CREAT|O_EXCL. A name that already exists is
// left untouched and another serial is tried. Nothing is opened at `target`.
PartialResult CreatePartial(const std::string& absoluteTarget, bool replace, const std::string& approvedAbsolute);

struct PublishResult {
    bool ok = false;
    bool published = false;
    std::string message;
};

// Test-only faults for Publish. LinkFails makes the hard link fail as it does on
// drives without hard links (FAT, exFAT, some network drives). NoReplaceFails also
// makes the no-replace rename fallback fail.
enum class PublishFault {
    None,
    LinkFails,
    LinkAndNoReplaceFail
};

// Moves a finished partial into place. Clears partial.live on success.
// Without overwrite approval it never replaces an existing file: it tries a hard
// link first, then a no-replace rename on drives that cannot hard link.
PublishResult Publish(Partial& partial, PublishFault fault = PublishFault::None);

enum class DiscardFault {
    None,
    RemoveFails
};

struct DiscardResult {
    bool removed = false;
    std::string partialPath;
    std::string message;
};

DiscardResult Discard(Partial& partial, DiscardFault fault = DiscardFault::None);

std::string SavedMessage(const std::string& absolutePath);
std::string FailedMessage(const std::string& reason, const DiscardResult& discarded);

// Creates `path` only if it does not exist. An existing file is not opened and
// not truncated. Used by tests that check exclusive create directly.
bool ExclusiveCreate(const std::string& path, std::string& error);

} // namespace RecordingTarget

#endif
