const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");
require("../../src/ui/hud/PhonePresentation.js");

const bundle = (id) => Object.fromEntries(
    fs.readFileSync(path.join(__dirname, "../../distribution/ScalerPhone/Languages", id + ".ini"), "utf8").split(/\r?\n/)
        .filter((line) => line.startsWith("hud_"))
        .map((line) => [line.slice(0, line.indexOf("=")), line.slice(line.indexOf("=") + 1)]));
const official = { en: bundle("en"), "zh-CN": bundle("zh-CN") };

const nodes = new Map();
const handlers = new Map();
const acknowledgements = [];
let now = 0;
let timeout;
const context = {
    document: { documentElement: {}, getElementById(id) {
        if (!nodes.has(id)) {
            const classes = new Map();
            const element = { hidden: id === "phone", dataset: {}, style: { setProperty(name, value) { this[name] = value; } },
                clientWidth: 248, clientHeight: 230, offsetWidth: 260, offsetHeight: 510, attributes: {}, classes,
                getBoundingClientRect: () => element.hidden ? { width: 0, height: 0 } : { width: 248, height: 230 },
                setAttribute(name, value) { this.attributes[name] = value; },
                classList: { toggle: (name, enabled) => classes.set(name, enabled) } };
            Object.defineProperty(element, "innerHTML", { set() { throw new Error("HUD attempted to insert HTML"); } });
            nodes.set(id, element);
        }
        return nodes.get(id);
    } },
    getComputedStyle: () => ({ columnGap: "8px" }),
    performance: { now: () => now },
    requestAnimationFrame: () => { throw new Error("off-screen animation frame unavailable"); },
    clearTimeout: () => { timeout = undefined; },
    setTimeout: (callback) => { timeout = callback; },
    scalerPhonePresentation: globalThis.scalerPhonePresentation,
    window: { innerWidth: 1280, innerHeight: 720, addEventListener: (event, callback) => handlers.set(event, callback),
        scalerPhoneAcknowledge: (sequence) => acknowledgements.push(sequence) }
};
const run = (filename) => vm.runInNewContext(fs.readFileSync(path.join(__dirname, "../../src/ui/hud", filename), "utf8"), context);
const markup = fs.readFileSync(path.join(__dirname, "../../src/ui/hud/SizeScaler.html"), "utf8");
assert.match(markup, /<h1>Size Scaler <span id="appVersion">1\.0\.2<\/span><\/h1>/,
    "the app title is fixed in the actual HUD markup");
const appVersion = context.document.getElementById("appVersion");
appVersion.textContent = "1.0.2";
run("PhoneView.js");
const accept = (object) => {
    const language = object.language ?? "zh-CN";
    context.window.scalerPhoneRender(JSON.stringify({ language, strings: official[language], ...object }));
};
const node = (id) => nodes.get(id);
const height = (id) => parseFloat(node(id).style.height);
const state = { name: `法劳达 "<目标>"`, actual: 1, estimatedHeightMeters: 1.82, sex: "female", canGrow: true, canShrink: true,
    step: 0.1, gts: true, personalLimit: 8, effectiveLimit: 7, backendTarget: 1.5, requested: 2,
    feedbackAgeMs: 0, gameMinutes: 675, gameClock: "11:15 AM" };

assert.equal(node("phone").hidden, true);
context.window.scalerPhoneRender("{broken");
accept({ ...state, seq: 1 });
assert.equal(node("phone").dataset.theme, "pink");
assert.equal(node("targetFigure").dataset.sex, "female");
assert.equal(node("targetName").textContent, state.name);
assert.equal(height("targetFigure"), height("comparisonFigure"));
assert.equal(node("targetFigure").style.transform, "translateX(0px)");
assert.equal(node("comparisonFigure").style.transform, "translateX(0px)");
assert.equal(node("readout").textContent, "1.00×");
assert.equal(node("sexBadge").textContent, "♀ 女性");
assert.equal(node("heightEstimate").textContent, "约 1.82 m");
assert.equal(node("limitPrimary").textContent, "上限 8.00×");
assert.equal(node("limitSecondary").textContent, "有效 7.00×");
assert.equal(node("goalBadge").textContent, "目标 2.00×");
assert.equal(node("gameClock").textContent, "11:15 AM");
assert.equal(appVersion.textContent, "1.0.2");
assert.deepEqual(acknowledgements, ["1"]);

