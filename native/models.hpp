#pragma once
#include "core.hpp"

namespace fex {
enum class Model { Unknown, FormulaForceEX, G27, G27Compatibility };
constexpr int checked_output_limit(DWORD value, bool valid) noexcept {
    return valid && value <= 127 ? static_cast<int>(value) : 8;
}
inline constexpr CLSID formula_clsid{0x9e657332,0x7310,0x44c7,{0xb2,0xa7,0xb0,0xe8,0x26,0xfc,0xe2,0x94}};
inline constexpr CLSID g27_clsid{0x9e657332,0x7310,0x44c7,{0xb2,0xa7,0xb0,0xe8,0x26,0xfc,0xc2,0x9b}};
Model identify_model(USHORT vendor, USHORT product, USHORT revision) noexcept;
const wchar_t* model_name(Model model) noexcept;
const wchar_t* config_key(Model model) noexcept;
const wchar_t* oem_key(Model model) noexcept;
const wchar_t* clsid_text(Model model) noexcept;
USHORT product_id(Model model) noexcept;
Packet autocenter_disable(Model model) noexcept;
bool normalize_position(ULONG raw, LONG minimum, LONG maximum, double& normalized) noexcept;
bool make_range_packet(Model model, unsigned degrees, Packet& out) noexcept;
std::array<Packet,2> g27_native_packets() noexcept;
#ifdef FEX_DEFAULT_G27
static constexpr Model default_model = Model::G27;
#else
static constexpr Model default_model = Model::FormulaForceEX;
#endif
}
