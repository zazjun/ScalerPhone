#include "MenuLayout.h"

#include <cmath>
#include <iostream>

using ScalerPhone::MenuLayout::PlanRow;
using ScalerPhone::MenuLayout::CheckboxLabel;
using ScalerPhone::MenuLayout::PlanCheckboxLabel;

int main()
{
    int errors = 0;
    const auto require = [&](bool actual, const char* description) {
        if (!actual) {
            std::cerr << description << '\n';
            ++errors;
        }
    };
    const auto standard = PlanRow(1200.0F, 24.0F, 260.0F);
    require(standard.labelBeside && std::abs(standard.controlWidth - 840.0F) < 0.1F
        && standard.controlWidth + standard.labelGap + 260.0F <= 1200.0F,
        "A wide page uses left-starting 70%-width controls and keeps adjacent labels inside the viewport.");
    const auto longButFits = PlanRow(800.0F, 20.0F, 275.0F);
    require(longButFits.labelBeside && longButFits.controlWidth < 560.0F
        && longButFits.controlWidth + longButFits.labelGap + 275.0F <= 800.0F,
        "An adjacent label may reduce the shared width rather than clip.");
    const auto narrow = PlanRow(285.0F, 18.0F, 155.0F);
    require(!narrow.labelBeside && narrow.labelGap == 0.0F && narrow.controlWidth == 285.0F,
        "A narrow page puts the wrapped label above its full-width control.");
    require(!PlanRow(560.0F, 30.0F, 240.0F).labelBeside,
        "Large-font labels trigger stacking at a width where a smaller font fits.");
    require(!PlanRow(560.0F, 18.0F, 430.0F).labelBeside, "Long translations do not collide with numeric fields.");
    require(PlanRow(0.0F, 18.0F, 155.0F).controlWidth == 0.0F,
        "A zero-width host keeps native sizing.");
    require(PlanCheckboxLabel(560.0F, 24.0F, 34.0F, 200.0F, true) == CheckboxLabel::native,
        "Ordinary square toggles retain the native label and click behavior.");
    require(PlanCheckboxLabel(260.0F, 24.0F, 34.0F, 240.0F, true) == CheckboxLabel::wrapped,
        "Long checkbox labels wrap beside the square where there is room.");
    require(PlanCheckboxLabel(37.0F, 24.0F, 34.0F, 240.0F, true) == CheckboxLabel::stacked,
        "The label stacks rather than falling outside an extremely narrow viewport.");
    require(PlanCheckboxLabel(260.0F, 24.0F, 34.0F, 240.0F, false) == CheckboxLabel::native,
        "Without optional label-click support, keep the clickable native checkbox label.");
    using ScalerPhone::MenuLayout::PlanAdjacentPair;
    const auto readouts = PlanAdjacentPair(600.0F, 18.0F, 170.0F, 240.0F, 0.0F);
    require(readouts.beside && readouts.gap > 0.0F && 410.0F + readouts.gap <= 600.0F,
        "Short complete localized records can share one readable row.");
    require(!PlanAdjacentPair(330.0F, 18.0F, 170.0F, 240.0F, 0.0F).beside,
        "A long target name or status reflows to a second line rather than clipping.");
    require(PlanAdjacentPair(270.0F, 18.0F, 104.0F, 110.0F, 32.0F).beside,
        "Confirm and Cancel can sit side by side when both captions and frames fit.");
    require(!PlanAdjacentPair(244.0F, 18.0F, 104.0F, 110.0F, 32.0F).beside,
        "Buttons stack if the captions fit but frame padding does not.");
    require(!PlanAdjacentPair(245.0F, 26.0F, 104.0F, 110.0F, 36.0F).beside,
        "A larger font does not force cropped action captions.");
    require(!PlanAdjacentPair(0.0F, 18.0F, 104.0F, 110.0F, 32.0F).beside,
        "A host lacking width metrics uses independent native rows.");
    return errors ? 1 : 0;
}