accept({ ...state, seq: 2, appVersion: "0.6.9", appBuild: 1, appCandidate: "RC6", actual: 2, feedback: 1 });
assert.equal(appVersion.textContent, "1.0.2", "even legacy release-bearing packets cannot change the app title");
assert.equal(height("targetFigure") / height("comparisonFigure"), 2);
assert.ok(node("targetFigure").style.transform.startsWith("translateX(")
    && !node("targetFigure").style.transform.startsWith("translateX(-"), "target moves right");
assert.equal(node("grow").classes.get("active"), true);
now = 225;
timeout();
assert.equal(node("grow").classes.get("active"), false);
accept({ ...state, seq: 3, actual: 0.5, estimatedHeightMeters: null, sex: "male",
    canGrow: false, language: "en", feedback: -1 });
assert.equal(node("phone").dataset.theme, "blue");
assert.equal(node("targetFigure").dataset.sex, "male");
assert.equal(height("targetFigure") / height("comparisonFigure"), 0.5);
assert.equal(node("targetFigure").style.transform, "translateX(0px)");
assert.ok(node("comparisonFigure").style.transform.startsWith("translateX(-"), "only the larger comparison moves left");
assert.equal(node("grow").attributes["aria-disabled"], "true");
assert.equal(node("shrink").classes.get("active"), true);
assert.equal(node("heightEstimate").hidden, true);
assert.equal(node("sexBadge").textContent, "♂ Male");
assert.equal(node("targetCaption").textContent, "Target");
assert.deepEqual(acknowledgements, ["1", "2", "3"]);

accept({ ...state, seq: 4, feedback: 2 });
assert.equal(node("modeBadge").textContent, "重置体型");
assert.equal(node("modeBadge").classes.get("emphasis"), true);
accept({ seq: 5, hidden: true });
accept({ ...state, seq: 4 });
assert.equal(node("phone").hidden, true);
assert.deepEqual(acknowledgements, ["1", "2", "3", "4"]);
accept({ ...state, seq: 6, paused: true, gameMinutes: 0, gameClock: "00:00" });
assert.equal(node("phone").dataset.theme, "neutral");
assert.equal(node("readout").textContent, "—");
assert.equal(node("stage").hidden, true);
assert.equal(node("heightEstimate").hidden, true);
assert.equal(node("shrink").attributes["aria-disabled"], "true");
assert.equal(node("gameClock").textContent, "00:00");
accept({ ...state, seq: 7 });
accept({ ...state, seq: 8 });
assert.deepEqual(acknowledgements, ["1", "2", "3", "4", "6", "7", "8"], "layout acknowledges without animation frames");
accept({ ...state, seq: 9, actual: 1.21, requested: 7, backendTarget: 1.5, gameMinutes: 1439, gameClock: "23:59",
    deferredScale: true, awaitingSettle: true, femaleHuman: false });
assert.equal(node("atLimit").hidden, true, "a requested cap is not the actual cap");
assert.equal(node("readout").textContent, "1.21×", "the visual scale remains separate from the capped goal");
assert.equal(node("phone").dataset.theme, "pink", "all female targets use the pink theme");
assert.equal(node("gameClock").textContent, "23:59");
assert.equal(node("modeBadge").textContent, "待生效");
assert.equal(node("goalBadge").textContent, "目标 7.00×");
accept({ ...state, seq: 10, actual: 0.80, requested: null, backendTarget: 0.80, personalLimit: 1.003, effectiveLimit: 1,
    hudCorner: 3, hudScale: 115, marginX: 6, marginY: 7 });
