#pragma once
#include <cstdint>
#include <memory>

// RAWINPUT additional information is 32-bit even in a 64-bit process.
inline constexpr std::uint32_t PhysicalInputOwnEventTag=0x4F565244;

struct PhysicalInputSnapshot {
    std::uint64_t generation=0;
    std::uint64_t lastActivityMs=0;
    bool held=false;
    bool ready=false;
};

// A passive, process-local observer. It never captures or suppresses Windows input.
class PhysicalInput {
    struct Impl;
    std::unique_ptr<Impl> impl_;
public:
    PhysicalInput() noexcept;
    ~PhysicalInput();
    PhysicalInput(const PhysicalInput&)=delete;
    PhysicalInput& operator=(const PhysicalInput&)=delete;
    PhysicalInputSnapshot snapshot() const noexcept;
    bool keyHeld(unsigned virtualKey) const noexcept;
    // Clear missed releases after a desktop switch, retaining keys still down.
    void resetHeld() noexcept;
};

// Offline observer/state checks; does not inject mouse or keyboard input.
int physicalInputSelfTest();
