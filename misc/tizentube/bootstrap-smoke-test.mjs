import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { createRequire } from "node:module";
import vm from "node:vm";

const requireFromTizenTube = createRequire(
    new URL(
        "../../third_party/TizenTube/mods/package.json",
        import.meta.url,
    ),
);
const acorn = requireFromTizenTube("acorn");
const tizenTubeBundle = await readFile(
    new URL("../../assets/tizentube.js", import.meta.url),
    "utf8",
);

assert.equal(tizenTubeBundle.includes("\u0000"), false);
assert.equal(tizenTubeBundle.includes("self.DOMRect"), false);
const tizenTubeAst = acorn.parse(tizenTubeBundle, {
    ecmaVersion: 5,
    sourceType: "script",
});

function isFunction(node) {
    return node.type === "FunctionDeclaration" ||
        node.type === "FunctionExpression" ||
        node.type === "ArrowFunctionExpression";
}

function checkLegacyFunctionDeclarations(node, parent, grandparent) {
    if (!node || typeof node !== "object") {
        return;
    }

    if (node.type === "FunctionDeclaration") {
        const isTopLevel = parent?.type === "Program";
        const isFunctionBody = parent?.type === "BlockStatement" &&
            isFunction(grandparent);
        assert.ok(
            isTopLevel || isFunctionBody,
            `Cobalt 19 rejects the block-scoped function ${node.id?.name ?? "<anonymous>"}`,
        );
    }

    for (const [key, value] of Object.entries(node)) {
        if (key === "start" || key === "end") {
            continue;
        }
        if (Array.isArray(value)) {
            for (const child of value) {
                checkLegacyFunctionDeclarations(child, node, parent);
            }
        } else {
            checkLegacyFunctionDeclarations(value, node, parent);
        }
    }
}

checkLegacyFunctionDeclarations(tizenTubeAst);

for (const legacyCobalt of [true, false]) {
    const readinessTimeouts = [];
    const bundleContext = vm.createContext({
        document: { body: {} },
        setTimeout(callback) {
            readinessTimeouts.push(callback);
        },
    });
    bundleContext.window = bundleContext;
    bundleContext.window.__nxtubeLegacyCobalt = legacyCobalt;
    vm.runInContext(tizenTubeBundle, bundleContext, {
        filename: "tizentube.js",
    });
    assert.equal(
        bundleContext.window.__nxtubeTizenTubeScriptEvaluated,
        true,
    );
    assert.notEqual(
        bundleContext.window.__nxtubeTizenTubeLoaded,
        true,
    );
    assert.equal(readinessTimeouts.length, 1);
}

const bootstrapBundle = await readFile(
    new URL("../../assets/nxtube_ota_bootstrap.js", import.meta.url),
    "utf8",
);
const intervals = [];
const bootstrapTimeouts = [];
const listeners = new Map();
const elements = new Map();
const storage = {
    getItem(key) {
        return Object.hasOwn(this, key) ? String(this[key]) : null;
    },
    removeItem(key) {
        delete this[key];
    },
    setItem(key, value) {
        this[key] = String(value);
    },
};
storage["nxtube.tizentube.ota.bundle.v1"] = JSON.stringify({
    version: "1.2.3",
    source: "window.__nxtubeOtaRan=true;/* TizenTube */" +
        " ".repeat(100000),
});

const context = vm.createContext({
    URL: { cobalt: true },
    Event: function Event(type) {
        this.type = type;
    },
    console,
    document: {
        body: {
            appendChild(element) {
                element.parentNode = this;
                elements.set(element.id, element);
            },
        },
        createElement() {
            return { style: {} };
        },
        getElementById(id) {
            return elements.get(id) ?? null;
        },
        readyState: "complete",
    },
    localStorage: storage,
    location: {
        hash: "",
        href: "https://www.youtube.com/tv/",
    },
    navigator: {
        userAgent: "Mozilla/5.0 Cobalt/22.lts.1.0-gold",
    },
    setInterval(callback) {
        intervals.push(callback);
        return intervals.length;
    },
    setTimeout(callback) {
        bootstrapTimeouts.push(callback);
    },
});

