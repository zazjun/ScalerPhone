#include "InputGate.h"

#include <dinput.h>
#include <iostream>

static_assert(DIK_UP == 0xC8 && DIK_DOWN == 0xD0 && DIK_LEFT == 0xCB && DIK_RIGHT == 0xCD);
static_assert(DIK_UP != DIK_NUMPAD8 && DIK_DOWN != DIK_NUMPAD2);
static_assert(DIK_LEFT != DIK_NUMPAD4 && DIK_RIGHT != DIK_NUMPAD6);

int main()
{
    struct Case
    {
        const char* label;
        bool mouse;
        unsigned key;
        bool visible;
        bool gameplay;
        bool menu;
        bool foreground;
        bool expected;
    };

    const Case cases[] = {
        { "wheel up in an active preview", true, 8, true, true, false, true, true },
        { "wheel down in an active preview", true, 9, true, true, false, true, true },
        { "preview closed or unavailable", true, 8, false, true, false, true, false },
        { "vanilla menu or loading", true, 8, true, false, false, true, false },
        { "framework menu open", true, 9, true, true, true, true, false },
        { "window unfocused", true, 9, true, true, false, false, false },
        { "mouse button", true, 0, true, true, false, true, false },
        { "keyboard code overlaps wheel up", false, 8, true, true, false, true, false },
        { "movement key", false, DIK_W, true, true, false, true, false },
        { "arrow key", false, DIK_UP, true, true, false, true, false }
    };

    for (const auto& test : cases) {
        if (ScalerPhone::ConsumeWheel(test.mouse, test.key, test.visible, test.gameplay,
                                     test.menu, test.foreground) != test.expected) {
            std::cerr << "Failed: " << test.label << '\n';
            return 1;
        }
    }
    std::cout << "10 input-gate cases passed\n";
}
