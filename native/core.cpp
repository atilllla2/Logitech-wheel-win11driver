#include "core.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace fex {
Packet force_packet(int level) noexcept {
    level = std::clamp(level, -128, 127);
    if (!level) return stop_packet;
    return {0, 0x11, 8, static_cast<unsigned char>(level + 128), 128, 0, 0, 0};
}

HRESULT parse_effect(DWORD kind, const DIEFFECT* e, Spec& out) noexcept {
    if (!e || (e->dwSize != sizeof(DIEFFECT) && e->dwSize != sizeof(DIEFFECT_DX5))) return E_INVALIDARG;
    if (kind < 1 || kind > 12) return DIERR_UNSUPPORTED;
    const bool condition = kind >= 8 && kind <= 11;
    if (e->cAxes < 1 || e->cAxes > 2 || !e->rgdwAxes ||
        e->dwGain > 10000 || !e->lpvTypeSpecificParams) return E_INVALIDARG;
    // The effect-driver callback receives object IDs, even when the game used offsets.
    // Games may pair X with any other input axis (FH5 uses instance 2).
    // Accept the vector, but apply only its X component to the steering motor.
    DWORD steering = 2;
    for (DWORD i = 0; i < e->cAxes; ++i) {
        const auto axis = e->rgdwAxes[i];
        const auto instance = DIDFT_GETINSTANCE(axis);
        if (!(axis & DIDFT_AXIS)) return E_INVALIDARG;
        if (i && instance == DIDFT_GETINSTANCE(e->rgdwAxes[0])) return E_INVALIDARG;
        if (!instance) steering = i;
    }
    if (steering == 2) return DIERR_UNSUPPORTED;
    if (e->dwTriggerButton != DIEB_NOTRIGGER) return DIERR_UNSUPPORTED;
    Spec s{};
    s.kind = static_cast<Kind>(kind);
    s.duration = e->dwDuration;
    s.delay = e->dwSize == sizeof(DIEFFECT) ? e->dwStartDelay : 0;
    s.gain = e->dwGain;
    s.sample_period = e->dwSamplePeriod;
    const bool shared_condition = condition && e->cbTypeSpecificParams == sizeof(DICONDITION);
    if (!condition || (shared_condition && e->cAxes == 2)) {
        if (!e->rglDirection) return E_INVALIDARG;
        const auto coordinates = e->dwFlags & (DIEFF_CARTESIAN | DIEFF_POLAR | DIEFF_SPHERICAL);
        if (coordinates == DIEFF_CARTESIAN) {
            double norm = 0;
            for (DWORD i = 0; i < e->cAxes; ++i) {
                const double component = e->rglDirection[i];
                norm += component * component;
            }
            s.direction = norm ? e->rglDirection[steering] / std::sqrt(norm) : 0;
        } else if (e->cAxes == 2 && (coordinates == DIEFF_POLAR || coordinates == DIEFF_SPHERICAL)) {
            const LONG angle = e->rglDirection[0];
            if (angle < 0 || angle >= 36000 || e->rglDirection[1] != 0) return E_INVALIDARG;
            const double radians = angle * std::numbers::pi / 18000.0;
            s.direction = coordinates == DIEFF_POLAR ?
                (steering == 0 ? std::sin(radians) : -std::cos(radians)) :
                (steering == 0 ? std::cos(radians) : std::sin(radians));
            if (std::abs(s.direction) < 1e-12) s.direction = 0;
        } else return E_INVALIDARG;
    }
    if (condition) {
        if ((!shared_condition && e->cbTypeSpecificParams != e->cAxes * sizeof(DICONDITION)) || e->lpEnvelope) return E_INVALIDARG;
        s.condition = static_cast<const DICONDITION*>(e->lpvTypeSpecificParams)[shared_condition ? 0 : steering];
        const auto& p = s.condition;
        if (p.lOffset < -10000 || p.lOffset > 10000 || p.lDeadBand < 0 || p.lDeadBand > 10000 ||
            p.lPositiveCoefficient < -10000 || p.lPositiveCoefficient > 10000 ||
            p.lNegativeCoefficient < -10000 || p.lNegativeCoefficient > 10000 ||
            p.dwPositiveSaturation > 10000 || p.dwNegativeSaturation > 10000) return E_INVALIDARG;
    } else if (s.kind == Kind::Custom) {
        if (e->cbTypeSpecificParams != sizeof(DICUSTOMFORCE)) return E_INVALIDARG;
        const auto& p = *static_cast<const DICUSTOMFORCE*>(e->lpvTypeSpecificParams);
        if (p.cChannels != 1 || !p.dwSamplePeriod || !p.cSamples || p.cSamples > 4096 || !p.rglForceData) return E_INVALIDARG;
        for (DWORD i = 0; i < p.cSamples; ++i) if (p.rglForceData[i] < -10000 || p.rglForceData[i] > 10000) return E_INVALIDARG;
        try { s.custom = std::make_shared<const std::vector<LONG>>(p.rglForceData, p.rglForceData + p.cSamples); }
        catch (...) { return E_OUTOFMEMORY; }
        s.custom_period = p.dwSamplePeriod;
    } else if (s.kind == Kind::Constant) {
        if (e->cbTypeSpecificParams != sizeof(DICONSTANTFORCE)) return E_INVALIDARG;
        s.magnitude = static_cast<const DICONSTANTFORCE*>(e->lpvTypeSpecificParams)->lMagnitude;
    } else if (s.kind == Kind::Ramp) {
        if (e->cbTypeSpecificParams != sizeof(DIRAMPFORCE) || s.duration == INFINITE) return E_INVALIDARG;
        const auto& p = *static_cast<const DIRAMPFORCE*>(e->lpvTypeSpecificParams);
        s.magnitude = p.lStart; s.end = p.lEnd;
    } else {
        if (e->cbTypeSpecificParams != sizeof(DIPERIODIC)) return E_INVALIDARG;
        const auto& p = *static_cast<const DIPERIODIC*>(e->lpvTypeSpecificParams);
        if (p.dwMagnitude > 10000 || p.dwPhase >= 36000 || p.dwPeriod == 0) return E_INVALIDARG;
        s.magnitude = static_cast<LONG>(p.dwMagnitude); s.offset = p.lOffset;
        s.phase = p.dwPhase; s.period = p.dwPeriod;
    }
    if (s.magnitude < -10000 || s.magnitude > 10000 || s.end < -10000 || s.end > 10000 ||
        s.offset < -10000 || s.offset > 10000) return E_INVALIDARG;
    if (e->lpEnvelope) {
        const auto& p = *e->lpEnvelope;
        if (p.dwSize != sizeof(DIENVELOPE) || p.dwAttackLevel > 10000 || p.dwFadeLevel > 10000) return E_INVALIDARG;
        s.envelope = true; s.shape = p;
    }
    out = s;
    return S_OK;
}

