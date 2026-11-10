#include "check.h"

#include <iostream>

void TestGraph();
void TestScene();
void TestWriter();
void TestEditor();
void TestShadertoy();
void TestRecordingSession();

int main() {
    TestGraph();
    TestScene();
    TestWriter();
    TestEditor();
    TestShadertoy();
    TestRecordingSession();
    std::cout << Checks().passed << " passed, " << Checks().failed << " failed\n";
    return Checks().failed == 0 ? 0 : 1;
}
