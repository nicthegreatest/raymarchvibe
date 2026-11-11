#include "LoadedMediaView.h"

std::string AudioDisplayName(const std::string& path) {
    if (path.empty()) {
        return "";
    }
    const size_t slash = path.find_last_of("/\\");
    if (slash == std::string::npos) {
        return path;
    }
    return path.substr(slash + 1);
}

NowPlayingText DescribeNowPlaying(const LoadedMediaView& media, const char* draftPath) {
    NowPlayingText text;
    if (!media.loaded || media.displayName.empty()) {
        text.title = "No file";
        text.hasTitle = false;
        text.draftDiffers = false;
        return text;
    }
    text.title = media.displayName;
    text.hasTitle = true;
    const std::string draft = (draftPath != nullptr) ? draftPath : "";
    text.draftDiffers = draft != media.path;
    return text;
}
