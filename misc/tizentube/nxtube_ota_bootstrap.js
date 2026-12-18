import "core-js/modules/es.array.flat.js";
import "core-js/modules/es.object.entries.js";
import "core-js/modules/es.object.has-own.js";
import "core-js/modules/es.object.values.js";
import "core-js/modules/es.string.pad-start.js";
import "core-js/modules/web.url-search-params.js";
import "core-js/modules/web.url.js";

(function () {
    "use strict";

    if (window.__nxtubeTizenTubeOtaBootstrap) {
        return;
    }
    window.__nxtubeTizenTubeOtaBootstrap = true;

    // Cobalt 19 exposes the browser global as window but does not provide the
    // self alias expected by TizenTube's DOMRect polyfill.
    if (typeof window.self === "undefined") {
        window.self = window;
    }

    var diagnosticErrors = [];
    var diagnosticVisible =
        window.__nxtubeDiagnosticOverlayEnabled === true;

    function errorText(error) {
        var message;
        if (!error) {
            return "unknown error";
        }
        message = error.stack || error.message || String(error);
        return String(message).slice(0, 600);
    }

    window.__nxtubeReportTizenTubeError = function (error) {
        var message = errorText(error);
        diagnosticErrors.push(message);
        if (diagnosticErrors.length > 4) {
            diagnosticErrors.shift();
        }
        if (window.console && window.console.error) {
            window.console.error("[NxTube] " + message);
        }
    };

    var previousOnError = window.onerror;
    window.onerror = function (message, source, line, column, error) {
        window.__nxtubeReportTizenTubeError(
            error || String(message) + " at " + source + ":" + line
        );
        if (typeof previousOnError === "function") {
            return previousOnError.apply(this, arguments);
        }
        return false;
    };

    window.addEventListener("unhandledrejection", function (event) {
        window.__nxtubeReportTizenTubeError(
            event && (event.reason || event.detail) ||
                "unhandled Promise rejection"
        );
    });

    var CACHE_KEY = "nxtube.tizentube.ota.bundle.v1";
    var ATTEMPT_KEY = "nxtube.tizentube.ota.lastAttempt.v1";
    var REGISTRY_URL = "https://registry.npmjs.org/@foxreis%2Ftizentube/latest";
    var UNPKG_PREFIX = "https://unpkg.com/@foxreis/tizentube@";
    var MIN_BUNDLE_SIZE = 100000;
    var MAX_BUNDLE_SIZE = 3000000;
    var RETRY_INTERVAL_MS = 5 * 60 * 1000;
    var pendingBundle = null;
    window.__nxtubeTizenTubeOtaStatus = "not checked";

    function setOtaStatus(message) {
        window.__nxtubeTizenTubeOtaStatus = message;
    }

    function setSponsorBlockStatus(message, isError) {
        window.__nxtubeSponsorBlockStatus = message;
        if (!window.console) {
            return;
        }

        if (isError && window.console.warn) {
            window.console.warn("[NxTube SponsorBlock] " + message);
        } else if (window.console.log) {
            window.console.log("[NxTube SponsorBlock] " + message);
        }
    }

    function currentVideoId() {
        var match = /[?&]v=([^&]+)/.exec(window.location.hash);
        if (!match) {
            return null;
        }

        try {
            return decodeURIComponent(match[1]);
        } catch (error) {
            return match[1];
        }
    }

    function installSponsorBlockListenerCapture() {
        if (window.__nxtubeOriginalAddEventListener) {
            return;
        }

        var originalAddEventListener = window.addEventListener;
        window.__nxtubeOriginalAddEventListener = originalAddEventListener;
        window.addEventListener = function (type, listener, options) {
            if (type === "hashchange" && typeof listener === "function") {
                try {
                    var source = Function.prototype.toString.call(listener);
                    if (source.indexOf("window.sponsorblock") !== -1 &&
                        source.indexOf("enableSponsorBlock") !== -1) {
                        window.__nxtubeSponsorBlockRouteHandler = listener;
                    }
                } catch (error) {
                    // Register the listener normally even if it cannot be read.
                }
            }

            return originalAddEventListener.apply(this, arguments);
        };
    }

    function callSponsorBlockRouteHandler(routeHandler) {
        if (typeof window.URL !== "function") {
            throw new Error("core-js URL polyfill was not installed");
        }

        routeHandler.call(window, new Event("hashchange"));
    }

    function installSponsorBlockRouteFallback() {
        var attemptedVideoId = null;
        var staleHandler = null;

        setInterval(function () {
            if (!window.__nxtubeTizenTubeLoaded) {
                return;
            }

            var videoId = currentVideoId();
            if (!videoId) {
                if (window.sponsorblock) {
                    staleHandler = window.sponsorblock;
                }
                attemptedVideoId = null;
                return;
            }

            if (staleHandler && window.sponsorblock === staleHandler) {
                try {
                    staleHandler.destroy();
                } catch (error) {
                    setSponsorBlockStatus(
                        "stale handler cleanup failed: " +
                            (error.message || error),
                        true
                    );
                }
                window.sponsorblock = null;
            }
            staleHandler = null;

            if (window.sponsorblock &&
                window.sponsorblock.videoID === videoId) {
                attemptedVideoId = videoId;
                return;
            }

            if (attemptedVideoId === videoId) {
                return;
            }

            attemptedVideoId = videoId;
            try {
                var savedConfig = JSON.parse(
                    window.localStorage["ytaf-configuration"]
                );
                if (savedConfig && savedConfig.enableSponsorBlock === false) {
                    setSponsorBlockStatus(
                        "SponsorBlock is disabled in TizenTube settings",
                        true
                    );
                    return;
                }
            } catch (error) {
                // TizenTube will apply its defaults if the saved config is bad.
            }

            var routeHandler = window.__nxtubeSponsorBlockRouteHandler;
            if (!routeHandler) {
                setSponsorBlockStatus(
                    "TizenTube SponsorBlock listener was not captured",
                    true
                );
                return;
            }

            setSponsorBlockStatus("starting for video " + videoId, false);
            try {
                callSponsorBlockRouteHandler(routeHandler);
            } catch (error) {
                setSponsorBlockStatus(
                    "route failed: " + (error.message || error),
                    true
                );
            }
        }, 500);
    }

    function log(message) {
        if (window.console && window.console.log) {
            window.console.log("[NxTube OTA] " + message);
        }
    }

    function warn(message, error) {
        if (window.console && window.console.warn) {
            window.console.warn("[NxTube OTA] " + message, error || "");
        }
    }

    function showDiagnosticPanel() {
        var panel;
        var config;
        var configStatus = "unreadable";
        var sponsorStatus = "none";
        var lines;

        if (!document.body && !document.documentElement) {
            return;
        }

        try {
            config = JSON.parse(
                window.localStorage["ytaf-configuration"] || "null"
            );
            configStatus = config ?
                String(config.enableSponsorBlock) : "no saved config";
        } catch (error) {
            configStatus = "invalid: " + errorText(error);
        }

        if (window.sponsorblock) {
            sponsorStatus = "video " +
                String(window.sponsorblock.videoID || "unknown");
        }

        lines = [
            "user agent: " + String(navigator.userAgent || "(empty)"),
            "script evaluated: " +
                !!window.__nxtubeTizenTubeScriptEvaluated,
            "TizenTube loaded: " + !!window.__nxtubeTizenTubeLoaded,
            "TizenTube source: " +
                String(window.__nxtubeTizenTubeSource || "not started"),
            "OTA status: " +
                String(window.__nxtubeTizenTubeOtaStatus || "unknown"),
            "route captured: " +
                !!window.__nxtubeSponsorBlockRouteHandler,
            "SponsorBlock: " + sponsorStatus,
            "SB config: " + configStatus,
            "SB status: " +
                String(window.__nxtubeSponsorBlockStatus || "none"),
            "hash: " + String(window.location.hash || "(empty)"),
            "errors: " + diagnosticErrors.length
        ];
        if (diagnosticErrors.length) {
            lines.push(diagnosticErrors.join("\n---\n"));
        }

        panel = document.getElementById("nxtube-diagnostics");
        if (!panel) {
            panel = document.createElement("div");
            panel.id = "nxtube-diagnostics";
            panel.style.position = "fixed";
            panel.style.left = "20px";
            panel.style.bottom = "20px";
            panel.style.zIndex = "2147483647";
            panel.style.maxWidth = "850px";
            panel.style.maxHeight = "420px";
            panel.style.padding = "12px 16px";
            panel.style.overflow = "hidden";
            panel.style.whiteSpace = "pre-wrap";
            panel.style.background = "rgba(25, 25, 25, 0.94)";
            panel.style.color = "white";
            panel.style.font = "14px monospace";
            (document.body || document.documentElement).appendChild(panel);
        }
        panel.textContent = lines.join("\n");
    }

    function showOtaFailureBanner() {
        var existing = document.getElementById("nxtube-ota-failure");
        if (existing) {
            return;
        }

        var banner = document.createElement("div");
        banner.id = "nxtube-ota-failure";
        banner.textContent =
            "TizenTube update failed; using the cached or built-in version.";
        banner.style.position = "fixed";
        banner.style.right = "24px";
        banner.style.bottom = "24px";
        banner.style.zIndex = "2147483647";
        banner.style.maxWidth = "420px";
        banner.style.padding = "8px 12px";
        banner.style.borderRadius = "6px";
        banner.style.background = "rgba(120, 24, 24, 0.92)";
        banner.style.color = "white";
        banner.style.font = "16px sans-serif";
        banner.style.pointerEvents = "none";
        (document.body || document.documentElement).appendChild(banner);

        setTimeout(function () {
            if (banner.parentNode) {
                banner.parentNode.removeChild(banner);
            }
        }, 8000);
    }

    function validVersion(version) {
        return typeof version === "string" &&
            /^[0-9]+\.[0-9]+\.[0-9]+(?:[-+][0-9A-Za-z.-]+)?$/.test(version);
    }

    function validBundle(bundle) {
        if (!bundle || !validVersion(bundle.version) ||
            typeof bundle.source !== "string") {
            return false;
        }

        if (bundle.source.length < MIN_BUNDLE_SIZE ||
            bundle.source.length > MAX_BUNDLE_SIZE) {
            return false;
        }

        // Reject CDN error documents and obviously unrelated payloads while
        // allowing upstream to rearrange or minify the bundle in future.
        var beginning = bundle.source.replace(/^\s+/, "").charAt(0);
        return beginning !== "<" && bundle.source.indexOf("TizenTube") !== -1;
    }

    function readCache() {
        try {
            var raw = window.localStorage.getItem(CACHE_KEY);
            var cached;
            if (!raw) {
                if (window.__nxtubeTizenTubeOtaStatus === "not checked") {
                    setOtaStatus("no cached npm bundle");
                }
                return null;
            }

            cached = JSON.parse(raw);
            if (validBundle(cached)) {
                setOtaStatus("cached npm " + cached.version + " ready");
                return cached;
            }
            setOtaStatus("cached npm bundle failed validation");
            window.localStorage.removeItem(CACHE_KEY);
        } catch (error) {
            setOtaStatus("cache read failed: " + errorText(error));
            warn("could not read the cached bundle", error);
        }
        return null;
    }

    function writeCache(bundle) {
        try {
            window.localStorage.setItem(CACHE_KEY, JSON.stringify(bundle));
            return true;
        } catch (error) {
            setOtaStatus("cache write failed: " + errorText(error));
            warn("could not cache version " + bundle.version, error);
            return false;
        }
    }

    function clearCache() {
        try {
            window.localStorage.removeItem(CACHE_KEY);
        } catch (error) {
            warn("could not clear the cached bundle", error);
        }
    }

    function runBundle(bundle) {
        if (window.__nxtubeTizenTubeLoaded) {
            return false;
        }
        if (!validBundle(bundle)) {
            setOtaStatus("cached npm bundle failed validation");
            return false;
        }

        try {
            window.__nxtubeTizenTubeLoaded = true;
            window.__nxtubeTizenTubeSource =
                "npm/OTA " + bundle.version;
            setOtaStatus("running cached npm " + bundle.version);
            window.eval.call(
                window,
                bundle.source + "\n//# sourceURL=nxtube-tizentube-" + bundle.version + ".js"
            );
            log("running cached npm version " + bundle.version);
            return true;
        } catch (error) {
            window.__nxtubeTizenTubeLoaded = false;
            window.__nxtubeTizenTubeSource = "npm/OTA failed";
            setOtaStatus(
                "cached npm " + bundle.version + " failed: " +
                    errorText(error)
            );
            clearCache();
            window.__nxtubeReportTizenTubeError(error);
            warn("cached bundle failed; using the embedded bundle", error);
            return false;
        }
    }

    function activate() {
        if (window.__nxtubeLegacyCobalt) {
            return;
        }
        runBundle(pendingBundle || readCache());
    }

    function youtubeReady() {
        var key;
        var value;
        if (!document.body || !window._yttv) {
            return false;
        }

        for (key in window._yttv) {
            if (Object.prototype.hasOwnProperty.call(window._yttv, key)) {
                value = window._yttv[key];
                if (value && value.mappings) {
                    return true;
                }
            }
        }
        return false;
    }

    function activateWhenYouTubeReady() {
        if (window.__nxtubeLegacyCobalt) {
            return;
        }
        if (youtubeReady()) {
            activate();
        } else {
            setTimeout(activateWhenYouTubeReady, 50);
        }
    }

    function recentlyAttempted() {
        try {
            var lastAttempt = parseInt(window.localStorage.getItem(ATTEMPT_KEY), 10);
            return isFinite(lastAttempt) && Date.now() - lastAttempt < RETRY_INTERVAL_MS;
        } catch (error) {
            return false;
        }
    }

    function recordAttempt() {
        try {
            window.localStorage.setItem(ATTEMPT_KEY, String(Date.now()));
        } catch (error) {
            // A disabled localStorage cache should not disable the network check.
        }
    }

    function refresh() {
        if (window.__nxtubeLegacyCobalt) {
            setOtaStatus("disabled on legacy Cobalt");
            return;
        }
        if (!window.fetch) {
            setOtaStatus("fetch unavailable");
            return;
        }
        if (recentlyAttempted()) {
            setOtaStatus("update check throttled");
            return;
        }
        recordAttempt();
        setOtaStatus("checking npm");

        window.fetch(REGISTRY_URL, { cache: "no-store" })
            .then(function (response) {
                if (!response.ok) {
                    throw new Error("npm metadata HTTP " + response.status);
                }
                return response.json();
            })
            .then(function (metadata) {
                var version = metadata && metadata.version;
                if (!validVersion(version)) {
                    throw new Error("npm returned an invalid version");
                }

                var cached = readCache();
                if (cached && cached.version === version) {
                    pendingBundle = cached;
                    setOtaStatus("npm " + version + " already cached");
                    log("npm version " + version + " is already cached");
                    return null;
                }

                var bundleUrl = UNPKG_PREFIX + encodeURIComponent(version) +
                    "/dist/userScript.js";
                return window.fetch(bundleUrl, { cache: "no-store" })
                    .then(function (response) {
                        if (!response.ok) {
                            throw new Error("bundle HTTP " + response.status);
                        }
                        return response.text();
                    })
                    .then(function (source) {
                        return { version: version, source: source };
                    });
            })
            .then(function (bundle) {
                if (!bundle) {
                    return;
                }
                if (!validBundle(bundle)) {
                    throw new Error("downloaded bundle failed validation");
                }

                pendingBundle = bundle;
                if (writeCache(bundle)) {
                    setOtaStatus(
                        "npm " + bundle.version + " cached for next launch"
                    );
                    log("cached npm version " + bundle.version +
                        " for the next YouTube window or launch");
                }
            })
            .catch(function (error) {
                setOtaStatus("update failed: " + errorText(error));
                warn("update check failed; keeping the available bundle", error);
                showOtaFailureBanner();
            });
    }

    installSponsorBlockListenerCapture();
    installSponsorBlockRouteFallback();
    setInterval(function () {
        if (diagnosticVisible) {
            showDiagnosticPanel();
        }
    }, 1000);

    // Starting early lets a fast request become active on this launch. If it
    // finishes later, the validated result is used by the next window/launch.
    refresh();

    // This listener is registered before the embedded bundle's load listener.
    // A good cached npm bundle therefore wins; otherwise the embedded full
    // TizenTube bundle starts immediately afterward as the safety copy.
    if (document.readyState === "complete") {
        activateWhenYouTubeReady();
    } else {
        window.addEventListener("load", activateWhenYouTubeReady);
    }
})();