double value_at(const Spec& s, std::uint64_t t, const Kinematics& input) noexcept {
    if (s.sample_period) t -= t % s.sample_period;
    double amplitude = static_cast<double>(s.magnitude), wave = 1.0;
    if (s.kind >= Kind::Spring && s.kind <= Kind::Friction) {
        if (!input.valid) return 0;
        double signal = s.kind == Kind::Spring ? input.position :
            (s.kind == Kind::Inertia ? input.acceleration : input.velocity);
        const auto& c = s.condition;
        // A shared condition acts along its direction, then projects back to X.
        // Per-axis conditions retain direction=1 and select the steering entry.
        signal = signal * s.direction - c.lOffset;
        if (std::abs(signal) <= c.lDeadBand) return 0;
        const bool positive = signal > 0;
        const double displacement = signal - (positive ? c.lDeadBand : -c.lDeadBand);
        const LONG coefficient = positive ? c.lPositiveCoefficient : c.lNegativeCoefficient;
        const double force = coefficient * (s.kind == Kind::Friction ? (positive ? 1.0 : -1.0) : displacement / 10000.0);
        // Saturation is selected by the side of the metric, not force polarity.
        const double saturation = positive ? c.dwPositiveSaturation : c.dwNegativeSaturation;
        return std::clamp(force, -saturation, saturation) * s.direction * s.gain / 10000.0;
    } else if (s.kind == Kind::Custom) {
        if (!s.custom || s.custom->empty() || !s.custom_period) return 0;
        amplitude = (*s.custom)[static_cast<std::size_t>((t / s.custom_period) % s.custom->size())];
    } else if (s.kind == Kind::Ramp) {
        amplitude += (static_cast<double>(s.end) - amplitude) *
            std::min(1.0, static_cast<double>(t) / std::max<DWORD>(1, s.duration));
    } else if (s.kind != Kind::Constant) {
        const double phase = std::fmod(static_cast<double>(t % s.period) / s.period + s.phase / 36000.0, 1.0);
        switch (s.kind) {
        case Kind::Square: wave = phase < 0.5 ? 1 : -1; break;
        case Kind::Sine: wave = std::sin(phase * 2 * std::numbers::pi); break;
        case Kind::Triangle: wave = 4 * std::abs(phase - 0.5) - 1; break;
        case Kind::SawUp: wave = 2 * phase - 1; break;
        case Kind::SawDown: wave = 1 - 2 * phase; break;
        default: break;
        }
    }
    if (s.envelope) {
        const double sign = amplitude < 0 ? -1 : 1;
        double envelope = std::abs(amplitude);
        if (s.shape.dwAttackTime && t < s.shape.dwAttackTime) {
            envelope = s.shape.dwAttackLevel + (envelope - s.shape.dwAttackLevel) *
                static_cast<double>(t) / s.shape.dwAttackTime;
        }
        if (s.duration != INFINITE && s.shape.dwFadeTime && t < s.duration && s.duration - t < s.shape.dwFadeTime) {
            const double fade = s.shape.dwFadeLevel + (std::abs(amplitude) - s.shape.dwFadeLevel) *
                static_cast<double>(s.duration - t) / s.shape.dwFadeTime;
            envelope = std::min(envelope, fade);
        }
        amplitude = sign * envelope;
    }
    return std::clamp((amplitude * wave + s.offset) * s.direction * s.gain / 10000.0, -10000.0, 10000.0);
}

