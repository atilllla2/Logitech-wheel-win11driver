#include "models.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

namespace {
void check(bool value, int line) { if (!value) { std::fprintf(stderr,"Model test failed: %d\n",line); std::exit(1); } }
#define CHECK(x) check((x),__LINE__)
}
int main() {
    CHECK(fex::checked_output_limit(127,true) == 127);
    CHECK(fex::checked_output_limit(16,true) == 16);
    CHECK(fex::checked_output_limit(0,true) == 0);
    CHECK(fex::checked_output_limit(128,true) == 8);
    CHECK(fex::checked_output_limit(0xffffffff,true) == 8);
    CHECK(fex::checked_output_limit(127,false) == 8);
    using fex::Model;
    CHECK(fex::identify_model(0x046d,0xc294,0x2100) == Model::FormulaForceEX);
    CHECK(fex::identify_model(0x046d,0xc29b,0x1238) == Model::G27);
    CHECK(fex::identify_model(0x046d,0xc294,0x1230) == Model::G27Compatibility);
    CHECK(fex::identify_model(0x046d,0xc299,0x1238) == Model::G27Compatibility);
    CHECK(fex::identify_model(0x046d,0xc299,0x1200) == Model::Unknown); // G25 is not a G27.
    CHECK(fex::identify_model(0x046d,0xc29b,0x1350) == Model::Unknown); // G29 in G27 mode.
    CHECK(fex::identify_model(0x046d,0xc294,0x1300) == Model::Unknown); // DFGT compatibility.
    CHECK(fex::identify_model(0x1234,0xc29b,0x1238) == Model::Unknown);
    CHECK(fex::formula_clsid != fex::g27_clsid);
    CHECK(std::wcscmp(fex::config_key(Model::G27),fex::config_key(Model::FormulaForceEX)) != 0);
    CHECK(std::wcscmp(fex::oem_key(Model::G27),fex::oem_key(Model::FormulaForceEX)) != 0);
    double value = 0;
    CHECK(fex::normalize_position(456,0,1023,value) && std::abs(value+1093.75)<0.001);
    CHECK(fex::normalize_position(8192,0,16383,value) && value == 0);
    CHECK(fex::normalize_position(16383,0,16383,value) && value == 10000);
    CHECK(fex::normalize_position(0,0,16383,value) && value == -10000);
    CHECK(fex::normalize_position(65535,0,65535,value) && value == 10000);
    CHECK(!fex::normalize_position(16384,0,16383,value));
    CHECK(!fex::normalize_position(0,0,0,value));
    CHECK(fex::autocenter_disable(Model::FormulaForceEX) == fex::autocenter_off);
    CHECK(fex::autocenter_disable(Model::G27) == fex::Packet({0,0xf5,0,0,0,0,0,0}));
    fex::Packet packet{};
    CHECK(fex::make_range_packet(Model::G27,900,packet));
    CHECK(packet == fex::Packet({0,0xf8,0x81,0x84,3,0,0,0}));
    CHECK(!fex::make_range_packet(Model::FormulaForceEX,900,packet));
    CHECK(!fex::make_range_packet(Model::G27,39,packet));
    CHECK(!fex::make_range_packet(Model::G27,901,packet));
    CHECK(fex::g27_native_packets()[1] == fex::Packet({0,0xf8,9,4,1,0,0,0}));
    std::puts("PASS: G27 identity/revision isolation, descriptor ranges, G27-specific packets and EX regression");
}
