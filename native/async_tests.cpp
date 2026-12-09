// This executable links a fake transport, never transport.cpp or USB hardware.
#include "api.hpp"
#include "transport.hpp"
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <future>
#include <mutex>

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID,REFIID,void**);
extern "C" HRESULT WINAPI DllCanUnloadNow();
namespace {
struct Fake {
    std::mutex mutex;
    std::condition_variable changed;
    bool opening=false, hold_open=true, sending=false, hold_send=true, opened=false;
    unsigned closes=0;
    std::vector<fex::Packet> packets;
} fake;
void check(bool value,int line) { if(!value) {std::fprintf(stderr,"Async test failed at %d\n",line);std::exit(1);} }
#define CHECK(x) check((x),__LINE__)
template<class Predicate> void wait_for(Predicate predicate) {
    std::unique_lock lock(fake.mutex);
    CHECK(fake.changed.wait_for(lock,std::chrono::seconds(3),predicate));
}
template<class Callback> HRESULT completes_while_usb_blocked(Callback callback) {
    auto task=std::async(std::launch::async,callback);
    CHECK(task.wait_for(std::chrono::seconds(1))==std::future_status::ready);
    return task.get();
}
}
namespace fex {
HRESULT inspect_device(const std::wstring& path,Device& device) {
    device.path=path; device.model=Model::FormulaForceEX;
    device.revision=0x2100; device.supported=true; return S_OK;
}
HRESULT Transport::open(const std::wstring&,bool,bool) {
    std::unique_lock lock(fake.mutex);
    fake.opening=true; fake.opened=true; fake.changed.notify_all();
    return fake.changed.wait_for(lock,std::chrono::seconds(3),[]{return !fake.hold_open;}) ? S_OK : E_FAIL;
}
HRESULT Transport::send(const Packet& packet) noexcept {
    std::unique_lock lock(fake.mutex);
    fake.packets.push_back(packet);
    if(packet[1]==0x11) {
        fake.sending=true; fake.changed.notify_all();
        if(!fake.changed.wait_for(lock,std::chrono::seconds(3),[]{return !fake.hold_send;})) return E_FAIL;
    }
    fake.changed.notify_all(); return S_OK;
}
HRESULT Transport::poll_position(double& position,bool& fresh) noexcept {
    position=0; fresh=true; return S_OK;
}
void Transport::close() noexcept {
    std::lock_guard lock(fake.mutex);
    if(fake.opened) {fake.packets.push_back(stop_packet);fake.opened=false;++fake.closes;}
    fake.changed.notify_all();
}
}
int main() {
    IClassFactory* factory=nullptr;
    CHECK(DllGetClassObject(fex::formula_clsid,IID_IClassFactory,reinterpret_cast<void**>(&factory))==S_OK);
    IDirectInputEffectDriver* driver=nullptr;
    CHECK(factory->CreateInstance(nullptr,IID_IDirectInputEffectDriver,reinterpret_cast<void**>(&driver))==S_OK);
    factory->Release();
    wchar_t path[]=L"fake-transport-no-hardware";
    DIHIDFFINITINFO init{}; init.dwSize=sizeof(init);init.pwszDeviceInterface=path;
    CHECK(driver->DeviceID(0x800,0,1,0,&init)==S_OK);
    DWORD axis=DIDFT_ABSAXIS, handle=0;LONG direction=10000;
    DICONSTANTFORCE force{10000};
    DIEFFECT e{};e.dwSize=sizeof(e);e.dwFlags=DIEFF_CARTESIAN|DIEFF_OBJECTIDS;
    e.dwDuration=INFINITE;e.dwGain=10000;e.dwTriggerButton=DIEB_NOTRIGGER;
    e.cAxes=1;e.rgdwAxes=&axis;e.rglDirection=&direction;
    e.cbTypeSpecificParams=sizeof(force);e.lpvTypeSpecificParams=&force;
    CHECK(completes_while_usb_blocked([&]{return driver->DownloadEffect(0,1,&handle,&e,0);})==S_OK);
    wait_for([]{return fake.opening;});
    CHECK(completes_while_usb_blocked([&]{return driver->StartEffect(0,handle,0,1);})==S_OK);
    CHECK(completes_while_usb_blocked([&]{return driver->SetGain(0,7500);})==S_OK);
    {std::lock_guard lock(fake.mutex);fake.hold_open=false;fake.changed.notify_all();}
    wait_for([]{return fake.sending;});
    CHECK(completes_while_usb_blocked([&]{return driver->StopEffect(0,handle);})==S_OK);
    {std::lock_guard lock(fake.mutex);fake.hold_send=false;fake.changed.notify_all();}
    wait_for([]{return !fake.packets.empty() && fake.packets.back()==fex::stop_packet;});
    {std::lock_guard lock(fake.mutex);fake.sending=false;fake.hold_send=true;}
    CHECK(driver->StartEffect(0,handle,0,1)==S_OK);
    wait_for([]{return fake.sending;});
    CHECK(completes_while_usb_blocked([&]{return driver->DeviceID(0x800,0,0,0,nullptr);})==S_OK);
    {std::lock_guard lock(fake.mutex);fake.hold_send=false;fake.changed.notify_all();}
    wait_for([]{return fake.closes>0 && fake.packets.back()==fex::stop_packet;});
    driver->Release();
    CHECK(DllCanUnloadNow()==S_OK);
    std::puts("PASS: callbacks complete during blocked USB open/send; stop, detach and unload remain bounded (fake transport only)");
}