assert.equal(node("phone").dataset.theme, "pink");
assert.equal(node("targetFigure").dataset.sex, "female");
assert.equal(node("grow").attributes["aria-disabled"], "false");
assert.equal(node("readout").textContent, "0.80×");
assert.equal(node("goalBadge").hidden, true);
assert.equal(node("limitPrimary").textContent, "上限 1.00×");
assert.equal(node("limitSecondary").hidden, true);
assert.equal(node("phone").dataset.hudCorner, "3");
assert.ok(Math.abs(Number(node("phone").style["--hud-scale"]) - (720 * 0.93 - 6) / 510) < 1e-12);
assert.equal(node("phone").style["--margin-x"], "6vw");
assert.equal(node("phone").style["--margin-y"], "7vh");
context.window.innerHeight = 420;
handlers.get("resize")();
assert.ok(Number(node("phone").style["--hud-scale"]) < 1, "a small viewport clamps HUD scale");
assert.equal(height("targetFigure") / height("comparisonFigure"), 0.8, "HUD scaling preserves figures' logical ratio");
context.window.innerHeight = 720;
accept({ ...state, seq: 11, actual: 1, requested: null, backendTarget: 1.01, sex: "male",
    canGrow: false, effectiveLimit: 1, feedback: 3 });
assert.equal(node("targetFigure").dataset.sex, "male", "rebinding replaces the prior silhouette");
assert.equal(node("goalBadge").textContent, "目标 1.01×");
assert.equal(node("atLimit").textContent, "已达上限");
assert.equal(node("stepBadge").classes.get("emphasis"), true);
accept({ ...state, seq: 12, actual: 1.23, gts: false, gtsReference: true, effectiveLimit: 9.8, personalLimit: 1.65 });
assert.equal(node("limitPrimary").textContent, "缩放 1.23×");
assert.equal(node("limitSecondary").textContent, "上限 1.65×");
assert.equal(node("limitSecondary").hidden, false);
assert.equal(node("grow").attributes["aria-disabled"], "false");
accept({ ...state, seq: 13, actual: 1.23, gts: false, gtsReference: true, backendFallback: true, effectiveLimit: 10, personalLimit: null });
assert.equal(node("limitPrimary").textContent, "缩放 1.23×");
assert.equal(node("limitSecondary").textContent, "上限 未知");
assert.equal(node("writeStatus").textContent, "已回退原版");
accept({ ...state, seq: 14, gts: false, gtsReference: true, writesBlocked: true, feedback: -1 });
assert.equal(node("grow").attributes["aria-disabled"], "true");
assert.equal(node("shrink").attributes["aria-disabled"], "true");
assert.equal(node("shrink").classes.get("active"), false);
assert.equal(node("readout").textContent, "1.00×");
accept({ ...state, seq: 15, deferredScale: true, immediate: false });
assert.equal(node("modeBadge").textContent, "延迟");
accept({ ...state, seq: 16, language: "en", immediate: true });
assert.equal(node("modeBadge").textContent, "Instant target");
accept({ seq: 17, heartbeat: true });
assert.equal(node("modeBadge").textContent, "Instant target");
assert.equal(acknowledgements.at(-1), "17");
let seq = 17;
const publish = (changes) => accept({ ...state, ...changes, seq: ++seq });

for (const [requested, backendTarget] of [[1.2161195, 1.0885555], [null, 1.2161195]]) {
    publish({ actual: 1.0885555, requested, backendTarget, deferredScale: true, awaitingSettle: !!requested });
    assert.equal(node("readout").textContent, "1.09\u00D7");
    assert.equal(node("goalBadge").textContent, "\u76EE\u6807 1.22\u00D7");
}

const lengthCases = fs.readFileSync(path.join(__dirname, "LengthFormatCases.tsv"), "utf8")
    .trimEnd().split(/\r?\n/).slice(1);
