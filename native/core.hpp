#pragma once
#include <windows.h>
#include <dinput.h>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace fex {
// Effect IDs are part of our OEM registry contract; they are not GUID indices.
enum class Kind : DWORD { Constant = 1, Ramp, Square, Sine, Triangle, SawUp, SawDown, Spring, Damper, Inertia, Friction, Custom };
using Packet = std::array<unsigned char, 8>;
constexpr Packet stop_packet{0, 0x13, 0, 0, 0, 0, 0, 0};
constexpr Packet autocenter_off{0, 0xfe, 3, 0, 0, 0, 0, 0};
Packet force_packet(int level) noexcept;

struct Spec {
    Kind kind = Kind::Constant;
    DWORD duration = 0, delay = 0, gain = 10000, period = 0, phase = 0, sample_period = 0;
    LONG magnitude = 0, offset = 0, end = 0;
    double direction = 1;
    bool envelope = false;
    DIENVELOPE shape{};
    DICONDITION condition{};
    std::shared_ptr<const std::vector<LONG>> custom;
    DWORD custom_period = 0;
};
struct Kinematics { double position = 0, velocity = 0, acceleration = 0; bool valid = false; };
class Motion {
public:
    Kinematics update(std::uint64_t now, double position, bool fresh) noexcept;
    void reset() noexcept { *this = {}; }
private:
    Kinematics value_{};
    std::uint64_t time_ = 0;
};
HRESULT parse_effect(DWORD kind, const DIEFFECT* effect, Spec& out) noexcept;
double value_at(const Spec& spec, std::uint64_t elapsed_us, const Kinematics& input = {}) noexcept;

struct Slot {
    DWORD id = 0;
    Spec spec{};
    bool running = false;
    DWORD iterations = 1;
    std::uint64_t started = 0;
    bool has_sample = false;
    std::uint64_t sample_bin = 0;
    double held_value = 0;
};

class Engine {
public:
    static constexpr std::size_t capacity = 32;
    HRESULT download(DWORD* id, const Spec& spec, DWORD flags, std::uint64_t now) noexcept;
    HRESULT start(DWORD id, DWORD flags, DWORD iterations, std::uint64_t now) noexcept;
    HRESULT stop(DWORD id) noexcept;
    HRESULT destroy(DWORD id) noexcept;
    HRESULT command(DWORD command, std::uint64_t now) noexcept;
    HRESULT status(DWORD id, DWORD* flags) const noexcept;
    int sample(std::uint64_t now, int limit, const Kinematics& input = {}) noexcept;
    DWORD state() const noexcept;
    DWORD load() const noexcept;
    void reset() noexcept;
    DWORD gain = 10000;
private:
    Slot* find(DWORD id) noexcept;
    std::array<Slot, capacity> slots_{};
    DWORD next_ = 1;
    bool paused_ = false, actuators_ = true;
    std::uint64_t pause_at_ = 0;
};
}
