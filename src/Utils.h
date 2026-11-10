#ifndef UTILS_H
#define UTILS_H

#include <filesystem>
#include <string>
#include <string_view>

namespace Utils {

    // Trims leading and trailing whitespace from a string.
    // str: The string to trim.
    // Returns the trimmed string.
    std::string Trim(const std::string& str);

    // Which stage of an atomic replace should fail. None is the production path.
    // Tests inject a stage. The destination's previous bytes stay in place on every failure.
    enum class AtomicWriteFault {
        None,
        Create,
        Write,
        Flush,
        Close,
        Replace
    };

    // Writes `contents` to a unique sibling temporary file, then renames it onto `destination`.
    // The destination is not opened until the temporary file has been written, flushed, and closed.
    // Only the temporary file created by this call is removed after a failure.
    bool WriteFileAtomically(const std::filesystem::path& destination,
                             std::string_view contents,
                             std::string& error,
                             AtomicWriteFault fault = AtomicWriteFault::None);

} // namespace Utils

#endif // UTILS_H
