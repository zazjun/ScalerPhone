#include "MenuComboFocus.h"
#include "ShortcutKeys.h"

#include <iostream>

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
    using ScalerPhone::UseResetSlashCaption;
    require(UseResetSlashCaption(40, true), "The physical quote key has the requested slash in the closed Reset field.");
    require(!UseResetSlashCaption(40, false), "The open key list must keep the physical quote key's distinguishable name.");
    require(!UseResetSlashCaption(53, true) && !UseResetSlashCaption(0, true),
        "Choosing real slash or disabling a shortcut preserves the ordinary caption.");
    return errors ? 1 : 0;
}
