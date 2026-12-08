(() => {
    "use strict";
    const element = (id) => document.getElementById(id);
    const phone = element("phone");
    const figures = element("figures");
    const targetFigure = element("targetFigure");
    const comparisonFigure = element("comparisonFigure");
    const grow = element("grow");
    const shrink = element("shrink");
    let latest;
    let sequence = 0;
    let receivedAt = 0;
    let feedbackTimer;

    const positive = (value) => Number.isFinite(value) && value > 0;
    const compact = (value) => value < 0.01 || value >= 1000 ? value.toExponential(2) : value.toFixed(2);
    const bounded = (value, min, max, fallback) => Number.isInteger(value) && value >= min && value <= max ? value : fallback;

    function gameClock(minutes, unavailable) {
        if (!Number.isInteger(minutes) || minutes < 0 || minutes >= 1440) return unavailable;
        return String(Math.floor(minutes / 60)).padStart(2, "0") + ":" + String(minutes % 60).padStart(2, "0");
    }

    function setLabel(id, label) {
        const node = element(id);
        if (!node) return;
        node.textContent = label;
        node.hidden = !label;
    }

    function render() {
        if (!latest || phone.hidden) return;
        const sample = latest;
        const strings = sample.strings;
        const text = (key) => typeof strings?.[key] === "string" ? strings[key] : "";
        const label = (key, ...args) => scalerPhonePresentation.formatText(text(key), ...args);
        const ratio = (value) => label("hud_ratio", compact(value));
        document.documentElement.lang = typeof sample.language === "string" ? sample.language : "";
        element("stage").setAttribute("aria-label", text("hud_silhouette"));
        setLabel("growLabel", text("hud_grow"));
        setLabel("shrinkLabel", text("hud_shrink"));
        setLabel("network", text("hud_network"));
        const active = sample.paused !== true && positive(sample.actual);
        const writable = active && sample.writesBlocked !== true;
        const playerComparison = sample.playerComparison === true && sample.targetIsPlayer !== true
            && positive(sample.playerComparisonScale);
        const playerScale = playerComparison ? sample.playerComparisonScale : null;

        phone.dataset.theme = active ? (sample.sex === "female" ? "pink" : "blue") : "neutral";
        phone.dataset.state = active ? "active" : sample.paused ? "paused" : "unbound";
        phone.dataset.playerComparison = String(playerComparison);
        targetFigure.dataset.sex = sample.sex || "unknown";
        comparisonFigure.dataset.sex = playerComparison ? sample.playerSex || "unknown" : "unknown";
        element("gameClock").textContent = gameClock(sample.gameMinutes, text("hud_unavailable_time"));
        const version = typeof sample.appVersion === "string" && /^\d+\.\d+\.\d+$/.test(sample.appVersion)
            ? "v" + sample.appVersion : "";
        const build = Number.isSafeInteger(sample.appBuild) && sample.appBuild > 0 ? "." + sample.appBuild : "";
        setLabel("appVersion", version ? version + build : "");

        const readoutText = active ? ratio(sample.actual) : text("hud_unavailable_value");
        element("readout").textContent = readoutText;
        element("readout").dataset.size = readoutText.length > 6 ? "long" : "normal";
        element("targetName").textContent = sample.paused ? text("hud_paused")
            : sample.name || text("hud_unbound");
        setLabel("sexBadge", !active ? "" : sample.sex === "female" ? text("hud_female")
            : sample.sex === "male" ? text("hud_male") : "");
        const estimate = active ? scalerPhonePresentation.formatLength(sample.estimatedHeightMeters, sample.lengthUnit, strings) : "";
        setLabel("heightEstimate", estimate ? label("hud_height", estimate) : "");

        const native = active && !sample.gts;
        const personal = active && positive(sample.personalLimit) ? sample.personalLimit : null;
        const effective = active && positive(sample.effectiveLimit) ? sample.effectiveLimit : null;
        const separateLimits = active && sample.gts && personal !== null && effective !== null
            && Math.abs(personal - effective) >= 0.005;
        const primary = native ? label("hud_native_scale", readoutText)
            : personal !== null || effective !== null ? label("hud_limit", ratio(personal ?? effective)) : "";
        const secondary = native && sample.gtsReference === true
            ? label("hud_limit", personal !== null ? ratio(personal) : text("hud_unknown"))
            : separateLimits ? label("hud_effective_limit", ratio(effective)) : "";
        setLabel("limitPrimary", primary);
        setLabel("limitSecondary", secondary);
        const writesBlocked = !sample.paused && sample.writesBlocked === true;
        const fallback = !sample.paused && sample.backendFallback === true;
        const status = writesBlocked ? (fallback ? text("hud_fallback_blocked")
            : text("hud_writes_blocked"))
            : fallback ? text("hud_native_fallback") : "";
        setLabel("writeStatus", status);
        element("writeStatusRow").hidden = !status;
        setLabel("atLimit", !writesBlocked && effective !== null && sample.actual >= effective - 0.0001
            ? text("hud_at_limit") : "");

        const age = sample.feedbackAgeMs + performance.now() - receivedAt;
        const recent = writable && age >= 0 && age < 220;
        const requested = positive(sample.requested) ? sample.requested : null;
        const goal = requested ?? (positive(sample.backendTarget) && Math.abs(sample.backendTarget - sample.actual) > 0.005
            ? sample.backendTarget : null);

        const stepText = positive(sample.step) ? label("hud_step", ratio(sample.step)) : "";
        const goalText = active && goal !== null ? label("hud_goal", ratio(goal)) : "";
        const motion = sample.immediate ? (sample.gts ? text("hud_immediate_target") : text("hud_immediate"))
            : sample.deferredScale ? text("hud_delayed") : text("hud_smooth");
        setLabel("modeBadge", active && sample.awaitingSettle ? text("hud_pending")
            : recent && sample.feedback === 2 ? text("hud_reset")
            : motion);
        setLabel("stepBadge", stepText);
        setLabel("goalBadge", goalText);
        const sepStep = element("sepStep");
        if (sepStep) sepStep.hidden = !stepText;
        const sepGoal = element("sepGoal");
        if (sepGoal) sepGoal.hidden = !goalText;

        element("modeBadge").classList.toggle("emphasis", (active && sample.awaitingSettle) || (recent && sample.feedback === 2));
        element("stepBadge").classList.toggle("emphasis", recent && sample.feedback === 3);

        // The stage wrapper keeps its flex slot in every state, so the handset never collapses.
        element("stage").hidden = !active;
        const stageEmpty = element("stageEmpty");
        if (stageEmpty) {
            stageEmpty.hidden = active;
            setLabel("emptyHint", sample.paused
                ? text("hud_resume_hint")
                : text("hud_bind_hint"));
        }
        const targetCaption = element("targetCaption");
        const comparisonCaption = element("comparisonCaption");
        targetCaption.textContent = text("hud_target");
        comparisonCaption.textContent = playerComparison ? label("hud_player", ratio(playerScale)) : ratio(1);

        const area = { width: figures.clientWidth, height: figures.clientHeight, gap: parseFloat(getComputedStyle(figures).columnGap) || 0 };
        const layout = scalerPhonePresentation({
            actual: sample.actual,
            comparisonScale: playerScale,
            targetValid: active,
            canGrow: writable && sample.canGrow,
            canShrink: writable && sample.canShrink !== false,
            feedback: !writable ? null : sample.feedback === 1 ? "grow" : sample.feedback === -1 ? "shrink" : null,
            feedbackAgeMs: age
        }, area);

        Object.assign(targetFigure.style, { height: layout.target + "px", width: layout.targetWidth + "px",
            transform: "translateX(" + layout.targetShift + "px)" });
        Object.assign(comparisonFigure.style, { height: layout.comparison + "px", width: layout.comparisonWidth + "px",
            transform: "translateX(" + layout.comparisonShift + "px)" });
        const targetCenter = (area.width - area.gap) / 4;
        const shiftCaption = (label, center, shift) => {
            const half = Math.min(label.offsetWidth, area.width) / 2;
            const x = Math.max(half, Math.min(area.width - half, center + shift));
            label.style.transform = "translateX(" + (x - center) + "px)";
        };
        shiftCaption(targetCaption, targetCenter, layout.targetShift);
        shiftCaption(comparisonCaption, area.width - targetCenter, layout.comparisonShift);
        grow.setAttribute("aria-disabled", String(layout.growthDisabled));
        shrink.setAttribute("aria-disabled", String(layout.shrinkDisabled));
        grow.classList.toggle("active", layout.feedback === "grow");
        shrink.classList.toggle("active", layout.feedback === "shrink");

        const corner = bounded(sample.hudCorner, 0, 3, 0);
        const marginX = bounded(sample.marginX, 0, 20, 3);
        const marginY = bounded(sample.marginY, 0, 20, 4);
        const requestedScale = (bounded(sample.hudScale, 50, 200, 100) / 100) * 1.15;
        const width = phone.offsetWidth;
        const height = phone.offsetHeight;
        phone.dataset.hudCorner = String(corner);
        phone.style.setProperty("--margin-x", marginX + "vw");
        phone.style.setProperty("--margin-y", marginY + "vh");
        if (width <= 0 || height <= 0) return;
        const fitWidth = (window.innerWidth * (1 - marginX / 100) - 6) / width;
        const fitHeight = (window.innerHeight * (1 - marginY / 100) - 6) / height;
        phone.style.setProperty("--hud-scale", String(Math.max(0.1, Math.min(requestedScale, fitWidth, fitHeight))));
    }

    function acknowledgeLayout(sequence) {
        // Off-screen views can stop scheduling animation frames even while InteropCall works.
        const bounds = phone.getBoundingClientRect();
        if (bounds.width > 0 && bounds.height > 0 && typeof window.scalerPhoneAcknowledge === "function") {
            window.scalerPhoneAcknowledge(String(sequence));
        }
    }

    window.scalerPhoneRender = (payload) => {
        let sample;
        try { sample = JSON.parse(payload); } catch { return; }
        if (!sample || !Number.isSafeInteger(sample.seq) || sample.seq <= sequence) return;
        sequence = sample.seq;
        if (sample.heartbeat === true) {
            if (latest && !phone.hidden) acknowledgeLayout(sample.seq);
            return;
        }
        clearTimeout(feedbackTimer);
        if (sample.hidden === true) {
            latest = undefined;
            phone.hidden = true;
            return;
        }
        latest = sample;
        receivedAt = performance.now();
        phone.hidden = false;
        render();
        if (sample.feedback && sample.feedbackAgeMs >= 0 && sample.feedbackAgeMs < 220) {
            feedbackTimer = setTimeout(render, 221 - sample.feedbackAgeMs);
        }
        acknowledgeLayout(sample.seq);
    };
    window.addEventListener("resize", render);
})();
