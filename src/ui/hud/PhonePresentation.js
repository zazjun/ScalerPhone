globalThis.scalerPhonePresentation = function phonePresentation(state, area) {
    const active = state.targetValid === true;
    const growthDisabled = !active || state.canGrow !== true;
    const shrinkDisabled = !active || state.canShrink === false;
    const actual = active && Number.isFinite(state.actual) && state.actual > 0 ? state.actual : 1;
    let ratio = actual;
    if (active && Number.isFinite(state.comparisonScale) && state.comparisonScale > 0) {
        ratio = Math.max(Number.MIN_VALUE, Math.min(actual / state.comparisonScale, Number.MAX_VALUE));
    }
    const aspect = 0.55;
    const gap = Math.min(area.gap, area.width);
    const maximum = Math.max(0, Math.min(area.height, (area.width - gap) / (2 * aspect)));
    const target = maximum * Math.min(1, ratio);
    const comparison = maximum * Math.min(1, 1 / ratio);
    // Move only the larger figure toward the center, keeping the reference position stable.
    const progress = Math.min(1, Math.abs(Math.log10(ratio)));
    const centerTravel = (area.width + gap) / 4;
    const targetShift = ratio > 1 ? progress * centerTravel : 0;
    const comparisonShift = ratio < 1 ? -progress * centerTravel : 0;
    const recent = active && Number.isFinite(state.feedbackAgeMs)
        && state.feedbackAgeMs >= 0 && state.feedbackAgeMs < 220;
    let feedback = null;
    if (recent && !shrinkDisabled && state.feedback === "shrink") feedback = "shrink";
    if (recent && !growthDisabled && state.feedback === "grow") feedback = "grow";
    return { target, comparison, targetWidth: target * aspect, comparisonWidth: comparison * aspect,
        targetShift, comparisonShift,
        growthDisabled, shrinkDisabled, feedback };
};


globalThis.scalerPhonePresentation.formatText = function formatText(pattern, ...args) {
    if (typeof pattern !== "string") return "";
    const limit = 16384;
    let result = "";
    let start = 0;
    for (const match of pattern.matchAll(/\{([0-9]+)\}/g)) {
        const index = Number(match[1]);
        result += pattern.slice(start, match.index) + (index < args.length ? String(args[index]) : match[0]);
        start = match.index + match[0].length;
        if (result.length >= limit) break;
    }
    if (result.length < limit) result += pattern.slice(start, start + limit - result.length);
    result = result.slice(0, limit);
    return /[\uD800-\uDBFF]$/.test(result) ? result.slice(0, -1) : result;
};

// Height thresholds and precision match FormatLength in ScreenPresentation.h.
globalThis.scalerPhonePresentation.formatLength = function formatLength(meters, unit, strings) {
    if (!Number.isFinite(meters) || meters <= 0) return "";
    const label = (key, ...values) => scalerPhonePresentation.formatText(strings?.[key], ...values);
    if (unit !== 1) {
        if (meters < 0.01) return label("hud_millimeters", (meters * 1000).toFixed(1));
        if (meters < 10) return label("hud_meters", meters.toFixed(2));
        if (meters < 100) return label("hud_meters", meters.toFixed(1));
        if (meters < 1000) return label("hud_meters", meters.toFixed(0));
        if (meters < 1e6) return label("hud_kilometers", (meters / 1000).toFixed(meters < 1e4 ? 2 : 1));
        return label("hud_kilometers", (meters / 1000).toExponential(2));
    }

    const metersPerInch = 0.0254;
    const metersPerFoot = 0.3048;
    const metersPerMile = 1609.344;
    const inchesPerFoot = 12;
    const compactFeet = 100;
    if (meters >= metersPerMile) {
        const miles = meters / metersPerMile;
        return label("hud_miles", miles >= 1000 ? miles.toExponential(2) : miles.toFixed(2));
    }
    const feet = meters / metersPerFoot;
    if (feet >= compactFeet) return label("hud_feet", feet.toFixed(0));

    const inches = meters / metersPerInch;
    if (meters < metersPerFoot) {
        const number = inches.toFixed(inches < 1 ? 2 : 1);
        if (number === "12.0") return label("hud_feet_inches", 1, 0);
        return label("hud_inches", number === "0.00" ? inches.toExponential(2) : number);
    }
    const rounded = Math.round(inches);
    if (rounded >= compactFeet * inchesPerFoot) return label("hud_feet", compactFeet);
    return label("hud_feet_inches", Math.floor(rounded / inchesPerFoot), rounded % inchesPerFoot);
};
