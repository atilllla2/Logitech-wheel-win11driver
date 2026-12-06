#include "transport.hpp"
#include <setupapi.h>
#include <cwctype>
#include <memory>
#include <stdexcept>

namespace fex {
namespace {
HRESULT win_error() noexcept { return HRESULT_FROM_WIN32(GetLastError()); }
struct Close { void operator()(void* h) const noexcept { if (h && h != INVALID_HANDLE_VALUE) CloseHandle(h); } };
using Handle = std::unique_ptr<void, Close>;
bool describe_axis(PHIDP_PREPARSED_DATA parsed, const HIDP_CAPS& caps, AxisDescriptor& axis) {
    if (!caps.NumberInputValueCaps || caps.NumberInputValueCaps > 128) return false;
    std::array<HIDP_VALUE_CAPS,128> values{};
    USHORT count = caps.NumberInputValueCaps;
    if (HidP_GetValueCaps(HidP_Input, values.data(), &count, parsed) != HIDP_STATUS_SUCCESS) return false;
    unsigned matches = 0;
    for (USHORT i = 0; i < count; ++i) {
        const auto& c = values[i];
        const bool x = c.IsRange ? (c.Range.UsageMin <= 0x30 && c.Range.UsageMax >= 0x30) : c.NotRange.Usage == 0x30;
        if (c.UsagePage == 1 && x && !c.IsAlias) {
            axis = {c.LogicalMin,c.LogicalMax,c.BitSize,c.LinkCollection,c.ReportID}; ++matches;
        }
    }
    return matches == 1 && axis.report_id == 0 && axis.minimum == 0 && axis.maximum >= 3 && axis.maximum <= 65535;
}
HRESULT position_from_report(PHIDP_PREPARSED_DATA parsed, std::span<const unsigned char> report,
                            const AxisDescriptor& axis, double& position) noexcept {
    if (report.empty() || report[0] != axis.report_id) return E_INVALIDARG;
    ULONG value = 0;
    if (HidP_GetUsageValue(HidP_Input, 1, axis.link_collection, 0x30, &value, parsed,
        reinterpret_cast<PCHAR>(const_cast<unsigned char*>(report.data())), static_cast<ULONG>(report.size())) != HIDP_STATUS_SUCCESS) return E_FAIL;
    return normalize_position(value,axis.minimum,axis.maximum,position) ? S_OK : E_FAIL;
}
}
HRESULT decode_position_sample(const std::wstring& path, const Packet& report, double& position) {
    Handle file(CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) return win_error();
    PHIDP_PREPARSED_DATA parsed = nullptr;
    if (!HidD_GetPreparsedData(file.get(), &parsed)) return win_error();
    HIDP_CAPS caps{}; AxisDescriptor axis;
    HRESULT hr = E_INVALIDARG;
    if (HidP_GetCaps(parsed,&caps) == HIDP_STATUS_SUCCESS && caps.InputReportByteLength == report.size() && describe_axis(parsed,caps,axis))
        hr = position_from_report(parsed, report, axis, position);
    HidD_FreePreparsedData(parsed); return hr;
}
HRESULT inspect_device(const std::wstring& path, Device& d) {
    Handle file(CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, 0, nullptr));
    if (file.get() == INVALID_HANDLE_VALUE) return win_error();
    HIDD_ATTRIBUTES attr{}; attr.Size = sizeof(attr);
    if (!HidD_GetAttributes(file.get(), &attr)) return win_error();
    d = {}; d.path = path; d.vendor = attr.VendorID; d.product_id = attr.ProductID; d.revision = attr.VersionNumber;
    d.model = identify_model(d.vendor,d.product_id,d.revision);
    wchar_t text[256]{};
    if (HidD_GetProductString(file.get(), text, sizeof(text))) d.product = text;
    PHIDP_PREPARSED_DATA parsed = nullptr;
    if (!HidD_GetPreparsedData(file.get(), &parsed)) return win_error();
    const auto status = HidP_GetCaps(parsed, &d.caps);
    HIDP_VALUE_CAPS output{};
    USHORT count = 1;
    const auto output_status = HidP_GetValueCaps(HidP_Output, &output, &count, parsed);
    const bool axis_valid = status == HIDP_STATUS_SUCCESS && describe_axis(parsed,d.caps,d.axis);
    HidD_FreePreparsedData(parsed);
    if (status != HIDP_STATUS_SUCCESS) return E_FAIL;
    d.output_supported = d.model != Model::Unknown && d.caps.OutputReportByteLength == 8 &&
        d.caps.NumberOutputValueCaps == 1 && d.caps.NumberOutputButtonCaps == 0 &&
        output_status == HIDP_STATUS_SUCCESS && count == 1 && !output.IsRange &&
        output.ReportID == 0 &&
        output.BitSize == 8 && output.ReportCount == 7;
    const bool ex = d.model == Model::FormulaForceEX && d.caps.InputReportByteLength == 8 &&
        d.axis.bits == 10 && d.axis.maximum == 1023 && output.UsagePage == 1 && output.NotRange.Usage == 3;
    const bool g27 = d.model == Model::G27 && d.caps.InputReportByteLength >= 8 &&
        d.caps.InputReportByteLength <= 65 && d.axis.bits >= 14 && d.axis.bits <= 16 &&
        (d.axis.maximum == 16383 || d.axis.maximum == 65535);
    d.supported = axis_valid && d.output_supported && d.caps.UsagePage == 1 &&
        (d.caps.Usage == 4 || (g27 && d.caps.Usage == 8)) && (ex || g27);
    return S_OK;
}
std::vector<Device> devices() {
    GUID guid{}; HidD_GetHidGuid(&guid);
    HDEVINFO set = SetupDiGetClassDevsW(&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE) throw std::runtime_error("HID enumeration failed");
    std::vector<Device> result;
    try {
        for (DWORD i = 0;; ++i) {
            SP_DEVICE_INTERFACE_DATA iface{}; iface.cbSize = sizeof(iface);
            if (!SetupDiEnumDeviceInterfaces(set, nullptr, &guid, i, &iface)) {
                if (GetLastError() == ERROR_NO_MORE_ITEMS) break;
                throw std::runtime_error("HID interface enumeration failed");
            }
            DWORD size = 0;
            SetupDiGetDeviceInterfaceDetailW(set, &iface, nullptr, 0, &size, nullptr);
            if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
            std::vector<unsigned char> bytes(size);
            auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(bytes.data());
            detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
            if (!SetupDiGetDeviceInterfaceDetailW(set, &iface, detail, size, nullptr, nullptr)) continue;
            std::wstring path = detail->DevicePath, lower = path;
            for (auto& ch : lower) ch = static_cast<wchar_t>(std::towlower(ch));
            if (lower.find(L"vid_046d&pid_c294") == std::wstring::npos &&
                lower.find(L"vid_046d&pid_c29b") == std::wstring::npos &&
                lower.find(L"vid_046d&pid_c298") == std::wstring::npos &&
                lower.find(L"vid_046d&pid_c299") == std::wstring::npos) continue;
            Device d{};
            if (SUCCEEDED(inspect_device(path, d))) result.push_back(std::move(d));
        }
    } catch (...) { SetupDiDestroyDeviceInfoList(set); throw; }
    SetupDiDestroyDeviceInfoList(set);
    return result;
}
HRESULT Transport::open(const std::wstring& path, bool read_input, bool for_g27_switch) {
    close();
    Device d{};
    auto hr = inspect_device(path, d);
    if (FAILED(hr)) return hr;
    if (for_g27_switch) {
        if (read_input || d.model != Model::G27Compatibility || !d.output_supported) return DIERR_UNSUPPORTED;
    } else if (!d.supported) return DIERR_UNSUPPORTED;
    if (read_input) { input_buffer_.resize(d.caps.InputReportByteLength); axis_ = d.axis; }
    // Cross-process ownership; unlike a mutex, a semaphore can be released by a
    // different COM apartment/thread. Only one supported wheel is driven at once.
    const wchar_t* gate = d.model == Model::FormulaForceEX ? L"Local\\FormulaForceEX.C294.Output.v1" : L"Local\\LogitechG27.Output.v1";
    gate_ = CreateSemaphoreW(nullptr, 1, 1, gate);
    if (!gate_) return win_error();
    if (WaitForSingleObject(gate_, 0) != WAIT_OBJECT_0) { close(); return DIERR_OTHERAPPHASPRIO; }
    owns_gate_ = true;
    handle_ = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (handle_ == INVALID_HANDLE_VALUE) { hr = win_error(); close(); return hr; }
    if (read_input) {
        input_ = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
            nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        if (input_ == INVALID_HANDLE_VALUE) { hr = win_error(); close(); return hr; }
        input_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!input_event_ || !HidD_GetPreparsedData(input_, &parsed_)) { hr = win_error(); close(); return hr; }
    }
    hr = send(stop_packet);
    if (FAILED(hr)) close();
    return hr;
}
HRESULT Transport::send(const Packet& packet) noexcept {
    if (handle_ == INVALID_HANDLE_VALUE) return DIERR_NOTINITIALIZED;
    OVERLAPPED operation{};
    operation.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!operation.hEvent) return win_error();
    DWORD transferred = 0;
    HRESULT hr = S_OK;
    if (!WriteFile(handle_, packet.data(), static_cast<DWORD>(packet.size()), &transferred, &operation)) {
        if (GetLastError() != ERROR_IO_PENDING) hr = win_error();
        else {
            const auto waited = WaitForSingleObject(operation.hEvent, 250);
            if (waited == WAIT_TIMEOUT) hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            else if (waited != WAIT_OBJECT_0) hr = win_error();
            else if (!GetOverlappedResult(handle_, &operation, &transferred, FALSE)) hr = win_error();
        }
    }
    if (FAILED(hr)) {
        CancelIoEx(handle_, &operation);
        GetOverlappedResult(handle_, &operation, &transferred, TRUE);
    } else if (transferred != packet.size()) hr = HRESULT_FROM_WIN32(ERROR_WRITE_FAULT);
    CloseHandle(operation.hEvent);
    return hr;
}
HRESULT Transport::poll_position(double& position, bool& fresh) noexcept {
    fresh = false;
    if (input_ == INVALID_HANDLE_VALUE || !parsed_) return DIERR_NOTINITIALIZED;
    DWORD count = 0;
    if (!input_pending_) {
        ResetEvent(input_event_); input_operation_ = {}; input_operation_.hEvent = input_event_;
        if (!ReadFile(input_, input_buffer_.data(), static_cast<DWORD>(input_buffer_.size()), &count, &input_operation_)) {
            if (GetLastError() != ERROR_IO_PENDING) return win_error();
            input_pending_ = true;
        }
    }
    if (input_pending_) {
        const auto waited = WaitForSingleObject(input_event_, 0);
        if (waited == WAIT_TIMEOUT) return S_FALSE;
        if (waited != WAIT_OBJECT_0) return win_error();
        if (!GetOverlappedResult(input_, &input_operation_, &count, FALSE)) {
            input_pending_ = false; return win_error();
        }
        input_pending_ = false;
    }
    if (count != input_buffer_.size()) return HRESULT_FROM_WIN32(ERROR_READ_FAULT);
    const auto hr = position_from_report(parsed_, input_buffer_, axis_, position);
    fresh = SUCCEEDED(hr); return hr;
}
void Transport::close() noexcept {
    // Send stop before draining a potentially faulty input driver.
    if (handle_ != INVALID_HANDLE_VALUE) send(stop_packet);
    if (input_ != INVALID_HANDLE_VALUE) {
        if (input_pending_) {
            DWORD count = 0; CancelIoEx(input_, &input_operation_);
            GetOverlappedResult(input_, &input_operation_, &count, TRUE); input_pending_ = false;
        }
        CloseHandle(input_); input_ = INVALID_HANDLE_VALUE;
    }
    if (parsed_) { HidD_FreePreparsedData(parsed_); parsed_ = nullptr; }
    if (input_event_) { CloseHandle(input_event_); input_event_ = nullptr; }
    input_buffer_.clear(); axis_ = {};
    if (handle_ != INVALID_HANDLE_VALUE) {
        CloseHandle(handle_); handle_ = INVALID_HANDLE_VALUE;
    }
    if (owns_gate_) { ReleaseSemaphore(gate_, 1, nullptr); owns_gate_ = false; }
    if (gate_) { CloseHandle(gate_); gate_ = nullptr; }
}
}
