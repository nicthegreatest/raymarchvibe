#include "RecordingTarget.h"

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <exception>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

namespace RecordingTarget {
namespace {

std::atomic<unsigned long long> g_partialSerial{0};

std::string ErrnoText() {
    return std::strerror(errno);
}

std::filesystem::path NormalAbsolute(const std::filesystem::path& text, const std::filesystem::path& base) {
    const std::filesystem::path absolute = text.is_absolute() ? text : (base / text);
    return absolute.lexically_normal();
}

} // namespace

std::string LegacyTruncate127(const std::string& text) {
    if (text.size() < 128)
        return text;
    return text.substr(0, 127);
}

bool RealFs::exists(const std::string& absolute) const {
    std::error_code error;
    return std::filesystem::exists(absolute, error);
}

bool RealFs::isDirectory(const std::string& absolute) const {
    std::error_code error;
    return std::filesystem::is_directory(absolute, error);
}

Verdict AcceptText(const std::string& text) {
    Verdict verdict;
    if (text.empty()) {
        verdict.message = "The recording path is empty.";
        return verdict;
    }
    if (text.find('\0') != std::string::npos) {
        verdict.message = "The recording path contains a null character and was not shortened or used.";
        return verdict;
    }
    verdict.ok = true;
    verdict.text = text;
    return verdict;
}

Verdict MakeAbsolute(const std::string& text, const std::filesystem::path& base) {
    Verdict verdict = AcceptText(text);
    if (!verdict.ok)
        return verdict;
    try {
        if (base.empty()) {
            verdict.ok = false;
            verdict.message = "The recording path has no folder to start from.";
            return verdict;
        }
        verdict.absolute = NormalAbsolute(text, base).string();
        if (verdict.absolute.empty()) {
            verdict.ok = false;
            verdict.message = "The recording path could not be used. It was not shortened.";
        }
    } catch (const std::exception& failure) {
        verdict.ok = false;
        verdict.absolute.clear();
        verdict.message = std::string("The recording path could not be used. It was not shortened. ") + failure.what();
    }
    return verdict;
}

StartDecision DecideStart(const std::string& text, const FsView& fs, const std::filesystem::path& base) {
    StartDecision decision;
    const Verdict path = MakeAbsolute(text, base);
    decision.absolute = path.absolute;
    decision.text = path.text;
    if (!path.ok) {
        decision.kind = StartKind::Refuse;
        decision.message = path.message;
        return decision;
    }
    if (fs.isDirectory(path.absolute)) {
        decision.kind = StartKind::Refuse;
        decision.message = "The recording path is a directory. Nothing was written.";
        return decision;
    }
    const std::filesystem::path parent = std::filesystem::path(path.absolute).parent_path();
    if (parent.empty() || !fs.isDirectory(parent.string())) {
        decision.kind = StartKind::Refuse;
        decision.message = "The folder for the recording does not exist. Nothing was written.";
        return decision;
    }
    if (fs.exists(path.absolute)) {
        decision.kind = StartKind::Ask;
        decision.message = "File '" + path.absolute + "' already exists.";
        return decision;
    }
    decision.kind = StartKind::Start;
    return decision;
}

ConfirmDecision ConfirmOverwrite(const std::string& currentText,
                                 const std::string& approvedText,
                                 const std::string& approvedAbsolute,
                                 const std::filesystem::path& base) {
    ConfirmDecision decision;
    if (approvedAbsolute.empty() || approvedText.empty()) {
        decision.message = "There is no overwrite waiting. Nothing was written.";
        return decision;
    }
    const Verdict current = MakeAbsolute(currentText, base);
    if (!current.ok) {
        decision.message = current.message;
        return decision;
    }
    if (currentText != approvedText || current.absolute != approvedAbsolute) {
        decision.message = "The recording name changed, so that overwrite was not used. Nothing was written.";
        return decision;
    }
    decision.kind = ConfirmKind::Replace;
    decision.absolute = approvedAbsolute;
    return decision;
}

ExtensionResult WithExtension(const std::string& text, const std::string& extension) {
    ExtensionResult result;
    const Verdict accepted = AcceptText(text);
    if (!accepted.ok) {
        result.message = accepted.message;
        return result;
    }
    if (extension.empty() || extension.find('.') != std::string::npos || extension.find('/') != std::string::npos
        || extension.find('\\') != std::string::npos || extension.find('\0') != std::string::npos) {
        result.message = "The recording extension could not be applied. The path was not shortened.";
        return result;
    }
    std::string name = text;
    const auto slash = name.find_last_of("/\\");
    const auto dot = name.find_last_of('.');
    if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
        name.erase(dot);
    name.push_back('.');
    name += extension;
    result.ok = true;
    result.text = std::move(name);
    return result;
}

OverwritePrompt::OverwritePrompt(std::string text)
    : m_text(std::move(text)) {
    if (m_text.capacity() < 1024)
        m_text.reserve(1024);
}

void OverwritePrompt::setText(std::string text) {
    m_text = std::move(text);
}

StartDecision OverwritePrompt::request(const FsView& fs, const std::filesystem::path& base) {
    m_asking = false;
    m_approvedAbsolute.clear();
    m_approvedText.clear();
    const StartDecision decision = DecideStart(m_text, fs, base);
    if (decision.kind == StartKind::Ask) {
        m_asking = true;
        m_approvedAbsolute = decision.absolute;
        m_approvedText = decision.text;
    }
    return decision;
}

ConfirmDecision OverwritePrompt::confirm(const std::filesystem::path& base) {
    if (!m_asking) {
        ConfirmDecision refused;
        refused.message = "There is no overwrite waiting. Nothing was written.";
        return refused;
    }
    const std::string approvedText = m_approvedText;
    const std::string approvedAbsolute = m_approvedAbsolute;
    m_asking = false;
    m_approvedAbsolute.clear();
    m_approvedText.clear();
    return ConfirmOverwrite(m_text, approvedText, approvedAbsolute, base);
}

void OverwritePrompt::cancel() {
    m_asking = false;
    m_approvedAbsolute.clear();
    m_approvedText.clear();
}

namespace {

// Same as ExclusiveCreate, and also returns the errno of the failing call, captured
// before anything else can overwrite it.
bool ExclusiveCreateWithCode(const std::string& path, std::string& error, int& code) {
    code = 0;
    error.clear();
    if (path.empty() || path.find('\0') != std::string::npos) {
        code = EINVAL;
        error = "Could not create the unfinished recording. The path was not shortened.";
        return false;
    }
    const int fd = ::open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0644);
    if (fd < 0) {
        code = errno;
        error = std::string("Could not create the unfinished recording: ") + std::strerror(code);
        return false;
    }
    if (::close(fd) < 0) {
        code = errno;
        error = std::string("Could not create the unfinished recording: ") + std::strerror(code);
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        return false;
    }
    return true;
}

} // namespace

