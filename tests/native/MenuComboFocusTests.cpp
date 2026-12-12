#include "MenuComboFocus.h"
#include "ShortcutKeys.h"

#include <iostream>
#include <string>

using ScalerPhone::MenuComboFocus;

namespace {
    bool opening = true;
    int nativeFocuses = 0;
    int scrolls = 0;
    float ratio = -1.0F;
    void DefaultFocus() { ++nativeFocuses; }
    bool IsOpening() { return opening; }
    void Center(float value) { ++scrolls; ratio = value; }
}

int main()
{
    int errors = 0;
    const auto require = [&](bool observed, const char* description) {
        if (!observed) {
            std::cerr << description << '\n';
            ++errors;
        }
    };
    const MenuComboFocus full{DefaultFocus, IsOpening, Center};
    for (const int current : {0, 23, 79}) {
        nativeFocuses = scrolls = 0;
        for (int i = 0; i != 80; ++i) full.OnOption(i == current);
        require(nativeFocuses == 1 && scrolls == 1 && ratio == 0.5F,
            "Exactly the current submitted row gets default focus and centering on open, at any list index.");
    }
    opening = false;
    nativeFocuses = scrolls = 0;
    full.OnOption(true);
    require(nativeFocuses == 0 && scrolls == 0,
        "Manual scroll and keyboard navigation in an already-open popup are not reset.");
    opening = true;
    full.OnOption(true);
    require(nativeFocuses == 1 && scrolls == 1, "Reopening positions at the newly current row.");
    nativeFocuses = scrolls = 0;
    const MenuComboFocus oldDefaultOnly{DefaultFocus, nullptr, Center};
    oldDefaultOnly.OnOption(true);
    require(nativeFocuses == 1 && scrolls == 0,
        "Without an appearing query the stock default-focus API remains usable, but manual centering is not forced.");
    nativeFocuses = scrolls = 0;
    const MenuComboFocus oldScrollOnly{nullptr, IsOpening, Center};
    oldScrollOnly.OnOption(true);
    require(nativeFocuses == 0 && scrolls == 1,
        "Older hosts can still center the current row on opening without changing keyboard focus.");
    const MenuComboFocus absent{};
    absent.OnOption(true);
    require(nativeFocuses == 0 && scrolls == 1,
        "An older host without optional APIs continues to work without forcing focus.");
    nativeFocuses = scrolls = 0;
    for (int i = 0; i != 80; ++i) full.OnOption(false);
    require(nativeFocuses == 0 && scrolls == 0, "An unavailable current row leaves native ordering and focus untouched.");
    const auto layoutA = [](unsigned bits) { return bits == 0x280000u ? "'" : "/"; };
    const auto layoutB = [](unsigned bits) { return bits == 0x280000u ? "ä" : "-"; };
    using ScalerPhone::ResolveShortcutName;
    require(ResolveShortcutName(40, layoutA) == "'" && ResolveShortcutName(53, layoutA) == "/",
        "Physical scan codes 40 and 53 must remain distinct.");
    require(ResolveShortcutName(40, layoutB) == "ä" && ResolveShortcutName(53, layoutB) == "-",
        "Use the keyboard provider's names even on a non-US layout.");
    require(ResolveShortcutName(40, [](unsigned) { return ""; }) == "#40",
        "An unavailable name must not guess a US-layout character.");
    require(ResolveShortcutName(0, layoutA).empty() && ResolveShortcutName(255, layoutA).empty(),
        "Disabled and invalid shortcut IDs have no physical caption.");
    return errors ? 1 : 0;
}
