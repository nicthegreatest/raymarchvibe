#pragma once

#include <cstdint>
#include <string>
#include <vector>

// One enumerated capture endpoint. `display` is what the user reads.
// `selectable` is the ImGui id (`display##index`), so two devices that share
// a name do not share a widget id. Selection uses `index`, never the label.

struct CaptureDeviceEntry {
    std::string display;
    std::string selectable;
    uint64_t idHash = 0;
    int index = 0;
};

uint64_t HashDeviceId(const void* bytes, size_t size);

std::vector<CaptureDeviceEntry> BuildCaptureDeviceEntries(
    const std::vector<std::string>& names,
    const std::vector<uint64_t>& idHashes);

// The row that was clicked, or -1 when the row is outside the list.
int CaptureDeviceIndexForRow(int row, int entryCount);