bool ExclusiveCreate(const std::string& path, std::string& error) {
    int code = 0;
    return ExclusiveCreateWithCode(path, error, code);
}

PartialResult CreatePartial(const std::string& absoluteTarget, bool replace, const std::string& approvedAbsolute) {
    PartialResult result;
    const Verdict target = AcceptText(absoluteTarget);
    if (!target.ok) {
        result.message = target.message;
        return result;
    }
    if (replace && approvedAbsolute != absoluteTarget) {
        result.message = "Refusing to replace a file that was not approved. Nothing was written.";
        return result;
    }
    const std::filesystem::path targetPath(absoluteTarget);
    std::filesystem::path parent = targetPath.parent_path();
    if (parent.empty())
        parent = ".";
    std::error_code directoryError;
    if (!std::filesystem::is_directory(parent, directoryError)) {
        result.message = "The folder for the recording does not exist. Nothing was written.";
        return result;
    }

    const std::string filename = targetPath.filename().string();
    std::string stem = filename;
    std::string extension;
    const auto dot = filename.find_last_of('.');
    if (dot != std::string::npos && dot != 0) {
        stem = filename.substr(0, dot);
        extension = filename.substr(dot);
    }

    std::string lastError = "Could not create the unfinished recording.";
    for (int attempt = 0; attempt < 100; ++attempt) {
        const unsigned long long serial = g_partialSerial.fetch_add(1, std::memory_order_relaxed);
        const std::string partialName = stem + ".partial-" + std::to_string(static_cast<long long>(::getpid()))
            + "-" + std::to_string(serial) + extension;
        const std::filesystem::path partialPath = parent / partialName;
        std::string createError;
        int createCode = 0;
        if (ExclusiveCreateWithCode(partialPath.string(), createError, createCode)) {
            result.ok = true;
            result.partial.live = true;
            result.partial.target = absoluteTarget;
            result.partial.partialPath = partialPath.string();
            result.partial.replace = replace;
            result.partial.approved = approvedAbsolute;
            return result;
        }
        lastError = createError;
        if (createCode != EEXIST)
            break;
    }
    result.message = lastError + " The previous file was left unchanged.";
    return result;
}