for (const row of lengthCases) {
    const [input, metric = "", imperial = ""] = row.split("\t");
    const estimatedHeightMeters = input === "missing" ? undefined : Number(input);
    for (const [lengthUnit, expected] of [[0, metric], [1, imperial]]) {
        publish({ estimatedHeightMeters, lengthUnit, language: "en" });
        assert.equal(node("heightEstimate").textContent, expected ? "≈ " + expected : "", `${input} unit ${lengthUnit}`);
        assert.equal(node("heightEstimate").hidden, !expected);
        assert.equal(node("readout").textContent, "1.00×");
        assert.equal(node("stepBadge").textContent, "Step 0.10×");
        assert.equal(node("goalBadge").textContent, "Goal 2.00×");
        assert.equal(node("limitPrimary").textContent, "Limit 8.00×");
        assert.equal(node("limitSecondary").textContent, "Effective 7.00×");
    }
}
publish({ lengthUnit: 1 });
assert.equal(node("heightEstimate").textContent, "约 6′ 0″");
publish({ lengthUnit: 0 });
assert.equal(node("heightEstimate").textContent, "约 1.82 m", "unit-only update restores Metric immediately");
console.log(`PASS ${lengthCases.length} shared length vectors (both units), live switching and dimensionless badges`);

publish({ actual: 1.23, gts: false, gtsReference: false, personalLimit: 1.65 });
assert.equal(node("limitPrimary").textContent, "缩放 1.23×");
assert.equal(node("limitSecondary").textContent, "");
assert.equal(node("limitSecondary").hidden, true);
for (const [gtsReference, personalLimit, secondary] of [[true, 1.65, "Limit 1.65×"], [true, null, "Limit Unknown"], [false, null, ""]]) {
    publish({ actual: 1.23, gts: false, gtsReference, personalLimit, language: "en" });
    assert.equal(node("limitPrimary").textContent, "Scale 1.23×");
    assert.equal(node("limitSecondary").textContent, secondary);
    assert.equal(node("limitSecondary").hidden, secondary === "");
}
publish({ actual: null, gts: false, gtsReference: true, personalLimit: 1.65 });
assert.equal(node("limitPrimary").hidden, true);
assert.equal(node("limitSecondary").hidden, true);

context.window.innerHeight = 1280;
for (const [hudScale, expected] of [[100, 1.15], [50, 0.575], [200, 2.3], [49, 1.15], [201, 1.15]]) {
    publish({ hudScale });
    assert.equal(node("phone").style["--hud-scale"], String(expected), `HUDScale=${hudScale}`);
}
context.window.innerWidth = 600;
handlers.get("resize")();
publish({ hudScale: 200 });
assert.ok(Math.abs(Number(node("phone").style["--hud-scale"]) - (600 * 0.97 - 6) / 260) < 1e-12);
context.window.innerWidth = 20;
handlers.get("resize")();
assert.equal(node("phone").style["--hud-scale"], "0.1");
context.window.innerWidth = 1280;

publish({ actual: 0.5, playerComparison: true, playerComparisonScale: 2, playerSex: "female" });
assert.equal(node("phone").dataset.playerComparison, "true");
assert.equal(node("comparisonFigure").dataset.sex, "female");
assert.equal(node("comparisonCaption").textContent, "玩家 2.00×");
assert.equal(height("targetFigure") / height("comparisonFigure"), 0.25);
publish({ actual: 2, playerComparison: true, playerComparisonScale: 0, language: "en" });
assert.equal(node("phone").dataset.playerComparison, "false");
assert.equal(node("comparisonFigure").dataset.sex, "unknown");
assert.equal(node("comparisonCaption").textContent, "1.00×");
assert.equal(height("targetFigure") / height("comparisonFigure"), 2);
for (const [english, target] of [[false, "当前"], [true, "Target"]]) {
    for (const actual of [0.5, 1, 2]) {
        publish({ actual, playerComparison: true, playerComparisonScale: 0.5, targetIsPlayer: true, playerSex: "female", language: english ? "en" : "zh-CN" });
        assert.equal(node("phone").dataset.playerComparison, "false");
        assert.equal(node("targetCaption").textContent, target);
        assert.equal(node("comparisonCaption").textContent, "1.00×");
        assert.equal(node("comparisonFigure").dataset.sex, "unknown");
        assert.equal(height("targetFigure") / height("comparisonFigure"), actual);
    }
}
publish({ actual: 2, playerComparison: false, playerComparisonScale: 0.5, targetIsPlayer: true, playerSex: "female" });
assert.equal(node("phone").dataset.playerComparison, "false");
assert.equal(node("comparisonFigure").dataset.sex, "unknown");
assert.equal(node("targetCaption").textContent, "当前");
assert.equal(node("comparisonCaption").textContent, "1.00×");
assert.equal(height("targetFigure") / height("comparisonFigure"), 2);

