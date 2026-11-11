#include "CaptureDeviceList.h"

#include <map>

uint64_t HashDeviceId(const void* bytes, size_t size) {
    // FNV-1a, 64-bit. Stable for a backend id blob. Not a security hash.
    uint64_t hash = 14695981039346656037ull;
    const auto* data = static_cast<const unsigned char*>(bytes);
    for (size_t i = 0; i < size; ++i) {
        hash ^= static_cast<uint64_t>(data[i]);
        hash *= 1099511628211ull;
    }
    return hash;
}

std::vector<CaptureDeviceEntry> BuildCaptureDeviceEntries(
    const std::vector<std::string>& names,
    const std::vector<uint64_t>& idHashes) {
    std::vector<CaptureDeviceEntry> entries;
    entries.reserve(names.size());
    std::map<std::string, int> seen;
    for (size_t i = 0; i < names.size(); ++i) {
        const int occurrence = ++seen[names[i]];
        CaptureDeviceEntry entry;
        entry.index = static_cast<int>(i);
        entry.idHash = (i < idHashes.size()) ? idHashes[i] : 0;
        entry.display = names[i];
        if (occurrence > 1) {
            entry.display += " (" + std::to_string(occurrence) + ")";
        }
        entry.selectable = entry.display + "##" + std::to_string(entry.index);
        entries.push_back(std::move(entry));
    }
    return entries;
}

int CaptureDeviceIndexForRow(int row, int entryCount) {
    if (row < 0 || row >= entryCount) {
        return -1;
    }
    return row;
}
