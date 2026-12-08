// Offline JavaScript tests. The fixture implements just the DOM surfaces used by m0.html.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const path = require("node:path");
const vm = require("node:vm");

const html = fs.readFileSync(path.join(__dirname, "PrismaUI", "views", "ScalerPhone", "m0.html"), "utf8");
const script = new vm.Script(html.match(/<script>([\s\S]*?)<\/script>/)[1]);
assert.match(html, /<main id="phone" hidden>/);
assert.match(html, /<h1>Size Scaler<\/h1>/);
assert.match(html, /pointer-events:\s*none/);
assert.doesNotMatch(html, /<(?:input|button|a|select|textarea)\b|\btabindex\s*=/i);

function fixture(hash) {
    const phone = { hidden: true, getBoundingClientRect: () => ({ height: phone.hidden ? 0 : 480 }) };
    const nodes = { phone, context: {}, height: {}, name: {}, detail: {} };
    const document = { documentElement: { dataset: {} }, getElementById: (id) => nodes[id] };
    const acknowledgement = [];
    const window = { scalerPhoneAck: (serial) => acknowledgement.push(serial) };
    script.runInNewContext({ document, window, location: { hash }, requestAnimationFrame: (run) => run() });
    return { nodes, theme: document.documentElement.dataset, acknowledge: acknowledgement, observe: window.scalerPhoneObserve };
}

const live = fixture("");
assert.equal(live.nodes.phone.hidden, true);
live.observe("pink|NaN|6|1P|17|3.50000");
assert.equal(live.nodes.phone.hidden, true);
assert.equal(live.acknowledge.length, 0);
live.observe("pink|1.08|6|1P|17|3.50000");
assert.equal(live.nodes.phone.hidden, false);
assert.equal(live.theme.theme, "pink");
assert.match(live.nodes.detail.textContent, /1\.08.*滚轮 6.*上限 3\.50/);
live.observe("blue|2.38|7|3P|18|unknown");
assert.equal(live.theme.theme, "blue");
assert.match(live.nodes.detail.textContent, /2\.38.*滚轮 7.*上限未知/);
assert.deepEqual(live.acknowledge, ["17", "18"]);
assert.equal(fixture("#pink").nodes.name.textContent, "法劳达");
assert.equal(fixture("#blue").nodes.name.textContent, "安卡诺");
console.log("PASS offline HUD: initial hidden state, invalid sample, live updates, GTS limit, DOM ACK, both themes, no focusable markup");
