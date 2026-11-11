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
    std::cout << Checks().passed << " passed, " << Checks().failed << " failed\n";
    return Checks().failed == 0 ? 0 : 1;
}
