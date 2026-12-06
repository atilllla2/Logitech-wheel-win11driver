#include "api.hpp"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <chrono>

namespace {
void check(bool b, int line) { if (!b) { std::fprintf(stderr, "FAILED at line %d\n", line); std::exit(1); } }
#define CHECK(x) check((x), __LINE__)
template<class T> T symbol(HMODULE m, const char* name) {
    auto p = GetProcAddress(m, name); CHECK(p != nullptr);
    // FARPROC is the Windows API's designated container for procedure addresses.
    return reinterpret_cast<T>(p);
}
}
int wmain(int argc, wchar_t** argv) {
    CHECK(argc == 2);
    HMODULE dll = LoadLibraryW(argv[1]); CHECK(dll != nullptr);
    using Unload = HRESULT (WINAPI*)();
    using ClassObject = HRESULT (WINAPI*)(REFCLSID, REFIID, void**);
    const auto unload = symbol<Unload>(dll, "DllCanUnloadNow");
    const auto get_class = symbol<ClassObject>(dll, "DllGetClassObject");
    const auto create = symbol<fex::CreateSimulation>(dll, "FexCreateSimulation");
    const auto create_model = symbol<fex::CreateModelSimulation>(dll,"FexCreateSimulationForModel");
    const auto snapshot = symbol<fex::GetSnapshot>(dll, "FexGetSnapshot");
    CHECK(unload() == S_OK);
    void* out = reinterpret_cast<void*>(1);
    CHECK(get_class(GUID_NULL, IID_IClassFactory, &out) == CLASS_E_CLASSNOTAVAILABLE && out == nullptr);
    IClassFactory* factory = nullptr;
    CHECK(get_class(fex::driver_clsid, IID_IClassFactory, reinterpret_cast<void**>(&factory)) == S_OK);
    CHECK(unload() == S_FALSE);
    CHECK(factory->LockServer(TRUE) == S_OK);
    CHECK(factory->LockServer(FALSE) == S_OK);
    CHECK(factory->LockServer(FALSE) == E_UNEXPECTED);
    IDirectInputEffectDriver* live = nullptr;
    CHECK(factory->CreateInstance(nullptr, IID_IDirectInputEffectDriver, reinterpret_cast<void**>(&live)) == S_OK);
    CHECK(live->DeviceID(0x800, 42, 1, 0, nullptr) == E_INVALIDARG);
    CHECK(live->SetGain(42, 1000) == DIERR_NOTINITIALIZED);
    live->Release(); factory->Release(); CHECK(unload() == S_OK);
    CHECK(get_class(fex::g27_clsid,IID_IClassFactory,reinterpret_cast<void**>(&factory)) == S_OK);
    CHECK(factory->CreateInstance(nullptr,IID_IDirectInputEffectDriver,reinterpret_cast<void**>(&live)) == S_OK);
    CHECK(live->DeviceID(0x800,42,1,0,nullptr) == E_INVALIDARG);
    live->Release(); factory->Release(); CHECK(unload() == S_OK);
    IDirectInputEffectDriver* invalid = reinterpret_cast<IDirectInputEffectDriver*>(1);
    CHECK(create_model(0xc299,&invalid) == E_INVALIDARG && invalid == nullptr);

    for (DWORD product : {0xc294u,0xc29bu}) {
    IDirectInputEffectDriver* driver = nullptr;
    CHECK((product == 0xc294 ? create(&driver) : create_model(product,&driver)) == S_OK);
    CHECK(unload() == S_FALSE);
    CHECK(driver->DeviceID(0x800, 42, 1, 0, nullptr) == S_OK);
    CHECK(driver->SetGain(41, 1000) == DIERR_NOTINITIALIZED);
    CHECK(driver->SetGain(42, 10001) == E_INVALIDARG);
    DWORD axis = DIDFT_ABSAXIS; LONG direction = 10000;
    DICONSTANTFORCE force{10000};
    DIEFFECT e{}; e.dwSize = sizeof(e); e.dwFlags = DIEFF_CARTESIAN | DIEFF_OBJECTIDS;
    e.dwDuration = 20000; e.dwGain = 10000; e.dwTriggerButton = DIEB_NOTRIGGER;
    e.cAxes = 1; e.rgdwAxes = &axis; e.rglDirection = &direction;
    e.cbTypeSpecificParams = sizeof(force); e.lpvTypeSpecificParams = &force;
    DWORD handle = 0;
    CHECK(driver->DownloadEffect(42, 1, &handle, &e, 0) == S_OK && handle != 0);
    CHECK(driver->StartEffect(42, handle, 0, INFINITE) == S_OK);
    fex::Snapshot sample;
    CHECK(snapshot(driver, &sample) == S_OK && !sample.hardware_enabled);
    CHECK(sample.last_packet[1] == 0x11 && sample.last_packet[3] == 136);
    CHECK(driver->SendForceFeedbackCommand(42, DISFFC_PAUSE) == S_OK);
    CHECK(snapshot(driver, &sample) == S_OK && sample.last_packet == fex::stop_packet);
    CHECK(driver->SendForceFeedbackCommand(42, DISFFC_CONTINUE) == S_OK);
    CHECK(driver->StopEffect(42, handle) == S_OK);
    CHECK(snapshot(driver, &sample) == S_OK && sample.last_packet == fex::stop_packet);
    CHECK(driver->StartEffect(42, handle, 0, 1) == S_OK);
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    DWORD state = 999;
    CHECK(driver->GetEffectStatus(42, handle, &state) == S_OK && state == 0);
    CHECK(snapshot(driver, &sample) == S_OK && sample.last_packet == fex::stop_packet);
    CHECK(driver->DestroyEffect(42, handle) == S_OK);
    CHECK(driver->StartEffect(42, handle, 0, 1) == DIERR_NOTDOWNLOADED);
    DIRAMPFORCE ramp{-1000,1000}; DIPERIODIC periodic{1000,0,0,10000};
    DICONDITION condition{0,-1000,-1000,10000,10000,0};
    LONG points[]{-1000,0,1000,0}; DICUSTOMFORCE custom{1,1000,4,points};
    for (DWORD kind=1; kind<=12; ++kind) {
        if(kind==1){e.lpvTypeSpecificParams=&force;e.cbTypeSpecificParams=sizeof(force);}
        else if(kind==2){e.lpvTypeSpecificParams=&ramp;e.cbTypeSpecificParams=sizeof(ramp);}
        else if(kind<8){e.lpvTypeSpecificParams=&periodic;e.cbTypeSpecificParams=sizeof(periodic);}
        else if(kind<12){e.lpvTypeSpecificParams=&condition;e.cbTypeSpecificParams=sizeof(condition);}
        else{e.lpvTypeSpecificParams=&custom;e.cbTypeSpecificParams=sizeof(custom);}
        handle=0;
        CHECK(driver->DownloadEffect(42,kind,&handle,&e,0)==S_OK);
        CHECK(driver->StartEffect(42,handle,0,1)==S_OK);
        CHECK(driver->StopEffect(42,handle)==S_OK);
        CHECK(driver->DestroyEffect(42,handle)==S_OK);
    }
    CHECK(snapshot(driver,&sample)==S_OK && !sample.hardware_enabled);
    std::printf("PASS: model %04lx simulated all 12 effect download/start/stop/destroy callbacks without hardware\n",product);
    CHECK(driver->DeviceID(0x800, 42, 0, 0, nullptr) == S_OK);
    driver->Release(); CHECK(unload() == S_OK);
    }
    CHECK(FreeLibrary(dll));
    std::puts("PASS: COM exports, reference counts, no-device simulation, scheduler and stop lifecycle");
}
