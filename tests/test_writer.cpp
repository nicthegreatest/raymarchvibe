#include "check.h"

#include "Utils.h"

#include <filesystem>
#include <fstream>
#include <set>
#include <string>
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

std::set<std::string> TempNames(const std::filesystem::path& directory) {
    std::set<std::string> names;
    std::error_code error;
    for (const auto& entry : std::filesystem::directory_iterator(directory, error)) {
        const std::string name = entry.path().filename().string();
        if (name.find(".rmvtmp-") != std::string::npos)
            names.insert(name);
    }
    return names;
}

class ModeRestore {
public:
    ModeRestore(std::filesystem::path path, std::filesystem::perms mode)
        : m_path(std::move(path)), m_mode(mode) {}

    ~ModeRestore() {
        std::error_code error;
        std::filesystem::permissions(m_path, m_mode, error);
    }

private:
    std::filesystem::path m_path;
    std::filesystem::perms m_mode;
};

void ExpectUnchanged(const std::filesystem::path& file, const std::string& previous, const std::string& error, bool wrote, const std::set<std::string>& tempsBefore) {
    CHECK(!wrote);
    CHECK(!error.empty());
    CHECK(error.find("unchanged") != std::string::npos);
    CHECK(ReadFile(file) == previous);
    CHECK(TempNames(file.parent_path()) == tempsBefore);
}

} // namespace

void TestWriter() {
    const std::filesystem::path root = std::filesystem::temp_directory_path() / ("raymarchvibe-p1-" + std::to_string(static_cast<long long>(::getpid())));
    std::error_code removeError;
    std::filesystem::remove_all(root, removeError);
    std::filesystem::create_directories(root);

    const std::filesystem::path file = root / "scene.json";
    const std::string previous = "previous-good\n";
    {
        std::ofstream seed(file, std::ios::binary);
        seed << previous;
    }
    const std::filesystem::path planted = root / "keep-me.rmvtmp-manual";
    {
        std::ofstream seed(planted, std::ios::binary);
        seed << "keep";
    }

    const std::string replacement = "round-trip-scene\n";
    std::string error;
    const bool wrote = Utils::WriteFileAtomically(file, replacement, error);
    CHECK(wrote);
    CHECK(error.empty());
    CHECK(ReadFile(file) == replacement);
    CHECK(ReadFile(planted) == "keep");
    CHECK(TempNames(root) == std::set<std::string>{"keep-me.rmvtmp-manual"});

    {
        std::ofstream seed(file, std::ios::binary);
        seed << previous;
    }

    const Utils::AtomicWriteFault faults[] = {
        Utils::AtomicWriteFault::Create,
        Utils::AtomicWriteFault::Write,
        Utils::AtomicWriteFault::Flush,
        Utils::AtomicWriteFault::Close,
        Utils::AtomicWriteFault::Replace
    };
    for (Utils::AtomicWriteFault fault : faults) {
        bool dirty = true;
        const std::set<std::string> tempsBefore = TempNames(root);
        std::string faultError;
        const bool ok = Utils::WriteFileAtomically(file, "should-not-land\n", faultError, fault);
        if (ok)
            dirty = false;
        ExpectUnchanged(file, previous, faultError, ok, tempsBefore);
        CHECK(dirty);
        CHECK(ReadFile(planted) == "keep");
    }

    const std::filesystem::path missingParent = root / "missing-parent" / "scene.json";
    std::string missingError;
    const bool missingOk = Utils::WriteFileAtomically(missingParent, "new\n", missingError);
    CHECK(!missingOk);
    CHECK(missingError.find("Directory does not exist") != std::string::npos);
    CHECK(!std::filesystem::exists(missingParent));
    CHECK(ReadFile(file) == previous);

    const std::filesystem::path notDirectory = root / "not-a-directory";
    {
        std::ofstream seed(notDirectory, std::ios::binary);
        seed << "file-not-dir";
    }
    std::string notDirError;
    const bool notDirOk = Utils::WriteFileAtomically(notDirectory / "scene.json", "new\n", notDirError);
    CHECK(!notDirOk);
    CHECK(notDirError.find("Directory does not exist") != std::string::npos);
    CHECK(ReadFile(notDirectory) == "file-not-dir");

    std::string emptyError;
    const bool emptyOk = Utils::WriteFileAtomically({}, "new\n", emptyError);
    CHECK(!emptyOk);
    CHECK(!emptyError.empty());

    if (::geteuid() != 0) {
        const std::filesystem::path locked = root / "locked";
        std::filesystem::create_directory(locked);
        const std::filesystem::path lockedFile = locked / "scene.json";
        {
            std::ofstream seed(lockedFile, std::ios::binary);
            seed << previous;
        }
        const std::filesystem::perms original = std::filesystem::status(locked).permissions();
        ModeRestore restore(locked, original);
        std::filesystem::permissions(
            locked,
            std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec |
                std::filesystem::perms::group_read | std::filesystem::perms::group_exec |
                std::filesystem::perms::others_read | std::filesystem::perms::others_exec);
        std::string lockedError;
        const bool lockedOk = Utils::WriteFileAtomically(lockedFile, "should-not-land\n", lockedError);
        CHECK(!lockedOk);
        CHECK(!lockedError.empty());
        CHECK(ReadFile(lockedFile) == previous);
    }

    std::filesystem::remove_all(root, removeError);
}
