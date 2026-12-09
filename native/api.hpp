#pragma once
#include "core.hpp"
#include "models.hpp"
#include <dinputd.h>

namespace fex {
inline constexpr CLSID driver_clsid = formula_clsid;
struct Snapshot {
    DWORD size = sizeof(Snapshot);
    Packet last_packet = stop_packet;
    DWORD samples = 0;
    HRESULT fault = S_OK;
    BOOL hardware_enabled = FALSE;
};
using CreateSimulation = HRESULT (WINAPI*)(IDirectInputEffectDriver**);
using CreateModelSimulation = HRESULT (WINAPI*)(DWORD,IDirectInputEffectDriver**);
using GetSnapshot = HRESULT (WINAPI*)(IDirectInputEffectDriver*, Snapshot*);
struct Diagnostics {
    DWORD size = sizeof(Diagnostics);
    DWORD downloads = 0, starts = 0, hardware_sessions = 0;
    DWORD output_limit = 8;
};
using GetDiagnostics = HRESULT (WINAPI*)(Diagnostics*);
}
