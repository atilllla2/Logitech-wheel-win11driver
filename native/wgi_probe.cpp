// Read-only Windows.Gaming.Input enumeration for Forza compatibility diagnostics.
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Gaming.Input.h>
#include <winrt/Windows.Gaming.Input.ForceFeedback.h>
#include <cstdio>
#include <thread>
#include <chrono>
#include "api.hpp"

int main() {
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        // Initial controller discovery is asynchronous in a fresh desktop process.
        const auto initial = winrt::Windows::Gaming::Input::RawGameController::RawGameControllers();
        (void)initial;
        std::this_thread::sleep_for(std::chrono::seconds(2));
        unsigned matched = 0;
        for (const auto& raw : winrt::Windows::Gaming::Input::RawGameController::RawGameControllers()) {
            std::wprintf(L"WGI controller: %ls VID=%04x PID=%04x\n", raw.DisplayName().c_str(), raw.HardwareVendorId(), raw.HardwareProductId());
            if (raw.HardwareVendorId() != 0x046d || raw.HardwareProductId() != fex::product_id(fex::default_model)) continue;
            ++matched;
            const auto wheel = winrt::Windows::Gaming::Input::RacingWheel::FromGameController(raw);
            const auto motors = raw.ForceFeedbackMotors();
            std::wprintf(L"WGI: %ls VID=%04x PID=%04x axes=%d buttons=%d switches=%d motors=%u RacingWheel=%ls\n",
                raw.DisplayName().c_str(), raw.HardwareVendorId(), raw.HardwareProductId(),
                raw.AxisCount(), raw.ButtonCount(), raw.SwitchCount(), motors.Size(), wheel ? L"yes" : L"no");
            for (unsigned index = 0; index < motors.Size(); ++index) {
                try {
                    const auto motor = motors.GetAt(index);
                    std::printf("Motor %u: axes=%u enabled=%s paused=%s master_gain=%.4f\n", index,
                        static_cast<unsigned>(motor.SupportedAxes()), motor.IsEnabled() ? "yes" : "no",
                        motor.AreEffectsPaused() ? "yes" : "no", motor.MasterGain());
                } catch (const winrt::hresult_error& error) {
                    std::printf("Motor %u property read failed: 0x%08lx\n", index, static_cast<unsigned long>(error.code().value));
                }
            }
            const auto module = GetModuleHandleW(L"fexff.dll");
            const auto query = module ? reinterpret_cast<fex::GetDiagnostics>(GetProcAddress(module,"FexGetDiagnostics")) : nullptr;
            fex::Diagnostics diagnostics;
            if (query && SUCCEEDED(query(&diagnostics)))
                std::printf("WGI client loaded our DLL: downloads=%lu starts=%lu hardware_sessions=%lu output_limit=%lu\n",
                    diagnostics.downloads, diagnostics.starts, diagnostics.hardware_sessions, diagnostics.output_limit);
            if (raw.AxisCount() > 32 || raw.ButtonCount() > 128 || raw.SwitchCount() > 16) return 2;
            bool buttons[128]{};
            winrt::Windows::Gaming::Input::GameControllerSwitchPosition switches[16]{};
            double axes[32]{};
            const auto timestamp = raw.GetCurrentReading(
                winrt::array_view<bool>(buttons, buttons + raw.ButtonCount()),
                winrt::array_view<winrt::Windows::Gaming::Input::GameControllerSwitchPosition>(switches, switches + raw.SwitchCount()),
                winrt::array_view<double>(axes, axes + raw.AxisCount()));
            std::printf("Reading timestamp=%llu; axes:", timestamp);
            for (int i = 0; i < raw.AxisCount(); ++i) std::printf(" %d=%.4f", i, axes[i]);
            std::puts("");
            if (!timestamp) std::puts("No timestamped live input yet; the values above are not a calibration measurement.");
        }
        std::printf("Matching WGI controllers: %u\n", matched);
        return matched ? 0 : 3;
    } catch (const winrt::hresult_error& e) {
        std::fwprintf(stderr, L"WGI error: 0x%08lx %ls\n", static_cast<unsigned long>(e.code().value), e.message().c_str());
        return 1;
    }
}
