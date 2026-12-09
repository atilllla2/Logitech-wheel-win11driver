#include "api.hpp"
#include "transport.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <mutex>
#include <new>
#include <thread>

namespace {
std::atomic<long> objects{0}, server_locks{0};
std::atomic<DWORD> downloads{0}, starts{0}, hardware_sessions{0};
std::atomic<DWORD> last_output_limit{8};
std::atomic<DWORD> trace_lines{0}, driver_serial{0};
std::atomic<DWORD> trace_details{0};
std::uint64_t clock_us() noexcept {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
bool hardware_enabled(fex::Model model) noexcept {
#ifdef FEX_TEST_BACKEND
    (void)model; return true;
#else
    DWORD value = 0, size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, fex::config_key(model), L"HardwareEnabled",
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &value, &size) == ERROR_SUCCESS && value == 1;
#endif
}
int configured_output_limit(fex::Model model) noexcept {
#ifdef FEX_TEST_BACKEND
    (void)model; return 127;
#else
    DWORD value = 8, size = sizeof(value);
    const auto status = RegGetValueW(HKEY_CURRENT_USER, fex::config_key(model), L"OutputLimit",
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &value, &size);
    return fex::checked_output_limit(value, status == ERROR_SUCCESS);
#endif
}

class Driver final : public IDirectInputEffectDriver {
public:
    explicit Driver(bool simulation, fex::Model model) : simulation_(simulation), model_(model),
        revision_(model == fex::Model::FormulaForceEX ? 0x2100 : 0) {
        ++objects;
        configure_trace();
        trace("Construct", S_OK, 0, static_cast<DWORD>(model_));
        try { worker_ = std::jthread([this](std::stop_token stop) { run(stop); }); }
        catch (...) { --objects; throw; }
    }
    ~Driver() {
        worker_.request_stop(); wake_.notify_all(); worker_.join();
        transport_.close(); --objects;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IDirectInputEffectDriver) return E_NOINTERFACE;
        *out = static_cast<IDirectInputEffectDriver*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const auto count = --refs_; if (!count) delete this; return count;
    }
    HRESULT STDMETHODCALLTYPE DeviceID(DWORD version, DWORD id, DWORD begin, DWORD, LPVOID init) override {
        trace("DeviceID", S_OK, id, version, begin, init ? static_cast<const DIHIDFFINITINFO*>(init)->dwSize : 0);
        if (version < 0x500 || version > 0x800) return DIERR_UNSUPPORTED;
        try {
            std::lock_guard lock(mutex_);
            if (!begin) {
                if (!attached_ || id != external_) return DIERR_NOTINITIALIZED;
                detach(); return S_OK;
            }
            if (attached_ && external_ != id) return DIERR_OTHERAPPHASPRIO;
            detach();
            bool output = false;
            if (!simulation_) {
                const auto* info = static_cast<const DIHIDFFINITINFO*>(init);
                if (!info || info->dwSize < sizeof(DIHIDFFINITINFO) || !info->pwszDeviceInterface) return E_INVALIDARG;
                fex::Device device;
                HRESULT hr = fex::inspect_device(info->pwszDeviceInterface, device);
                if (FAILED(hr)) { trace("InspectFailed",hr,id); return hr; }
                if (!device.supported || device.model != model_) { trace("WrongModel",DIERR_UNSUPPORTED,id); return DIERR_UNSUPPORTED; }
                revision_ = device.revision;
                output = hardware_enabled(model_);
                // Enumeration/input-only clients must not own the motor output.
                // Open it lazily when this client actually downloads an effect.
                if (output) hardware_path_ = device.path;
            }
            output_limit_ = simulation_ ? 8 : configured_output_limit(model_);
            last_output_limit = static_cast<DWORD>(output_limit_);
            attached_ = true; external_ = id; hardware_ = output;
            snapshot_ = {}; snapshot_.hardware_enabled = output;
            trace("Attached",S_OK,id,output ? 1u : 0u,static_cast<DWORD>(output_limit_));
            wake_.notify_all(); return S_OK;
        } catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }
    HRESULT STDMETHODCALLTYPE GetVersions(LPDIDRIVERVERSIONS v) override {
        if (!v || v->dwSize != sizeof(*v)) return E_INVALIDARG;
        std::lock_guard lock(mutex_);
        v->dwFirmwareRevision = 0; // Firmware version has not been queried.
        v->dwHardwareRevision = revision_; v->dwFFDriverVersion = 0x00000206; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Escape(DWORD, DWORD, LPDIEFFESCAPE) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE SetGain(DWORD id, DWORD gain) override {
        trace("SetGain",S_OK,id,gain);
        if (gain > 10000) return E_INVALIDARG;
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) return hr;
        engine_.gain = gain; return emit();
    }
    HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(DWORD id, DWORD command) override {
        trace("Command",S_OK,id,command);
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) return hr;
        const auto hr = engine_.command(command, clock_us()); return FAILED(hr) ? hr : emit();
    }
    HRESULT STDMETHODCALLTYPE GetForceFeedbackState(DWORD id, LPDIDEVICESTATE state) override {
        if (!state || state->dwSize != sizeof(*state)) return E_INVALIDARG;
        std::lock_guard lock(mutex_);
        if (!attached_ || id != external_) return DIERR_NOTINITIALIZED;
        emit();
        state->dwState = engine_.state() | (FAILED(snapshot_.fault) ? DIGFFS_DEVICELOST : 0u);
        state->dwLoad = engine_.load(); return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DownloadEffect(DWORD id, DWORD kind, LPDWORD handle, LPCDIEFFECT effect, DWORD flags) override {
        trace("DownloadParams",S_OK,id,kind,effect ? effect->cAxes : 0,effect ? effect->dwFlags : 0,effect ? effect->cbTypeSpecificParams : 0);
        if (effect && kind>=3 && kind<=7 && effect->cbTypeSpecificParams==sizeof(DIPERIODIC) && effect->lpvTypeSpecificParams) {
            const auto& wave=*static_cast<const DIPERIODIC*>(effect->lpvTypeSpecificParams);
            trace("PeriodicParams",S_OK,id,wave.dwMagnitude,static_cast<DWORD>(wave.lOffset),wave.dwPhase,wave.dwPeriod);
        }
        if (effect && effect->cAxes && effect->cAxes <= 2) {
            trace("DownloadAxes",S_OK,id,effect->rgdwAxes ? effect->rgdwAxes[0] : 0,
                effect->cAxes == 2 && effect->rgdwAxes ? effect->rgdwAxes[1] : 0,
                effect->rglDirection ? static_cast<DWORD>(effect->rglDirection[0]) : 0,
                effect->cAxes == 2 && effect->rglDirection ? static_cast<DWORD>(effect->rglDirection[1]) : 0);
            trace("DownloadTiming",S_OK,id,effect->dwDuration,effect->dwGain,effect->dwSamplePeriod,flags);
        }
        fex::Spec spec;
        const auto parsed = fex::parse_effect(kind, effect, spec);
        if (FAILED(parsed)) { trace("ParseRejected",parsed,id,kind); return parsed; }
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) { trace("DownloadNotReady",hr,id); return hr; }
        const auto hr = engine_.download(handle, spec, flags, clock_us());
        if (SUCCEEDED(hr)) ++downloads;
        const auto result = FAILED(hr) ? hr : emit();
        trace("DownloadResult",result,id,kind,handle ? *handle : 0,flags);
        return result;
    }
    HRESULT STDMETHODCALLTYPE DestroyEffect(DWORD id, DWORD handle) override {
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) return hr;
        const auto hr = engine_.destroy(handle); return FAILED(hr) ? hr : emit();
    }
    HRESULT STDMETHODCALLTYPE StartEffect(DWORD id, DWORD handle, DWORD flags, DWORD iterations) override {
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) { trace("StartNotReady",hr,id,handle); return hr; }
        const auto hr = engine_.start(handle, flags, iterations, clock_us());
        if (SUCCEEDED(hr)) ++starts;
        const auto result = FAILED(hr) ? hr : emit();
        trace("StartResult",result,id,handle,flags,iterations);
        return result;
    }
    HRESULT STDMETHODCALLTYPE StopEffect(DWORD id, DWORD handle) override {
        trace("Stop",S_OK,id,handle);
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) return hr;
        const auto hr = engine_.stop(handle); return FAILED(hr) ? hr : emit();
    }
    HRESULT STDMETHODCALLTYPE GetEffectStatus(DWORD id, DWORD handle, LPDWORD status) override {
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) return hr;
        const auto hr = emit(); return FAILED(hr) ? hr : engine_.status(handle, status);
    }
    HRESULT snapshot(fex::Snapshot* out) {
        if (!simulation_ || !out || out->size != sizeof(*out)) return E_INVALIDARG;
        std::lock_guard lock(mutex_); *out = snapshot_; return S_OK;
    }