PublishResult Publish(Partial& partial, PublishFault fault) {
    PublishResult result;
    if (!partial.live || partial.partialPath.empty() || partial.target.empty()) {
        result.message = "There is no unfinished recording to save.";
        return result;
    }

    const int fd = ::open(partial.partialPath.c_str(), O_RDONLY);
    if (fd < 0) {
        result.message = "Could not finish the recording file: " + ErrnoText();
        return result;
    }
    while (::fsync(fd) < 0) {
        if (errno == EINTR)
            continue;
        const std::string error = ErrnoText();
        ::close(fd);
        result.message = "Could not finish the recording file: " + error;
        return result;
    }
    if (::close(fd) < 0) {
        result.message = "Could not finish the recording file: " + ErrnoText();
        return result;
    }

    if (partial.replace) {
        if (partial.approved != partial.target) {
            result.message = "Refusing to replace a file that was not approved.";
            return result;
        }
        if (std::rename(partial.partialPath.c_str(), partial.target.c_str()) != 0) {
            result.message = "Could not replace the recording: " + ErrnoText();
            return result;
        }
    } else {
        static const char* kExists =
            "The recording was not saved because the destination already exists and overwrite was not approved.";
        int linkCode = 0;
        if (fault != PublishFault::None)
            linkCode = EPERM;
        else if (::link(partial.partialPath.c_str(), partial.target.c_str()) != 0)
            linkCode = errno;
        if (linkCode == EEXIST) {
            result.message = kExists;
            return result;
        }
        if (linkCode != 0) {
            // This drive cannot hard link (FAT, exFAT, some network drives). A
            // no-replace rename still never touches an existing file.
            int renameCode = 0;
            if (fault == PublishFault::LinkAndNoReplaceFail)
                renameCode = EINVAL;
            else if (::renameat2(AT_FDCWD, partial.partialPath.c_str(), AT_FDCWD, partial.target.c_str(),
                                 RENAME_NOREPLACE) != 0)
                renameCode = errno;
            if (renameCode == EEXIST) {
                result.message = kExists;
                return result;
            }
            if (renameCode != 0) {
                result.message = std::string("Could not move the finished recording into place on this drive without "
                                             "risking an existing file (")
                    + std::strerror(linkCode) + ", then " + std::strerror(renameCode) + ")";
                return result;
            }
            partial.live = false;
            result.ok = true;
            result.published = true;
            result.message = SavedMessage(partial.target);
            return result;
        }
        if (::unlink(partial.partialPath.c_str()) != 0) {
            // link() already put the finished bytes on the target. Say so, and
            // keep the extra partial name visible.
            partial.live = false;
            result.ok = true;
            result.published = true;
            result.message = SavedMessage(partial.target) + " The unfinished copy is still at " + partial.partialPath + ".";
            return result;
        }
    }

    partial.live = false;
    result.ok = true;
    result.published = true;
    result.message = SavedMessage(partial.target);
    return result;
}

DiscardResult Discard(Partial& partial, DiscardFault fault) {
    DiscardResult result;
    if (!partial.live)
        return result;
    result.partialPath = partial.partialPath;
    bool removed = false;
    if (fault != DiscardFault::RemoveFails && !partial.partialPath.empty()) {
        std::error_code error;
        removed = std::filesystem::remove(partial.partialPath, error) && !error;
    }
    result.removed = removed;
    if (removed) {
        result.message = "The unfinished recording was removed.";
        partial.live = false;
        partial.partialPath.clear();
        result.partialPath.clear();
    } else {
        result.message = "The unfinished recording is still at " + result.partialPath + ".";
        // Keep the partial name. The target was not touched.
        partial.live = false;
    }
    return result;
}

std::string SavedMessage(const std::string& absolutePath) {
    return "Recording saved to " + absolutePath;
}

std::string FailedMessage(const std::string& reason, const DiscardResult& discarded) {
    std::string message = "Recording failed: " + reason + ". ";
    if (discarded.removed || discarded.partialPath.empty())
        message += "The previous file was left unchanged, and the unfinished recording was removed.";
    else
        message += "The previous file was left unchanged. The unfinished recording is still at " + discarded.partialPath + ".";
    return message;
}

} // namespace RecordingTarget