const previousScale = node("phone").style["--hud-scale"];
node("phone").offsetWidth = 0;
node("phone").offsetHeight = 0;
handlers.get("resize")();
assert.equal(node("phone").style["--hud-scale"], previousScale);
assert.deepEqual([...handlers.keys()], ["resize"]);
console.log("PASS live HUD data, both ratios, button feedback, localization, render acknowledgements and stale packet rejection");

publish({ actual: .05, canGrow: true, canShrink: false, feedback: -1, feedbackAgeMs: 0 });
assert.equal(node("grow").attributes["aria-disabled"], "false");
assert.equal(node("shrink").attributes["aria-disabled"], "true");
assert.equal(node("shrink").classes.get("active"), false);
publish({ actual: 10.05, canGrow: false, canShrink: true, feedback: 1, feedbackAgeMs: 0 });
assert.equal(node("grow").attributes["aria-disabled"], "true");
assert.equal(node("grow").classes.get("active"), false);
assert.equal(node("shrink").attributes["aria-disabled"], "false");

const injection = '<img src=x onerror=alert(1)>';
publish({ paused: true, language: "ja-JP", strings: { hud_paused: injection, hud_resume_hint: "再開してください" } });
assert.equal(context.document.documentElement.lang, "ja-JP");
assert.equal(node("targetName").textContent, injection);
assert.equal(node("emptyHint").textContent, "再開してください");
assert.equal(node("targetName").innerHTML, undefined);
console.log("PASS third-party Unicode, live language switch and inert markup");

const nativeFixture = process.env.SCALERPHONE_HUD_TEST_PACKET
    || path.resolve(__dirname, "../../build/windows-production/HudTestPacket.json");
if (fs.existsSync(nativeFixture)) {
    const packet = JSON.parse(fs.readFileSync(nativeFixture, "utf8"));
    assert.equal(packet.language, "ja-JP");
    assert.equal(packet.strings.hud_shrink, "SHRINK", "missing translation uses the compiled English fallback");
    publish(packet);
    assert.equal(context.document.documentElement.lang, "ja-JP");
    assert.equal(node("targetName").textContent, injection);
    assert.equal(node("emptyHint").textContent, "再開してください");
    assert.equal(node("growLabel").textContent, "拡大");
    assert.equal(appVersion.textContent, "1.0.2", "the real native packet leaves the app title unchanged");
    for (const key of ["appVersion", "appBuild", "appCandidate"]) assert.equal(Object.hasOwn(packet, key), false);
    assert.equal(node("targetName").innerHTML, undefined);
    assert.equal(packet.lengthUnit, 1);
    assert.equal(node("gameClock").textContent, "15:25", "saved C++ clock format reaches the HUD");
    publish({ ...packet, paused: false, actual: 1 });
    assert.equal(node("heightEstimate").textContent, "≈ 6′ 0″", "the native packet supplies the saved Imperial preference");
    assert.equal(node("grow").attributes["aria-disabled"], "false");
    assert.equal(node("shrink").attributes["aria-disabled"], "true");
    publish({ paused: true, language: "en" });
    assert.equal(node("targetName").textContent, "Controls paused");
    console.log("PASS native catalog, saved language ID, real C++ HUD packet and safe live DOM switch");
} else {
    console.log("SKIP native HUD packet integration (run build-m1.cmd on Windows first)");
}
