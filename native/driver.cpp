#include "api.hpp"
#include "transport.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <new>
#include <thread>

namespace {
std::atomic<long> objects{0}, server_locks{0};
std::atomic<DWORD> downloads{0}, starts{0}, hardware_sessions{0};
std::uint64_t clock_us() noexcept {
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
bool hardware_enabled(fex::Model model) noexcept {
    DWORD value = 0, size = sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER, fex::config_key(model), L"HardwareEnabled",
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &value, &size) == ERROR_SUCCESS && value == 1;
}

class Driver final : public IDirectInputEffectDriver {
public:
    explicit Driver(bool simulation, fex::Model model) : simulation_(simulation), model_(model),
        revision_(model == fex::Model::FormulaForceEX ? 0x2100 : 0) {
        ++objects;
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
                if (FAILED(hr)) return hr;
                if (!device.supported || device.model != model_) return DIERR_UNSUPPORTED;
                revision_ = device.revision;
                output = hardware_enabled(model_);
                if (output && FAILED(hr = transport_.open(device.path, true))) return hr;
                if (output) ++hardware_sessions;
            }
            attached_ = true; external_ = id; hardware_ = output;
            snapshot_ = {}; snapshot_.hardware_enabled = output;
            wake_.notify_all(); return S_OK;
        } catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
        catch (...) { return E_FAIL; }
    }
    HRESULT STDMETHODCALLTYPE GetVersions(LPDIDRIVERVERSIONS v) override {
        if (!v || v->dwSize != sizeof(*v)) return E_INVALIDARG;
        std::lock_guard lock(mutex_);
        v->dwFirmwareRevision = 0; // Firmware version has not been queried.
        v->dwHardwareRevision = revision_; v->dwFFDriverVersion = 0x00000200; return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Escape(DWORD, DWORD, LPDIEFFESCAPE) override { return DIERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE SetGain(DWORD id, DWORD gain) override {
        if (gain > 10000) return E_INVALIDARG;
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) return hr;
        engine_.gain = gain; return emit();
    }
    HRESULT STDMETHODCALLTYPE SendForceFeedbackCommand(DWORD id, DWORD command) override {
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
        fex::Spec spec;
        const auto parsed = fex::parse_effect(kind, effect, spec);
        if (FAILED(parsed)) return parsed;
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) return hr;
        const auto hr = engine_.download(handle, spec, flags, clock_us());
        if (SUCCEEDED(hr)) ++downloads;
        return FAILED(hr) ? hr : emit();
    }
    HRESULT STDMETHODCALLTYPE DestroyEffect(DWORD id, DWORD handle) override {
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) return hr;
        const auto hr = engine_.destroy(handle); return FAILED(hr) ? hr : emit();
    }
    HRESULT STDMETHODCALLTYPE StartEffect(DWORD id, DWORD handle, DWORD flags, DWORD iterations) override {
        std::lock_guard lock(mutex_); if (auto hr = ready(id); FAILED(hr)) return hr;
        const auto hr = engine_.start(handle, flags, iterations, clock_us());
        if (SUCCEEDED(hr)) ++starts;
        return FAILED(hr) ? hr : emit();
    }
    HRESULT STDMETHODCALLTYPE StopEffect(DWORD id, DWORD handle) override {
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
    HRESULT ready(DWORD id) const noexcept {
        if (!attached_ || id != external_) return DIERR_NOTINITIALIZED;
        return FAILED(snapshot_.fault) ? DIERR_INPUTLOST : S_OK;
    }
    void detach() noexcept {
        transport_.close(); engine_.reset(); motion_.reset(); attached_ = false; hardware_ = false;
        autocenter_disabled_ = false; snapshot_ = {};
    }
    HRESULT emit() noexcept {
        if (!attached_ || FAILED(snapshot_.fault)) return snapshot_.fault;
        double position = 0; bool fresh = false;
        if (hardware_) {
            const auto hr = transport_.poll_position(position, fresh);
            if (FAILED(hr)) {
                snapshot_.fault = hr; engine_.command(DISFFC_STOPALL, clock_us());
                transport_.close(); snapshot_.last_packet = fex::stop_packet; return hr;
            }
        }
        const auto now = clock_us();
        const auto packet = fex::force_packet(engine_.sample(now, 8, motion_.update(now, position, fresh)));
        ++snapshot_.samples;
        if (hardware_ && packet != snapshot_.last_packet) {
            HRESULT hr = S_OK;
            if (packet != fex::stop_packet && !autocenter_disabled_) {
                hr = transport_.send(fex::autocenter_disable(model_));
                if (SUCCEEDED(hr)) autocenter_disabled_ = true;
            }
            if (SUCCEEDED(hr)) hr = transport_.send(packet);
            if (FAILED(hr)) {
                snapshot_.fault = hr;
                engine_.command(DISFFC_STOPALL, clock_us()); transport_.close();
                snapshot_.last_packet = fex::stop_packet; return hr;
            }
        }
        snapshot_.last_packet = packet; return S_OK;
    }
    void run(std::stop_token stop) noexcept {
        try {
            std::unique_lock lock(mutex_);
            while (!stop.stop_requested()) {
                if (attached_) emit();
                wake_.wait_for(lock, std::chrono::milliseconds(4));
            }
        } catch (...) {
            // No exception may escape the worker and terminate a game process.
            std::lock_guard lock(mutex_);
            snapshot_.fault = E_FAIL; transport_.close();
        }
    }
    std::atomic<ULONG> refs_{1};
    const bool simulation_;
    const fex::Model model_;
    DWORD revision_;
    std::mutex mutex_;
    std::condition_variable wake_;
    fex::Engine engine_;
    fex::Motion motion_;
    fex::Transport transport_;
    fex::Snapshot snapshot_{};
    bool attached_ = false, hardware_ = false, autocenter_disabled_ = false;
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
    if (!out || out->size != sizeof(*out)) return E_INVALIDARG;
    out->downloads = downloads.load(); out->starts = starts.load();
    out->hardware_sessions = hardware_sessions.load(); return S_OK;
}