private:
    void configure_trace() noexcept {
#ifndef FEX_TEST_BACKEND
        if (simulation_) return;
        DWORD enabled=0, size=sizeof(enabled);
        if (RegGetValueW(HKEY_CURRENT_USER,fex::config_key(model_),L"TraceEnabled",
            RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY,nullptr,&enabled,&size) != ERROR_SUCCESS || enabled != 1) return;
        size=sizeof(trace_path_);
        if (RegGetValueW(HKEY_CURRENT_USER,fex::config_key(model_),L"TraceFile",
            RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY,nullptr,trace_path_,&size) != ERROR_SUCCESS) trace_path_[0]=0;
#endif
    }
    void trace(const char* event,HRESULT hr,DWORD unit,DWORD a=0,DWORD b=0,DWORD c=0,DWORD d=0) const noexcept {
        if (!trace_path_[0]) return;
        const bool summary=std::strcmp(event,"OutputSummary")==0 || std::strcmp(event,"InputSummary")==0;
        if (SUCCEEDED(hr) && !summary && trace_details.fetch_add(1)>=128) return;
        if (trace_lines.fetch_add(1)>=20000) return;
        const DWORD saved_error=GetLastError();
        char line[384]{};
        const int length=_snprintf_s(line,sizeof(line),_TRUNCATE,
            "{\"ms\":%llu,\"pid\":%lu,\"object\":%lu,\"event\":\"%s\",\"hr\":\"0x%08lx\",\"unit\":%lu,\"a\":%lu,\"b\":%lu,\"c\":%lu,\"d\":%lu}\n",
            static_cast<unsigned long long>(GetTickCount64()),GetCurrentProcessId(),serial_,event,
            static_cast<unsigned long>(hr),unit,a,b,c,d);
        if (length>0) {
            HANDLE file=CreateFileW(trace_path_,FILE_APPEND_DATA,FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
            if (file != INVALID_HANDLE_VALUE) {
                DWORD written=0; WriteFile(file,line,static_cast<DWORD>(length),&written,nullptr); CloseHandle(file);
            }
        }
        SetLastError(saved_error);
    }
    HRESULT ready(DWORD id) const noexcept {
        if (!attached_ || id != external_) return DIERR_NOTINITIALIZED;
        return FAILED(snapshot_.fault) ? DIERR_INPUTLOST : S_OK;
    }
    void detach() noexcept {
        trace("Detach",S_OK,external_);
        ++session_generation_; hardware_path_.clear();
        engine_.reset(); motion_.reset(); attached_ = false; hardware_ = false;
        snapshot_ = {}; wake_.notify_all();
    }
    HRESULT emit() noexcept {
        if (!attached_ || FAILED(snapshot_.fault)) return snapshot_.fault;
        if (hardware_) { wake_.notify_all(); return S_OK; }
        // Simulations and output-disabled API checks remain synchronous and deterministic.
        const auto now=clock_us();
        snapshot_.last_packet=fex::force_packet(engine_.sample(now,output_limit_));
        ++snapshot_.samples; return S_OK;
    }
    void close_transport(std::unique_lock<std::mutex>& lock) {
        lock.unlock(); transport_.close(); lock.lock();
        transport_open_=false; autocenter_disabled_=false;
    }
    void fault_transport(std::unique_lock<std::mutex>& lock,HRESULT hr) {
        snapshot_.fault=hr; engine_.command(DISFFC_STOPALL,clock_us());
        snapshot_.last_packet=fex::stop_packet;
        close_transport(lock);
    }
    void pump_hardware(std::unique_lock<std::mutex>& lock) {
        const auto generation=session_generation_;
        if(transport_generation_!=generation) {
            close_transport(lock); transport_generation_=generation;
            worker_input_={}; worker_peak_=0;
        }
        if(generation!=session_generation_ || !attached_ || !hardware_ || FAILED(snapshot_.fault)) return;
        if(!transport_open_ && engine_.load()) {
            const auto path=hardware_path_;
            lock.unlock();
            const auto hr=transport_.open(path,true);
            lock.lock();
            if(generation!=session_generation_) { close_transport(lock); return; }
            trace("OpenOutput",hr,external_);
            if (FAILED(hr)) {
                fault_transport(lock,hr); return;
            }
            transport_open_ = true; ++hardware_sessions;
        }
        if(!transport_open_) return;
        double position=0; bool fresh=false;
        lock.unlock();
        const auto input_result=transport_.poll_position(position,fresh);
        lock.lock();
        if(generation!=session_generation_) return;
        if(FAILED(input_result)) {
            trace("InputFault",input_result,external_); fault_transport(lock,input_result); return;
        }
        const auto now=clock_us();
        worker_input_=motion_.update(now,position,fresh);
        const auto packet=fex::force_packet(engine_.sample(now,output_limit_,worker_input_));
        ++snapshot_.samples;
        if(packet==snapshot_.last_packet) return;
        const bool disable=packet!=fex::stop_packet && !autocenter_disabled_;
        lock.unlock();
        HRESULT result=disable ? transport_.send(fex::autocenter_disable(model_)) : S_OK;
        if(SUCCEEDED(result)) result=transport_.send(packet);
        lock.lock();
        if(generation!=session_generation_) return;
        if(FAILED(result)) {
            trace("OutputFault",result,external_); fault_transport(lock,result); return;
        }
        if(disable) autocenter_disabled_=true;
        snapshot_.last_packet=packet;
        const int level=packet==fex::stop_packet ? 0 : static_cast<int>(packet[3])-128;
        worker_peak_=std::max(worker_peak_,static_cast<unsigned>(std::abs(level)));
    }
    void run(std::stop_token stop) noexcept {
        try {
            std::unique_lock lock(mutex_);
            while (!stop.stop_requested()) {
                const auto next=std::chrono::steady_clock::now()+std::chrono::milliseconds(4);
                pump_hardware(lock);
                if(attached_ && !hardware_) emit();
                const auto now=clock_us();
                if(attached_ && hardware_ && now-last_summary_>=1000000) {
                    last_summary_=now;
                    const DWORD unit=external_, gain=engine_.gain, state=engine_.state(), peak=worker_peak_;
                    const auto fault=snapshot_.fault;
                    const auto input=worker_input_;
                    const auto packet=snapshot_.last_packet;
                    const int level=packet==fex::stop_packet ? 0 : static_cast<int>(packet[3])-128;
                    worker_peak_=0;
                    lock.unlock();
                    trace("OutputSummary",fault,unit,static_cast<DWORD>(level),peak,gain,state);
                    trace("InputSummary",S_OK,unit,static_cast<DWORD>(static_cast<LONG>(input.position)),
                        static_cast<DWORD>(static_cast<LONG>(input.velocity)),static_cast<DWORD>(static_cast<LONG>(input.acceleration)),input.valid?1u:0u);
                    lock.lock();
                }
                wake_.wait_until(lock,next);
            }
        } catch (...) {
            // No exception may escape the worker and terminate a game process.
            { std::lock_guard lock(mutex_); snapshot_.fault = E_FAIL; }
            transport_.close();
        }
    }
    std::atomic<ULONG> refs_{1};
    const bool simulation_;
    const fex::Model model_;
    DWORD revision_;
    int output_limit_ = 8;
    wchar_t trace_path_[1024]{};
    const DWORD serial_=++driver_serial;
    std::mutex mutex_;
    std::condition_variable wake_;
    fex::Engine engine_;
    fex::Motion motion_;
    fex::Transport transport_;
    fex::Snapshot snapshot_{};
    std::wstring hardware_path_;
    std::uint64_t session_generation_=0,transport_generation_=0,last_summary_=0;
    unsigned worker_peak_=0;
    fex::Kinematics worker_input_{};
    bool attached_ = false, hardware_ = false, transport_open_ = false, autocenter_disabled_ = false;
    DWORD external_ = 0;
    std::jthread worker_;
};

