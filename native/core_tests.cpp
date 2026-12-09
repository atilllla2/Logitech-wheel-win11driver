#include "core.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
void check(bool value, int line) {
    if (!value) { std::fprintf(stderr, "FAILED at line %d\n", line); std::exit(1); }
}
#define CHECK(x) check((x), __LINE__)
void expect_close(double actual, double expected) { CHECK(std::abs(actual - expected) < 0.001); }
fex::Spec constant(LONG magnitude, DWORD duration = 1000000) {
    fex::Spec s; s.magnitude = magnitude; s.duration = duration; return s;
}
void lifetime() {
    fex::Engine e;
    DWORD id = 0, status = 0;
    auto s = constant(10000, 100000); s.delay = 50000;
    CHECK(e.download(&id, s, 0, 0) == S_OK && id != 0);
    CHECK(e.sample(0, 127) == 0);
    CHECK(e.start(id, 0, 2, 0) == S_OK);
    CHECK(e.sample(49999, 127) == 0);
    CHECK(e.sample(50000, 127) == 127);
    CHECK(e.sample(249999, 127) == 127);
    CHECK(e.sample(250000, 127) == 0);
    CHECK(e.status(id, &status) == S_OK && status == 0);
    CHECK(e.start(id, 0, INFINITE, 300000) == S_OK);
    CHECK(e.sample(9000000000ULL, 127) == 127);
    CHECK(e.stop(id) == S_OK && e.sample(9000000001ULL, 127) == 0);
    CHECK(e.destroy(id) == S_OK);
    CHECK(e.start(id, 0, 1, 0) == DIERR_NOTDOWNLOADED);
    CHECK(e.status(id, &status) == DIERR_NOTDOWNLOADED);
}
void pause_and_mute() {
    fex::Engine e; DWORD id = 0;
    CHECK(e.download(&id, constant(10000, 1000), DIEP_START, 0) == S_OK);
    CHECK(e.command(DISFFC_PAUSE, 500) == S_OK);
    CHECK(e.sample(9000, 127) == 0);
    CHECK(e.command(DISFFC_CONTINUE, 10000) == S_OK);
    CHECK(e.sample(10499, 127) == 127);
    CHECK(e.sample(10500, 127) == 0);
    CHECK(e.start(id, 0, 1, 11000) == S_OK);
    CHECK(e.command(DISFFC_SETACTUATORSOFF, 11200) == S_OK);
    CHECK(e.sample(11500, 127) == 0);
    CHECK(e.command(DISFFC_SETACTUATORSON, 11900) == S_OK);
    CHECK(e.sample(11999, 127) == 127);
    CHECK(e.sample(12000, 127) == 0);
}
void mixing_and_updates() {
    fex::Engine e; DWORD a = 0, b = 0;
    CHECK(e.download(&a, constant(10000), DIEP_START, 0) == S_OK);
    CHECK(e.download(&b, constant(-10000), DIEP_START, 0) == S_OK);
    CHECK(e.sample(1, 127) == 0);
    CHECK(e.start(a, DIES_SOLO, 1, 2) == S_OK);
    CHECK(e.sample(3, 8) == 8); // Alpha output clamp cannot be exceeded.
    e.gain = 5000;
    CHECK(e.sample(4, 127) == 64);
    CHECK(e.download(&a, constant(5000, 100), DIEP_NORESTART, 50) == S_OK);
    CHECK(e.sample(101, 127) == 32);
    CHECK(e.sample(102, 127) == 0); // Original start at 2 was preserved.
    CHECK(e.command(DISFFC_RESET, 200) == S_OK);
    CHECK(e.start(a, 0, 1, 200) == DIERR_NOTDOWNLOADED);
    DWORD c = 0; CHECK(e.download(&c, constant(1000), 0, 200) == S_OK && c != a && c != b);
}
void capacity_and_validation() {
    fex::Engine e;
    for (std::size_t n = 0; n < fex::Engine::capacity; ++n) {
        DWORD id = 0; CHECK(e.download(&id, constant(1), 0, 0) == S_OK);
    }
    DWORD id = 0; CHECK(e.download(&id, constant(1), 0, 0) == DIERR_DEVICEFULL && id == 0);
    CHECK(e.load() == 100);
    CHECK(e.download(nullptr, constant(1), 0, 0) == E_INVALIDARG);
    CHECK(e.command(9999, 0) == E_INVALIDARG);
    CHECK(e.start(1, 0, 0, 0) == E_INVALIDARG);
    CHECK(e.start(1, 2, 1, 0) == E_INVALIDARG);
}
void waves_and_envelopes() {
    auto s = constant(10000);
    s.kind = fex::Kind::Sine; s.period = 1000000;
    expect_close(fex::value_at(s, 0), 0); expect_close(fex::value_at(s, 250000), 10000);
    expect_close(fex::value_at(s, 750000), -10000);
    s.phase = 9000; expect_close(fex::value_at(s, 0), 10000);
    s.phase = 0; s.kind = fex::Kind::Square;
    expect_close(fex::value_at(s, 100000), 10000); expect_close(fex::value_at(s, 600000), -10000);
    s.kind = fex::Kind::SawUp; expect_close(fex::value_at(s, 0), -10000); expect_close(fex::value_at(s, 500000), 0);
    s.kind = fex::Kind::SawDown; expect_close(fex::value_at(s, 0), 10000);
    s.kind = fex::Kind::Triangle; expect_close(fex::value_at(s, 0), 10000);
    expect_close(fex::value_at(s, 250000), 0); expect_close(fex::value_at(s, 500000), -10000);
    s.kind = fex::Kind::Ramp; s.magnitude = -10000; s.end = 10000;
    expect_close(fex::value_at(s, 500000), 0);
    s.sample_period = 100000; expect_close(fex::value_at(s, 550000), 0);
    s = constant(-10000); s.envelope = true;
    s.shape = {sizeof(DIENVELOPE), 0, 100000, 0, 100000};
    expect_close(fex::value_at(s, 0), 0); expect_close(fex::value_at(s, 50000), -5000);
    expect_close(fex::value_at(s, 950000), -5000);
    s.direction = -1; expect_close(fex::value_at(s, 50000), 5000);
    CHECK(fex::force_packet(0) == fex::stop_packet);
    CHECK(fex::force_packet(1000)[3] == 255);
    CHECK(fex::force_packet(-1000)[3] == 0);
}
void parsing() {
    DWORD axis = DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(0);
    LONG direction = 10000; DICONSTANTFORCE force{1234};
    DIEFFECT e{}; e.dwSize = sizeof(e); e.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTIDS;
    e.dwDuration = 10000; e.dwGain = 10000; e.dwTriggerButton = DIEB_NOTRIGGER;
    e.cAxes = 1; e.rgdwAxes = &axis; e.rglDirection = &direction;
    e.cbTypeSpecificParams = sizeof(force); e.lpvTypeSpecificParams = &force;
    fex::Spec s;
    CHECK(fex::parse_effect(1, &e, s) == S_OK && s.magnitude == 1234);
    force.lMagnitude = 9000; CHECK(s.magnitude == 1234); // No borrowed parameter pointers.
    e.cAxes = 3; CHECK(fex::parse_effect(1, &e, s) == E_INVALIDARG); e.cAxes = 1;
    e.dwTriggerButton = 1; CHECK(fex::parse_effect(1, &e, s) == DIERR_UNSUPPORTED);
    e.dwTriggerButton = DIEB_NOTRIGGER; force.lMagnitude = 10001;
    CHECK(fex::parse_effect(1, &e, s) == E_INVALIDARG);
    CHECK(fex::parse_effect(99, &e, s) == DIERR_UNSUPPORTED);
    CHECK(fex::parse_effect(1, nullptr, s) == E_INVALIDARG);
    DIPERIODIC period{10000, 0, 0, 0}; e.lpvTypeSpecificParams = &period; e.cbTypeSpecificParams = sizeof(period);
    CHECK(fex::parse_effect(4, &e, s) == E_INVALIDARG);
}
void vector_projection() {
    DWORD axes[]{DIDFT_ABSAXIS, DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(1)};
    LONG directions[]{0, 0}; DICONSTANTFORCE force{10000};
    DIEFFECT e{}; e.dwSize = sizeof(e); e.dwFlags = DIEFF_POLAR | DIEFF_OBJECTIDS;
    e.dwDuration = 400000; e.dwGain = 10000; e.dwTriggerButton = DIEB_NOTRIGGER;
    e.cAxes = 2; e.rgdwAxes = axes; e.rglDirection = directions;
    e.cbTypeSpecificParams = sizeof(force); e.lpvTypeSpecificParams = &force;
    fex::Spec s;
    for (LONG angle : {0L, 9000L, 18000L, 27000L, 4500L}) {
        directions[0] = angle;
        CHECK(fex::parse_effect(1, &e, s) == S_OK);
        const double expected = angle == 9000 ? 10000 : angle == 27000 ? -10000 :
            angle == 4500 ? 10000 / std::sqrt(2.0) : 0;
        expect_close(fex::value_at(s, 0), expected);
    }
    e.dwFlags = DIEFF_OBJECTIDS | DIEFF_CARTESIAN;
    directions[0] = 3; directions[1] = 4;
    CHECK(fex::parse_effect(1, &e, s) == S_OK); expect_close(fex::value_at(s, 0), 6000);
    axes[0] = DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(1); axes[1] = DIDFT_ABSAXIS;
    CHECK(fex::parse_effect(1, &e, s) == S_OK); expect_close(fex::value_at(s, 0), 8000);
    e.dwFlags = DIEFF_OBJECTIDS | DIEFF_SPHERICAL; directions[0] = 9000; directions[1] = 0;
    CHECK(fex::parse_effect(1, &e, s) == S_OK); expect_close(fex::value_at(s, 0), 10000);
    DICONDITION conditions[2]{{0, -10000, -10000, 10000, 10000, 0}, {0, -5000, -5000, 10000, 10000, 0}};
    e.lpvTypeSpecificParams = conditions; e.cbTypeSpecificParams = sizeof(conditions);
    CHECK(fex::parse_effect(8, &e, s) == S_OK);
    expect_close(fex::value_at(s, 0, {10000, 0, 0, true}), -5000);
    e.cbTypeSpecificParams = sizeof(DICONDITION);
    CHECK(fex::parse_effect(8, &e, s) == S_OK);
    expect_close(fex::value_at(s,0,{10000,0,0,true}),-10000);
    e.cbTypeSpecificParams=sizeof(DICONDITION)-1;
    CHECK(fex::parse_effect(8,&e,s)==E_INVALIDARG);
    axes[1] = axes[0]; CHECK(fex::parse_effect(1, &e, s) == E_INVALIDARG);
    axes[1] = DIDFT_ABSAXIS | DIDFT_MAKEINSTANCE(2);
    CHECK(fex::parse_effect(1, &e, s) == DIERR_UNSUPPORTED); // No steering axis.
    // FH5's first callback: sine, X+axis2, spherical180degrees, zero initial gain.
    axes[0] = 0x01000002; axes[1] = 0x00000202;
    directions[0] = 18000; directions[1] = 0;
    DIPERIODIC wave{10000,0,0,50000};
    e.dwFlags = DIEFF_SPHERICAL; e.dwDuration = INFINITE; e.dwGain = 0;
    e.lpvTypeSpecificParams = &wave; e.cbTypeSpecificParams = sizeof(wave);
    CHECK(fex::parse_effect(4, &e, s) == S_OK);
    expect_close(fex::value_at(s,12500),0);
    e.dwGain = 10000;
    CHECK(fex::parse_effect(4, &e, s) == S_OK);
    expect_close(fex::value_at(s,12500),-10000);
    expect_close(fex::value_at(s,37500),10000);
    DICONDITION shared{0,-10000,-10000,10000,10000,0};
    e.lpvTypeSpecificParams=&shared; e.cbTypeSpecificParams=sizeof(shared);
    for (LONG angle : {0L,4500L,9000L,18000L}) {
        directions[0]=angle;
        for (DWORD kind : {8u,9u,10u}) {
            CHECK(fex::parse_effect(kind,&e,s)==S_OK);
            const double expected=angle==4500?-5000:angle==9000?0:-10000;
            expect_close(fex::value_at(s,0,{10000,10000,10000,true}),expected);
        }
    }
}
void conditions_and_custom() {
    auto s = constant(0);
    s.kind = fex::Kind::Spring;
    s.condition = {1000, 10000, 5000, 2000, 1000, 100};
    fex::Kinematics input{1500, 0, 0, true};
    expect_close(fex::value_at(s, 0, input), 400);
    input.position = -9000; expect_close(fex::value_at(s, 0, input), -1000);
    input.position = 9000; expect_close(fex::value_at(s, 0, input), 2000);
    input.position = 1050; expect_close(fex::value_at(s, 0, input), 0);
    input.valid = false; expect_close(fex::value_at(s, 0, input), 0);
    input = {0, 1500, -1500, true}; s.condition = {0, -10000, -10000, 10000, 10000, 0};
    s.kind = fex::Kind::Damper; expect_close(fex::value_at(s, 0, input), -1500);
    s.kind = fex::Kind::Inertia; expect_close(fex::value_at(s, 0, input), 1500);
    s.kind = fex::Kind::Friction; expect_close(fex::value_at(s, 0, input), -10000);
    input.velocity = 0; expect_close(fex::value_at(s, 0, input), 0);
    fex::Engine sampled; DWORD id = 0;
    s.kind = fex::Kind::Spring; s.sample_period = 10000;
    CHECK(sampled.download(&id, s, DIEP_START, 0) == S_OK);
    input.position = 10000;
    CHECK(sampled.sample(0,127,input) == -127);
    input.position = -10000;
    CHECK(sampled.sample(9999,127,input) == -127);
    CHECK(sampled.sample(10000,127,input) == 127);

    DWORD axis = DIDFT_ABSAXIS; LONG direction = 10000;
    LONG samples[]{-1000, 1000, 500};
    DICUSTOMFORCE custom{1, 1000, 3, samples};
    DIEFFECT e{}; e.dwSize = sizeof(e); e.dwFlags = DIEFF_OBJECTIDS | DIEFF_CARTESIAN;
    e.dwDuration = 6000; e.dwGain = 10000; e.dwTriggerButton = DIEB_NOTRIGGER;
    e.cAxes = 1; e.rgdwAxes = &axis; e.rglDirection = &direction;
    e.cbTypeSpecificParams = sizeof(custom); e.lpvTypeSpecificParams = &custom;
    CHECK(fex::parse_effect(12, &e, s) == S_OK);
    samples[0] = 9000;
    expect_close(fex::value_at(s, 0), -1000); expect_close(fex::value_at(s, 1000), 1000);
    expect_close(fex::value_at(s, 3000), -1000); // Cyclic sample buffer, owned by the spec.
    custom.cSamples = 4097; CHECK(fex::parse_effect(12, &e, s) == E_INVALIDARG);
    DICONDITION condition{0, -10000, -10000, 10000, 10000, 0};
    e.cbTypeSpecificParams = sizeof(condition); e.lpvTypeSpecificParams = &condition; e.rglDirection = nullptr;
    CHECK(fex::parse_effect(8, &e, s) == S_OK);
    condition.lDeadBand = -1; CHECK(fex::parse_effect(8, &e, s) == E_INVALIDARG);

    fex::Motion motion;
    CHECK(!motion.update(1, 0, false).valid);
    CHECK(motion.update(1000, 0, true).valid);
    auto k = motion.update(11000, 1000, true);
    CHECK(k.velocity > 0 && k.velocity <= 10000 && k.acceleration <= 10000);
    for (std::uint64_t t = 21000; t < 1000000; t += 10000) k = motion.update(t, 0, false);
    CHECK(std::abs(k.velocity) < 1);
    k = motion.update(2000000, -10000, true);
    CHECK(k.velocity == 0 && k.acceleration == 0 && k.position == -10000);
}
}
int main() {
    lifetime(); pause_and_mute(); mixing_and_updates(); capacity_and_validation(); waves_and_envelopes(); parsing(); vector_projection(); conditions_and_custom();
    std::puts("PASS: deterministic effect timing, mixing, validation, envelopes, pause/mute and packets");
}
