// Checks the compiler, Windows SDK headers, linker libraries and DirectInput runtime.
// Does not enumerate controllers or send any device command.
#include <windows.h>
#include <hidsdi.h>
#include <hidpi.h>
#include <setupapi.h>
#include <dinput.h>
#include <dinputd.h>
#include <cstdio>
#include <type_traits>

static_assert(sizeof(HIDP_CAPS) == 64);
static_assert(sizeof(HIDP_VALUE_CAPS) == 72);
static_assert(sizeof(HIDP_BUTTON_CAPS) == 72);
static_assert(std::is_base_of_v<IUnknown, IDirectInputEffectDriver>);

int wmain() {
    GUID hid_class{};
    HidD_GetHidGuid(&hid_class);
    if (hid_class.Data1 != 0x4d1e55b2) {
        std::fputs("Unexpected HID interface class GUID\n", stderr);
        return 1;
    }
    IDirectInput8W* input = nullptr;
    const HRESULT result = DirectInput8Create(GetModuleHandleW(nullptr),
        DIRECTINPUT_VERSION, IID_IDirectInput8W, reinterpret_cast<void**>(&input), nullptr);
    if (FAILED(result)) {
        std::fprintf(stderr, "DirectInput8Create failed: 0x%08lx\n", static_cast<unsigned long>(result));
        return 2;
    }
    input->Release();
    std::printf("PASS: MSVC %d, %zu-bit, HID and DirectInput SDK/runtime available\n",
                _MSC_FULL_VER, sizeof(void*) * 8);
    return 0;
}
