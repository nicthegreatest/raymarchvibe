#include "check.h"

#include <iostream>

void TestGraph();
void TestScene();
void TestWriter();
void TestEditor();
void TestShadertoy();
void TestRecordingSession();
void TestInputOwnership();
void TestTimelineModel();
void TestPopupTarget();
void TestShaderPhase4();
void TestRecordingPhase5();
void TestAudioPhase6();
void TestShaderClock();
void TestShaderPreprocess();
void TestTransitionCache();
void TestFramebufferAlloc();
void TestPerformLayout();
void TestOutputWindow();
void TestPerformSliderControls();
void TestSliderGroups();
void TestSliderKeybinds();
void TestSliderGlide();
void TestMidiMap();
void TestColourDial();
void TestPlaylist();
void TestTextures();

int main() {
    TestGraph();
    TestScene();
    TestWriter();
    TestEditor();
    TestShadertoy();
    TestRecordingSession();
    TestInputOwnership();
    TestTimelineModel();
    TestPopupTarget();
    TestShaderPhase4();
    TestRecordingPhase5();
    TestAudioPhase6();
    TestShaderClock();
    TestShaderPreprocess();
    TestTransitionCache();
    TestFramebufferAlloc();
    TestPerformLayout();
    TestOutputWindow();
    TestPerformSliderControls();
    TestSliderGroups();
    TestSliderKeybinds();
    TestSliderGlide();
    TestMidiMap();
    TestColourDial();
    TestPlaylist();
    TestTextures();
    std::cout << Checks().passed << " passed, " << Checks().failed << " failed\n";
    return Checks().failed == 0 ? 0 : 1;
}
