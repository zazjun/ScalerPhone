const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");



require("../../src/ui/hud/PhonePresentation.js");

const bundle = (id) => Object.fromEntries(
    fs.readFileSync(path.join(__dirname, "../../distribution/ScalerPhone/Languages", id + ".ini"), "utf8").split(/\r?\n/)
        .filter((line) => line.startsWith("hud_"))
        .map((line) => [line.slice(0, line.indexOf("=")), line.slice(line.indexOf("=") + 1)]));
const english = bundle("en");
const display = globalThis.scalerPhonePresentation;
const area = { width: 248, height: 235, gap: 8 };
const normal = { actual: 1, targetValid: true, canGrow: true, canShrink: true };
const initial = display(normal, area);
assert.equal(initial.target, initial.comparison, "1× must draw equal heights");
assert.equal(initial.targetShift, 0);
assert.equal(initial.comparisonShift, 0);
assert.ok(initial.target >= 210, "neutral silhouettes should use the available figure area");
assert.equal(display({ ...normal, baseline: 1.08 }, area).target, initial.target, "neutral is overall 1×");
const grown = display({ ...normal, actual: 2, feedback: "grow", feedbackAgeMs: 60 }, area);
assert.equal(grown.target, initial.target, "the target stays fixed above 1×");
assert.ok(grown.comparison < initial.comparison, "growth must shrink the comparison figure");
assert.equal(grown.target / grown.comparison, 2);
assert.ok(grown.targetShift > 0 && grown.comparisonShift === 0, "only the larger target moves");
assert.equal(grown.feedback, "grow");
const reduced = display({ ...normal, actual: 0.5, feedback: "shrink", feedbackAgeMs: 60 }, area);
assert.equal(reduced.comparison, initial.comparison, "the comparison figure stays fixed below 1×");
assert.ok(reduced.target < initial.target, "shrink must reduce the target figure");
assert.equal(reduced.target / reduced.comparison, 0.5);
assert.equal(reduced.targetShift, 0);
assert.equal(reduced.comparisonShift, -grown.targetShift);
assert.equal(reduced.feedback, "shrink");
const locked = display({ ...normal, canGrow: false, feedback: "grow", feedbackAgeMs: 1 }, area);
assert.equal(locked.growthDisabled, true);
assert.equal(locked.feedback, null);
assert.equal(display({ ...normal, canGrow: false, feedback: "shrink", feedbackAgeMs: 1 }, area).feedback, "shrink");
const shrinkLocked = display({ ...normal, canShrink: false, feedback: "shrink", feedbackAgeMs: 1 }, area);
assert.equal(shrinkLocked.shrinkDisabled, true);
assert.equal(shrinkLocked.growthDisabled, false);
assert.equal(shrinkLocked.feedback, null);
assert.equal(display({ ...normal, feedback: "grow", feedbackAgeMs: 500 }, area).feedback, null);
assert.equal(display({ ...normal, actual: NaN }, area).comparison, initial.comparison);
assert.equal(display({ ...normal, targetValid: false, feedback: "shrink", feedbackAgeMs: 5 }, area).feedback, null);
for (const actual of [0.01, 0.1, 0.25, 0.5, 0.99, 1, 1.01, 2, 3.5, 5, 10, 100]) {
    for (const box of [area, { width: 172, height: 185, gap: 8 }, { width: 270, height: 170, gap: 8 }]) {
        const figures = display({ ...normal, actual }, box);
        const neutral = display(normal, box);
        assert.ok(Math.abs(figures.target / figures.comparison - actual) < 1e-12, "preserve the displayed ratio");
        const usedWidth = figures.targetWidth + figures.comparisonWidth + box.gap;
        const usedHeight = Math.max(figures.target, figures.comparison);
        assert.ok(usedWidth <= box.width + 1e-9 && usedHeight <= box.height + 1e-9, "no clipping");
        assert.equal(usedHeight, neutral.target, "the larger silhouette keeps its neutral size");
        const targetOrigin = (box.width - box.gap) / 4;
        const comparisonOrigin = box.width - targetOrigin;
        if (actual > 1) assert.equal(figures.comparisonShift, 0, "the smaller comparison stays put");
        if (actual < 1) assert.equal(figures.targetShift, 0, "the smaller target stays put");
        const left = targetOrigin + figures.targetShift - figures.targetWidth / 2;
        const right = comparisonOrigin + figures.comparisonShift + figures.comparisonWidth / 2;
        assert.ok(left >= -1e-9 && right <= box.width + 1e-9, "motion stays within the stage");
        if (actual >= 10) {
            assert.equal(targetOrigin + figures.targetShift, box.width / 2, "larger figure reaches center");
            assert.equal(figures.comparisonShift, display({ ...normal, actual: 10 }, box).comparisonShift);
        } else if (actual <= 0.1) {
            assert.equal(comparisonOrigin + figures.comparisonShift, box.width / 2, "mirror reaches center");
            assert.equal(figures.targetShift, display({ ...normal, actual: 0.1 }, box).targetShift);
        }
        assert.ok(Math.abs(neutral.targetWidth * 2 + box.gap - box.width) < 1e-9
            || Math.abs(neutral.target - box.height) < 1e-9, "the neutral pair uses the available area");
    }
}
assert.equal(display(normal, { width: 0, height: 0, gap: 8 }).target, 0, "hidden views defer geometry");
for (const [actual, comparisonScale, expected] of [[2, 2, 1], [2, 0.5, 4], [0.5, 2, 0.25],
    [5, 0.5, 10], [0.5, 5, 0.1], [20, 0.5, 40], [0.5, 20, 0.025]]) {
    const relative = display({ ...normal, actual, comparisonScale }, area);
    assert.deepEqual(relative, display({ ...normal, actual: expected }, area), "use the relative ratio for heights and shifts");
}
for (const comparisonScale of [undefined, 0, -1, NaN, Infinity]) {
    assert.deepEqual(display({ ...normal, actual: 2, comparisonScale }, area), display({ ...normal, actual: 2 }, area));
}
console.log("PASS neutral and player-relative geometry, bounds, growth lock and feedback");

const lengthCases = fs.readFileSync(path.join(__dirname, "LengthFormatCases.tsv"), "utf8")
    .trimEnd().split(/\r?\n/).slice(1);
for (const row of lengthCases) {
    const [input, metric = "", imperial = ""] = row.split("\t");
    const meters = input === "missing" ? undefined : Number(input);
    assert.equal(display.formatLength(meters, 0, english), metric, `${input} metric`);
    assert.equal(display.formatLength(meters, 1, english), imperial, `${input} imperial`);
    assert.equal(display.formatLength(meters, undefined, english), metric, `${input} legacy payload`);
}
assert.equal(display.formatLength(1.82, 2, english), "1.82 m", "unknown unit uses Metric");
console.log(`PASS ${lengthCases.length} shared length vectors (3 unit modes per vector) and invalid unit fallback`);

assert.equal(display.formatText("{1} = {0} / {0} / {99} / {bad}", "<x>{1}", "目標"),
    "目標 = <x>{1} / <x>{1} / {99} / {bad}");
console.log("PASS reordered, repeated and malformed placeholders");
