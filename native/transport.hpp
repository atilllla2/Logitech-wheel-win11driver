#pragma once
#include "core.hpp"
#include "models.hpp"
#include <hidsdi.h>
#include <hidpi.h>
#include <string>
#include <vector>
#include <span>

namespace fex {
struct AxisDescriptor {
    LONG minimum = 0, maximum = 0;
    USHORT bits = 0, link_collection = 0;
    UCHAR report_id = 0;
};
struct Device {
    std::wstring path, product;
    USHORT vendor = 0, product_id = 0, revision = 0;
    HIDP_CAPS caps{};
    AxisDescriptor axis{};
    Model model = Model::Unknown;
    bool supported = false, output_supported = false;
};
HRESULT inspect_device(const std::wstring& path, Device& device);
HRESULT decode_position_sample(const std::wstring& path, const Packet& report, double& position);
std::vector<Device> devices();
class Transport {
public:
    Transport() = default;
    ~Transport() { close(); }
    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;
    HRESULT open(const std::wstring& path, bool read_input = false, bool for_g27_switch = false);
    HRESULT send(const Packet& packet) noexcept;
    HRESULT poll_position(double& position, bool& fresh) noexcept;
    void close() noexcept;
private:
    HANDLE handle_ = INVALID_HANDLE_VALUE, gate_ = nullptr;
    bool owns_gate_ = false;
    HANDLE input_ = INVALID_HANDLE_VALUE, input_event_ = nullptr;
    OVERLAPPED input_operation_{};
    std::vector<unsigned char> input_buffer_;
    AxisDescriptor axis_{};
    PHIDP_PREPARSED_DATA parsed_ = nullptr;
    bool input_pending_ = false;
};
}