context.window = context;
context.__nxtubeDiagnosticOverlayEnabled = true;
context.addEventListener = (type, listener, options) => {
    listeners.set(type, { listener, options });
};

vm.runInContext(bootstrapBundle, context, {
    filename: "nxtube_ota_bootstrap.js",
});

assert.equal(context.__nxtubeOtaRan, undefined);
assert.equal(bootstrapTimeouts.length, 1);
context._yttv = { readyModule: { mappings: {} } };
bootstrapTimeouts.shift()();
assert.equal(context.__nxtubeOtaRan, true);
assert.equal(bootstrapTimeouts.length, 0);
assert.equal(context.__nxtubeTizenTubeSource, "npm/OTA 1.2.3");
assert.equal(
    context.__nxtubeTizenTubeOtaStatus,
    "running cached npm 1.2.3",
);
assert.equal(typeof context.URL, "function");
assert.equal(context.__nxtubeLegacyCobalt, false);
assert.equal(vm.runInContext("self === window", context), true);
const url = new context.URL(
    "watch?v=HjoUFNb1l2k&feature=test",
    context.location.href,
);
assert.equal(url.search, "?v=HjoUFNb1l2k&feature=test");
assert.deepEqual(
    Array.from(vm.runInContext("Object.values({ a: 1, b: 2 })", context)),
    [1, 2],
);
assert.deepEqual(
    Array.from(vm.runInContext("[[1], [2, [3]]].flat(2)", context)),
    [1, 2, 3],
);
assert.equal(vm.runInContext("'7'.padStart(3, '0')", context), "007");
assert.throws(
    () => vm.runInContext("Object.values(null)", context),
    { name: "TypeError" },
);

vm.runInContext(`
    window.addEventListener("hashchange", function sponsorBlockRoute() {
        var enableSponsorBlock = true;
        var parsed = new URL(location.hash.substring(1), location.href);
        window.sponsorblock = {
            videoID: parsed.search.replace("?v=", "").split("&")[0]
        };
        return enableSponsorBlock;
    });
    window.__nxtubeTizenTubeLoaded = true;
    location.hash = "#/watch?v=HjoUFNb1l2k&feature=test";
`, context);

assert.equal(intervals.length, 2);
for (const callback of intervals) {
    callback();
}
assert.equal(context.sponsorblock.videoID, "HjoUFNb1l2k");
assert.equal(listeners.has("keydown"), false);
const diagnosticPanel = elements.get("nxtube-diagnostics");
assert.ok(diagnosticPanel);
assert.match(diagnosticPanel.textContent, /^user agent: Mozilla\/5\.0 Cobalt\/22/);
assert.match(
    diagnosticPanel.textContent,
    /TizenTube source: npm\/OTA 1\.2\.3/,
);
assert.match(
    diagnosticPanel.textContent,
    /OTA status: running cached npm 1\.2\.3/,
);
assert.equal(diagnosticPanel.textContent.includes("NxTube diagnostic"), false);
assert.equal(diagnosticPanel.textContent.includes("legacy engine"), false);

const normalIntervals = [];
const normalElements = new Map();
const normalContext = vm.createContext({
    URL: { cobalt: true },
    Event: context.Event,
    console,
    document: {
        body: {
            appendChild(element) {
                normalElements.set(element.id, element);
            },
        },
        createElement() {
            return { style: {} };
        },
        getElementById(id) {
            return normalElements.get(id) ?? null;
        },
        readyState: "complete",
    },
    localStorage: {
        getItem() {
            return null;
        },
        removeItem() {},
        setItem() {},
    },
    location: {
        hash: "",
        href: "https://www.youtube.com/tv/",
    },
    navigator: {
        userAgent: "Mozilla/5.0 Cobalt/22.lts.1.0-gold",
    },
    setInterval(callback) {
        normalIntervals.push(callback);
        return normalIntervals.length;
    },
    setTimeout() {},
});
normalContext.window = normalContext;
normalContext.addEventListener = () => {};
vm.runInContext(bootstrapBundle, normalContext, {
    filename: "nxtube_ota_bootstrap.js",
});
for (const callback of normalIntervals) {
    callback();
}
assert.equal(normalElements.has("nxtube-diagnostics"), false);

console.log("NxTube bundle smoke tests passed");
