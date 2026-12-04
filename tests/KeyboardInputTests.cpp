#include "../src/KeyboardInput.h"
#include <iostream>
namespace { int checks=0; }
void require(bool value,const char* message) { ++checks; if(!value) throw std::runtime_error(message); }
void expectNear(float actual,float expected,const char* message) { require(std::abs(actual-expected)<.002f,message); }
// This test binary has no path to SendInput or the elevated input helper.
UINT sendDesktopInput(UINT,INPUT*,int) { throw std::runtime_error("Keyboard regression attempted real desktop input"); }
#include "InteractionTests.h"
#include "DualKeyboardTests.h"
int main() {
    try {
        testCustomKeyboard(); testDualKeyboardInput();
        std::cout << "PASS: " << checks << " keyboard checks (full layout, dual hands, geometry, real hold/repeat and release)\n";
        return 0;
    } catch(const std::exception& error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
