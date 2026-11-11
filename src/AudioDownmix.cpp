#include "AudioDownmix.h"

// The downmix used by the audio callback is inline in the header so that call
// does not go through an extra translation unit. This file is what puts the
// helper on the app and test link lines.
namespace {
int AudioDownmixTranslationUnit() {
    return static_cast<int>(sizeof(float));
}
}  // namespace

int AudioDownmixObjectFileIsLinked() {
    return AudioDownmixTranslationUnit();
}
