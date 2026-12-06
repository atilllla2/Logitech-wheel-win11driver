#include "api.hpp"
#include <cstdio>
#include <chrono>
#include <thread>
#include <cstring>
#include <string>

namespace {
struct Found { GUID instance{}; DWORD count = 0; };
BOOL CALLBACK find_wheel(const DIDEVICEINSTANCEW* d, void* context) {
    if (d->guidProduct.Data1 == static_cast<DWORD>(MAKELONG(0x046d,fex::product_id(fex::default_model)))) {
        auto& found = *static_cast<Found*>(context);
        found.instance = d->guidInstance; ++found.count;
        std::wprintf(L"DirectInput device: %ls\n", d->tszProductName);
    }
    return DIENUM_CONTINUE;
}
BOOL CALLBACK effect(const DIEFFECTINFOW* info, void* context) {
    ++*static_cast<DWORD*>(context);
    std::wprintf(L"Effect: %ls\n", info->tszName); return DIENUM_CONTINUE;
}
bool ok(HRESULT result, const char* operation) {
    if (SUCCEEDED(result)) return true;
    std::fprintf(stderr, "%s failed: 0x%08lx\n", operation, static_cast<unsigned long>(result)); return false;
}
}
int wmain(int argc, wchar_t** argv) {
    const bool exercise = argc == 2 && !wcscmp(argv[1], L"--exercise");
    const bool inputs = argc == 2 && !wcscmp(argv[1], L"--inputs");
    if (argc != 2 || (!exercise && !inputs && wcscmp(argv[1], L"--inspect"))) {
        std::puts("Usage: gamecheck --inspect | --inputs (20 seconds, no effects started) | --exercise (HardwareEnabled=0)"); return 2;
    }
    if (exercise) {
        DWORD enabled = 99, size = sizeof(enabled);
        if (RegGetValueW(HKEY_CURRENT_USER, fex::config_key(fex::default_model), L"HardwareEnabled",
            RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &enabled, &size) != ERROR_SUCCESS || enabled != 0) {
            std::fputs("Exercise requires explicit HardwareEnabled=0; refusing motor-enabled testing\n", stderr); return 2;
        }
        wchar_t clsid[64]{}; DWORD bytes = sizeof(clsid);
        const std::wstring ff_key = std::wstring(fex::oem_key(fex::default_model)) + L"\\OEMForceFeedback";
        if (RegGetValueW(HKEY_CURRENT_USER,ff_key.c_str(),
            L"CLSID", RRF_RT_REG_SZ, nullptr, clsid, &bytes) != ERROR_SUCCESS ||
            _wcsicmp(clsid, fex::clsid_text(fex::default_model))) {
            std::fputs("Our OEM registration was not found\n", stderr); return 2;
        }
    }
    IDirectInput8W* input = nullptr;
    if (!ok(DirectInput8Create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W,
        reinterpret_cast<void**>(&input), nullptr), "DirectInput8Create")) return 1;
    Found found;
    const HRESULT enumerated = input->EnumDevices(DI8DEVCLASS_GAMECTRL, find_wheel, &found, DIEDFL_ATTACHEDONLY);
    if (!ok(enumerated, "EnumDevices") || found.count != 1) {
        std::fprintf(stderr, "Expected one target wheel, found %lu\n", found.count); input->Release(); return 1;
    }
    IDirectInputDevice8W* device = nullptr;
    const auto created = input->CreateDevice(found.instance, &device, nullptr); input->Release();
    if (!ok(created, "CreateDevice")) return 1;
    DIDEVCAPS caps{}; caps.dwSize = sizeof(caps);
    DWORD count = 0;
    bool passed = ok(device->GetCapabilities(&caps), "GetCapabilities");
    std::printf("FFB capability: %s\n", caps.dwFlags & DIDC_FORCEFEEDBACK ? "yes" : "no");
    passed &= ok(device->EnumEffects(effect, &count, DIEFT_ALL), "EnumEffects");
    std::printf("Advertised effects: %lu\n", count);
    if (!exercise && !inputs) { device->Release(); return passed ? 0 : 1; }
    HWND window = CreateWindowExW(0, L"STATIC", L"Formula Force EX integration check", WS_OVERLAPPEDWINDOW,
        0, 0, 16, 16, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!window) { device->Release(); return 1; }
    passed &= ok(device->SetDataFormat(&c_dfDIJoystick2), "SetDataFormat");
    passed &= ok(device->SetCooperativeLevel(window, DISCL_BACKGROUND | (inputs ? DISCL_NONEXCLUSIVE : DISCL_EXCLUSIVE)), "SetCooperativeLevel");
    if (passed) passed = ok(device->Acquire(), "Acquire");
    if (inputs) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        DIJOYSTATE2 previous{}; bool first = true; unsigned changes = 0;
        std::puts("Read-only input check: turn wheel, press each pedal separately, then test shifter/buttons."); std::fflush(stdout);
        while (passed && std::chrono::steady_clock::now() < end) {
            const auto poll = device->Poll();
            if (FAILED(poll)) { passed = ok(poll,"Poll"); break; }
            DIJOYSTATE2 state{};
            if (!ok(device->GetDeviceState(sizeof(state),&state),"GetDeviceState")) { passed = false; break; }
            if (first || std::memcmp(&previous,&state,sizeof(state))) {
                unsigned mask = 0;
                for (unsigned i=0;i<32;++i) if(state.rgbButtons[i]&0x80) mask |= 1u<<i;
                std::printf("X=%ld Y=%ld Z=%ld Rx=%ld Ry=%ld Rz=%ld S0=%ld S1=%ld POV=%lu Buttons=%08x\n",
                    state.lX,state.lY,state.lZ,state.lRx,state.lRy,state.lRz,state.rglSlider[0],state.rglSlider[1],state.rgdwPOV[0],mask);
                std::fflush(stdout); previous = state; first = false; ++changes;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        device->Unacquire(); device->Release(); DestroyWindow(window);
        std::printf("Input snapshots: %u; read result: %s. No effect was started.\n",changes,passed?"PASS":"FAIL");
        return passed ? 0 : 1;
    }
    DWORD axis = DIJOFS_X; LONG direction = 10000; DICONSTANTFORCE force{1000};
    DIEFFECT e{}; e.dwSize = sizeof(e); e.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTOFFSETS;
    e.dwDuration = 20000; e.dwGain = 10000; e.dwTriggerButton = DIEB_NOTRIGGER;
    e.cAxes = 1; e.rgdwAxes = &axis; e.rglDirection = &direction;
    e.cbTypeSpecificParams = sizeof(force); e.lpvTypeSpecificParams = &force;
    DIRAMPFORCE ramp{-1000,1000}; DIPERIODIC periodic{1000,0,0,10000};
    DICONDITION condition{0,-1000,-1000,10000,10000,0};
    LONG samples[]{-1000,0,1000,0}; DICUSTOMFORCE custom{1,1000,4,samples};
    for (DWORD i = 0; passed && i < 12; ++i) {
        GUID guid = GUID_ConstantForce; guid.Data1 += i;
        if (i == 0) { e.lpvTypeSpecificParams = &force; e.cbTypeSpecificParams = sizeof(force); }
        else if (i == 1) { e.lpvTypeSpecificParams = &ramp; e.cbTypeSpecificParams = sizeof(ramp); }
        else if (i < 7) { e.lpvTypeSpecificParams = &periodic; e.cbTypeSpecificParams = sizeof(periodic); }
        else if (i < 11) { e.lpvTypeSpecificParams = &condition; e.cbTypeSpecificParams = sizeof(condition); }
        else { e.lpvTypeSpecificParams = &custom; e.cbTypeSpecificParams = sizeof(custom); }
        IDirectInputEffect* fx = nullptr;
        passed = ok(device->CreateEffect(guid, &e, &fx, nullptr), "CreateEffect");
        HMODULE module = GetModuleHandleW(L"fexff.dll");
        auto query = module ? reinterpret_cast<fex::GetDiagnostics>(GetProcAddress(module, "FexGetDiagnostics")) : nullptr;
        fex::Diagnostics before, after;
        if (passed && (!query || FAILED(query(&before)) || before.downloads <= i || before.hardware_sessions)) {
            std::fputs("New DLL download callback was not observed, or hardware output is enabled\n", stderr); passed = false;
        }
        if (passed) passed = ok(fx->Start(1, 0), "Start in output-disabled mode");
        if (passed) passed = ok(fx->Stop(), "Stop");
        if (query && SUCCEEDED(query(&after))) {
            if (after.starts <= before.starts || after.hardware_sessions) passed = false;
            if (i == 11) std::printf("New DLL callbacks: downloads=%lu starts=%lu hardware_sessions=%lu\n",
                after.downloads, after.starts, after.hardware_sessions);
        }
        if (fx) fx->Release();
        std::printf("Standard effect %lu/12: %s\n", i+1, passed ? "PASS" : "FAIL");
    }
    device->Unacquire(); device->Release(); DestroyWindow(window);
    if (passed) std::puts("PASS: game-style DirectInput callbacks reached fexff.dll with hardware output disabled.");
    return passed ? 0 : 1;
}