HRESULT create_driver(bool simulation, fex::Model model, REFIID iid, void** out) noexcept {
    if (!out) return E_POINTER;
    *out = nullptr;
    try {
        auto* object = new Driver(simulation,model);
        const auto hr = object->QueryInterface(iid, out); object->Release(); return hr;
    } catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
    catch (...) { return E_FAIL; }
}
class Factory final : public IClassFactory {
public:
    explicit Factory(fex::Model model) : model_(model) { ++objects; }
    ~Factory() { --objects; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != IID_IUnknown && iid != IID_IClassFactory) return E_NOINTERFACE;
        *out = static_cast<IClassFactory*>(this); AddRef(); return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override { const auto count = --refs_; if (!count) delete this; return count; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        return outer ? CLASS_E_NOAGGREGATION : create_driver(false,model_,iid,out);
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override {
        if (lock) ++server_locks;
        else {
            auto previous = server_locks.load();
            do { if (previous == 0) return E_UNEXPECTED; }
            while (!server_locks.compare_exchange_weak(previous, previous - 1));
        }
        return S_OK;
    }
private:
    std::atomic<ULONG> refs_{1};
    const fex::Model model_;
};
}

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void** out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    const auto model = clsid == fex::formula_clsid ? fex::Model::FormulaForceEX :
        (clsid == fex::g27_clsid ? fex::Model::G27 : fex::Model::Unknown);
    if (model == fex::Model::Unknown) return CLASS_E_CLASSNOTAVAILABLE;
    auto* factory = new (std::nothrow) Factory(model);
    if (!factory) return E_OUTOFMEMORY;
    const auto hr = factory->QueryInterface(iid, out); factory->Release(); return hr;
}
extern "C" HRESULT WINAPI DllCanUnloadNow() { return objects == 0 && server_locks == 0 ? S_OK : S_FALSE; }
extern "C" HRESULT WINAPI FexCreateSimulation(IDirectInputEffectDriver** out) {
    return create_driver(true,fex::Model::FormulaForceEX,IID_IDirectInputEffectDriver,reinterpret_cast<void**>(out));
}
extern "C" HRESULT WINAPI FexCreateSimulationForModel(DWORD product,IDirectInputEffectDriver** out) {
    if (!out) return E_POINTER;
    *out = nullptr;
    const auto model = product == 0xc29b ? fex::Model::G27 :
        (product == 0xc294 ? fex::Model::FormulaForceEX : fex::Model::Unknown);
    return model == fex::Model::Unknown ? E_INVALIDARG :
        create_driver(true,model,IID_IDirectInputEffectDriver,reinterpret_cast<void**>(out));
}
extern "C" HRESULT WINAPI FexGetSnapshot(IDirectInputEffectDriver* instance, fex::Snapshot* out) {
    auto* driver = dynamic_cast<Driver*>(instance);
    return driver ? driver->snapshot(out) : E_INVALIDARG;
}
extern "C" HRESULT WINAPI FexGetDiagnostics(fex::Diagnostics* out) {
    // Keep the original four-DWORD diagnostics layout usable by older tools.
    if (!out || (out->size != sizeof(*out) && out->size != 4 * sizeof(DWORD))) return E_INVALIDARG;
    out->downloads = downloads.load(); out->starts = starts.load();
    out->hardware_sessions = hardware_sessions.load();
    if (out->size == sizeof(*out)) out->output_limit = last_output_limit.load();
    return S_OK;
}