Slot* Engine::find(DWORD id) noexcept {
    if (id) for (auto& s : slots_) if (s.id == id) return &s;
    return nullptr;
}
HRESULT Engine::download(DWORD* id, const Spec& spec, DWORD flags, std::uint64_t now) noexcept {
    if (!id || (flags & ~(DIEP_ALLPARAMS | DIEP_START | DIEP_NORESTART))) return E_INVALIDARG;
    Slot* slot = find(*id);
    if (*id && !slot) return DIERR_NOTDOWNLOADED;
    if (!slot) {
        for (auto& s : slots_) if (!s.id) { slot = &s; break; }
        if (!slot) return DIERR_DEVICEFULL;
        while (!next_ || find(next_)) ++next_;
        slot->id = next_++; *id = slot->id;
    }
    slot->spec = spec;
    slot->has_sample = false;
    if ((flags & DIEP_START) || (slot->running && !(flags & DIEP_NORESTART))) {
        slot->running = true; slot->started = paused_ ? pause_at_ : now;
        if (flags & DIEP_START) slot->iterations = 1;
    }
    return S_OK;
}
HRESULT Engine::start(DWORD id, DWORD flags, DWORD iterations, std::uint64_t now) noexcept {
    if ((flags & ~DIES_SOLO) || !iterations) return E_INVALIDARG;
    auto* slot = find(id);
    if (!slot) return DIERR_NOTDOWNLOADED;
    if (flags & DIES_SOLO) for (auto& s : slots_) s.running = false;
    slot->running = true; slot->started = paused_ ? pause_at_ : now; slot->iterations = iterations;
    slot->has_sample = false;
    return S_OK;
}
HRESULT Engine::stop(DWORD id) noexcept {
    auto* slot = find(id); if (!slot) return DIERR_NOTDOWNLOADED;
    slot->running = false; return S_OK;
}
HRESULT Engine::destroy(DWORD id) noexcept {
    auto* slot = find(id); if (!slot) return DIERR_NOTDOWNLOADED;
    *slot = {}; return S_OK;
}
void Engine::reset() noexcept {
    slots_ = {}; gain = 10000; paused_ = false; actuators_ = true;
}
HRESULT Engine::command(DWORD command, std::uint64_t now) noexcept {
    switch (command) {
    case DISFFC_RESET: reset(); break;
    case DISFFC_STOPALL: for (auto& s : slots_) s.running = false; break;
    case DISFFC_PAUSE: if (!paused_) { pause_at_ = now; paused_ = true; } break;
    case DISFFC_CONTINUE:
        if (paused_) { for (auto& s : slots_) if (s.running) s.started += now - pause_at_; paused_ = false; }
        break;
    case DISFFC_SETACTUATORSON: actuators_ = true; break;
    case DISFFC_SETACTUATORSOFF: actuators_ = false; break;
    default: return E_INVALIDARG;
    }
    return S_OK;
}
int Engine::sample(std::uint64_t now, int limit, const Kinematics& input) noexcept {
    double value = 0;
    for (auto& s : slots_) {
        if (!s.id || !s.running) continue;
        const auto age = (paused_ ? pause_at_ : now) - s.started;
        if (age < s.spec.delay) continue;
        const auto t = age - s.spec.delay;
        if (!s.spec.duration || (s.spec.duration != INFINITE && s.iterations != INFINITE &&
            t / s.spec.duration >= s.iterations)) { s.running = false; continue; }
        const auto iteration_time = s.spec.duration == INFINITE ? t : t % s.spec.duration;
        const auto bin = s.spec.sample_period ? t / s.spec.sample_period : t;
        if (!s.has_sample || bin != s.sample_bin) {
            s.held_value = value_at(s.spec, iteration_time, input);
            s.sample_bin = bin; s.has_sample = true;
        }
        value += s.held_value;
    }
    if (paused_ || !actuators_) return 0;
    const double scaled = std::clamp(value * gain / 10000.0, -10000.0, 10000.0);
    return std::clamp(static_cast<int>(std::lround(scaled * 127 / 10000.0)), -limit, limit);
}
DWORD Engine::state() const noexcept {
    bool any = false, running = false;
    for (const auto& s : slots_) { any |= s.id != 0; running |= s.running; }
    return (any ? 0u : DIGFFS_EMPTY) | (running ? 0u : DIGFFS_STOPPED) |
        (paused_ ? DIGFFS_PAUSED : 0u) | (actuators_ ? DIGFFS_ACTUATORSON : DIGFFS_ACTUATORSOFF);
}
DWORD Engine::load() const noexcept {
    DWORD count = 0; for (const auto& s : slots_) if (s.id) ++count;
    return count * 100 / static_cast<DWORD>(capacity);
}
HRESULT Engine::status(DWORD id, DWORD* flags) const noexcept {
    if (!flags) return E_POINTER;
    for (const auto& s : slots_) if (s.id && s.id == id) { *flags = s.running ? DIEGES_PLAYING : 0; return S_OK; }
    return DIERR_NOTDOWNLOADED;
}
Kinematics Motion::update(std::uint64_t now, double position, bool fresh) noexcept {
    if (!value_.valid) {
        if (fresh) { value_.position = std::clamp(position, -10000.0, 10000.0); value_.valid = true; time_ = now; }
        return value_;
    }
    if (now <= time_) return value_;
    const double dt = static_cast<double>(now - time_) / 1000000.0;
    time_ = now;
    const double next = fresh ? std::clamp(position, -10000.0, 10000.0) : value_.position;
    if (dt > 0.1) { value_ = {next, 0, 0, true}; return value_; }
    const double velocity = (next - value_.position) / dt;
    const double previous = value_.velocity;
    value_.velocity += (velocity - value_.velocity) * dt / (0.025 + dt);
    value_.acceleration += ((value_.velocity - previous) / dt - value_.acceleration) * dt / (0.05 + dt);
    value_.velocity = std::clamp(value_.velocity, -10000.0, 10000.0);
    value_.acceleration = std::clamp(value_.acceleration, -10000.0, 10000.0);
    value_.position = next;
    return value_;
}
}
