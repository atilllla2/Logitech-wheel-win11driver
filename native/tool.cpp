#include "transport.hpp"
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <cwchar>
#include <chrono>
#include <thread>

namespace {
void print_packet(const fex::Packet& packet) {
    for (auto byte : packet) std::printf("%02x ",byte);
    std::puts("");
}
}

int wmain(int argc, wchar_t** argv) {
    const std::wstring action = argc > 1 ? argv[1] : L"";
    const bool native = action == L"--native", range = action == L"--range", pulse = action == L"--pulse";
    const bool execute = argc > 2 && !wcscmp(argv[argc-1],L"--execute");
    fex::Packet range_command{};
    if (range) {
        wchar_t* end = nullptr;
        const auto degrees = argc > 2 ? std::wcstoul(argv[2],&end,10) : 0;
        if (argc < 3 || argc > 4 || (argc == 4 && !execute) || !end || *end || degrees > 900 ||
            !fex::make_range_packet(fex::default_model,static_cast<unsigned>(degrees),range_command)) {
            std::fputs("Range requires the G27 tool and 40..900 degrees, optionally --execute\n",stderr); return 2;
        }
    } else if (native || pulse) {
        if constexpr (fex::default_model != fex::Model::G27) return 2;
        if (argc > 3 || (argc == 3 && !execute)) return 2;
    } else if (argc != 2 || (action != L"--list" && action != L"--transport-check" && action != L"--decode-check")) {
        std::puts("Usage: tool --list | --transport-check | --decode-check; G27: --native [--execute] | --range 900 [--execute] | --pulse [--execute]"); return 2;
    }
    if ((native || range || pulse) && !execute) {
        if (native) for (const auto& packet : fex::g27_native_packets()) print_packet(packet);
        else if (range) print_packet(range_command);
        else {
            print_packet(fex::stop_packet); print_packet(fex::autocenter_disable(fex::Model::G27));
            print_packet(fex::force_packet(4)); print_packet(fex::stop_packet);
            std::puts("Weak pulse plan: +4 protocol units for 200 ms, then stop.");
        }
        std::puts("DRY RUN: no device opened. Explicit --execute is required for hardware configuration."); return 0;
    }
    try {
        auto all = fex::devices();
        for (const auto& d : all) std::wprintf(L"%ls  %04x:%04x  revision=%04x  input=%u output=%u supported=%ls model=%ls\n",
            d.product.c_str(), d.vendor, d.product_id, d.revision,
            d.caps.InputReportByteLength, d.caps.OutputReportByteLength, d.supported ? L"yes" : L"no",fex::model_name(d.model));
        if (action == L"--list") {
            const bool found = std::any_of(all.begin(),all.end(),[](const auto& d){
                if constexpr (fex::default_model == fex::Model::G27)
                    return d.model == fex::Model::G27 || d.model == fex::Model::G27Compatibility;
                else return d.model == fex::Model::FormulaForceEX;
            });
            return found ? 0 : 3;
        }
        if (native && std::any_of(all.begin(),all.end(),[](const auto& d){return d.model == fex::Model::G27 && d.supported;})) {
            std::puts("A supported G27 is already in native mode; no switch sent."); return 0;
        }
        const auto expected = native ? fex::Model::G27Compatibility : fex::default_model;
        std::erase_if(all,[expected](const auto& d){return d.model != expected;});
        if (all.size() != 1 || (native ? !all.front().output_supported : !all.front().supported)) {
            std::fputs("Expected one verified target model/descriptor. Compatibility G27 needs --native first.\n",stderr); return 3;
        }
        if (!wcscmp(argv[1], L"--decode-check")) {
            if constexpr (fex::default_model != fex::Model::FormulaForceEX) {
                std::fputs("The golden input sample belongs to Formula Force EX, not G27. Use joy.cpl or gamecheck --inputs.\n",stderr); return 2;
            }
            double position = 0;
            const auto hr = fex::decode_position_sample(all.front().path, {0,0xc8,1,0,0x80,0x88,0xff,0xff}, position);
            if (FAILED(hr) || std::abs(position + 1093.75) > 0.001) {
                std::fprintf(stderr, "Position parser mismatch: hr=0x%08lx position=%.4f\n", static_cast<unsigned long>(hr), position); return 1;
            }
            std::puts("PASS: native position parser matches the known hardware capture; no output handle opened."); return 0;
        }
        fex::Transport transport;
        HRESULT hr = transport.open(all.front().path,false,native);
        if (FAILED(hr)) { std::fprintf(stderr, "Open failed: 0x%08lx\n", static_cast<unsigned long>(hr)); return 1; }
        if (native) {
            for (const auto& packet : fex::g27_native_packets()) {
                hr = transport.send(packet);
                if (FAILED(hr)) { std::fprintf(stderr,"Mode write returned 0x%08lx; USB detach may have occurred. Re-run --list.\n",static_cast<unsigned long>(hr)); return 1; }
            }
            std::puts("Native-mode switch sent. Wait for USB re-enumeration, then run --list again."); return 0;
        }
        if (range) {
            hr = transport.send(range_command);
            if (FAILED(hr)) { std::fprintf(stderr,"Range write failed: 0x%08lx\n",static_cast<unsigned long>(hr)); return 1; }
            std::puts("G27 range command completed. Physical range still needs verification."); return 0;
        }
        if (pulse) {
            hr = transport.send(fex::autocenter_disable(fex::Model::G27));
            if (SUCCEEDED(hr)) hr = transport.send(fex::force_packet(4));
            if (FAILED(hr)) { std::fprintf(stderr,"Pulse setup failed: 0x%08lx\n",static_cast<unsigned long>(hr)); return 1; }
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            hr = transport.send(fex::stop_packet);
            if (FAILED(hr)) { std::fprintf(stderr,"Stop write failed: 0x%08lx. Disconnect wheel power if force persists.\n",static_cast<unsigned long>(hr)); return 1; }
            std::puts("Pulse and stop writes completed; physical force/polarity need human verification."); return 0;
        }
        for (int i = 0; i < 3; ++i) {
            hr = transport.send(fex::stop_packet);
            if (FAILED(hr)) { std::fprintf(stderr, "Write failed: 0x%08lx\n", static_cast<unsigned long>(hr)); return 1; }
        }
        std::puts("PASS: native C++ USB stop-only transport check; no force command sent.");
        return 0;
    } catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
}
