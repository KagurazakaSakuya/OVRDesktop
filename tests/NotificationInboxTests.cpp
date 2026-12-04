#include "../src/NotificationState.h"
#include <iostream>
#include <stdexcept>
namespace { int checks=0; }
void require(bool value,const char* message) {
    ++checks;
    if(!value) throw std::runtime_error(message);
}
#include "NotificationPerformanceTests.h"
int main() {
    try { testNotificationPerformance(); std::cout << "PASS: " << checks << " notification freshness, inventory, and wake checks.\n"; return 0; }
    catch(const std::exception& error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
