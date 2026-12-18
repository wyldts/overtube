import { createRequire } from "node:module";
import { fileURLToPath } from "node:url";

import upstreamConfig from "../../third_party/TizenTube/mods/rollup.config.js";

const requireFromTizenTube = createRequire(
    new URL(
        "../../third_party/TizenTube/mods/package.json",
        import.meta.url,
    ),
);
const { getBabelOutputPlugin } = requireFromTizenTube(
    "@rollup/plugin-babel",
);
const replace = requireFromTizenTube("@rollup/plugin-replace").default;
const es5Babel = getBabelOutputPlugin({
    allowAllFormats: true,
    plugins: [
        requireFromTizenTube.resolve(
            "@babel/plugin-transform-block-scoped-functions",
        ),
    ],
    presets: [
        [
            requireFromTizenTube.resolve("@babel/preset-env"),
            { targets: { ie: "11" } },
        ],
    ],
});
const escapedNullReplacement = replace({
    preventAssignment: true,
    values: {
        "\uFFFF": "\\u0000",
    },
});
const cobalt19DomRectGlobal = {
    name: "cobalt19-domrect-global",
    transform(code, id) {
        // En Windows, Rollup entrega rutas con "\\".
        if (!id.replace(/\\/g, "/").endsWith("/domrect-polyfill.js")) {
            return null;
        }

        if (!code.includes("global.DOMRect = DOMRect;") ||
            !code.includes("}(self));")) {
            throw new Error("DOMRect polyfill globals were not found");
        }

        return {
            code: code
            .replace(
                "global.DOMRect = DOMRect;",
                "if (typeof global.DOMRect !== \"function\") { " +
                    "global.DOMRect = DOMRect; }",
            )
            .replace("}(self));", "}(window));"),
            map: null,
        };
    },
};

const outputFile = fileURLToPath(
    new URL("../../assets/tizentube.js", import.meta.url),
);

export default {
    ...upstreamConfig,
    plugins: [
        cobalt19DomRectGlobal,
        ...upstreamConfig.plugins.map((plugin) =>
            plugin.name === "babel" ? es5Babel :
                plugin.name === "replace" ? escapedNullReplacement : plugin
        ),
    ],
    output: {
        ...upstreamConfig.output,
        file: outputFile,
        banner: "window.__nxtubeTizenTubeScriptEvaluated=true;",
        intro: "(function(){function __nxtubeTizenTubeMain(){",
        outro: "}function __nxtubeRunTizenTube(){if(window.__nxtubeTizenTubeLoaded)return;window.__nxtubeTizenTubeLoaded=true;window.__nxtubeTizenTubeSource=\"embedded\";try{__nxtubeTizenTubeMain();}catch(error){window.__nxtubeTizenTubeLoaded=false;window.__nxtubeTizenTubeSource=\"embedded failed\";if(window.__nxtubeReportTizenTubeError){window.__nxtubeReportTizenTubeError(error);}else{throw error;}}}function __nxtubeYouTubeReady(){if(!document.body||!window._yttv)return false;for(var key in window._yttv){if(Object.prototype.hasOwnProperty.call(window._yttv,key)){var value=window._yttv[key];if(value&&value.mappings)return true;}}return false;}function __nxtubeWaitForYouTube(){if(__nxtubeYouTubeReady()){__nxtubeRunTizenTube();}else{setTimeout(__nxtubeWaitForYouTube,50);}}__nxtubeWaitForYouTube();})();",
    },
};
