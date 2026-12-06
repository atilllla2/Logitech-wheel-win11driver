#include "models.hpp"

namespace fex {
Model identify_model(USHORT vendor, USHORT product, USHORT revision) noexcept {
    if (vendor != 0x046d) return Model::Unknown;
    if (product == 0xc294 && revision == 0x2100) return Model::FormulaForceEX;
    // Upstream Logitech protocol identification: distinguish a real G27 from
    // G25/G29 devices using the same compatibility PID. Native PID alone is not enough.
    if ((revision & 0xfff0) == 0x1230 &&
        (product == 0xc294 || product == 0xc298 || product == 0xc299 || product == 0xc29b)) {
        return product == 0xc29b ? Model::G27 : Model::G27Compatibility;
    }
    return Model::Unknown;
}
const wchar_t* model_name(Model model) noexcept {
    switch(model) {
    case Model::FormulaForceEX: return L"Logitech Formula Force EX";
    case Model::G27: return L"Logitech G27";
    case Model::G27Compatibility: return L"Logitech G27 (compatibility mode)";
    default: return L"Unknown/unsupported model";
    }
}
const wchar_t* config_key(Model model) noexcept {
    return model == Model::G27 ? L"Software\\LogitechG27" : L"Software\\FormulaForceEX";
}
const wchar_t* oem_key(Model model) noexcept {
    return model == Model::G27 ?
        L"System\\CurrentControlSet\\Control\\MediaProperties\\PrivateProperties\\Joystick\\OEM\\VID_046D&PID_C29B" :
        L"System\\CurrentControlSet\\Control\\MediaProperties\\PrivateProperties\\Joystick\\OEM\\VID_046D&PID_C294";
}
const wchar_t* clsid_text(Model model) noexcept {
    return model == Model::G27 ? L"{9E657332-7310-44C7-B2A7-B0E826FCC29B}" : L"{9E657332-7310-44C7-B2A7-B0E826FCE294}";
}
USHORT product_id(Model model) noexcept { return model == Model::G27 ? 0xc29b : 0xc294; }
Packet autocenter_disable(Model model) noexcept {
    // The EX-only FE 03 command must never be used on a G27.
    return model == Model::G27 ? Packet{0,0xf5,0,0,0,0,0,0} : autocenter_off;
}
bool normalize_position(ULONG raw, LONG minimum, LONG maximum, double& normalized) noexcept {
    if (minimum < 0 || static_cast<double>(maximum) - minimum < 3 || raw < static_cast<ULONG>(minimum) || raw > static_cast<ULONG>(maximum)) return false;
    const double center = minimum + (static_cast<double>(maximum) - minimum + 1) / 2;
    const double value = static_cast<double>(raw);
    normalized = (value - center) * 10000 / (value >= center ? maximum - center : center - minimum);
    return true;
}
bool make_range_packet(Model model, unsigned degrees, Packet& out) noexcept {
    if (model != Model::G27 || degrees < 40 || degrees > 900) return false;
    out = {0,0xf8,0x81,static_cast<unsigned char>(degrees & 255),static_cast<unsigned char>(degrees >> 8),0,0,0};
    return true;
}
std::array<Packet,2> g27_native_packets() noexcept {
    return {Packet{0,0xf8,0x0a,0,0,0,0,0}, Packet{0,0xf8,0x09,4,1,0,0,0}};
}
}
