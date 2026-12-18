import { createRequire } from "node:module";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

import upstreamConfig from "../../third_party/TizenTube/mods/rollup.config.js";

const projectRoot = fileURLToPath(new URL("../..", import.meta.url));
const bootstrapSource = join(
    projectRoot,
    "misc/tizentube/nxtube_ota_bootstrap.js",
);
const outputFile = join(projectRoot, "assets/nxtube_ota_bootstrap.js");
const requireFromTizenTube = createRequire(
    new URL(
        "../../third_party/TizenTube/mods/package.json",
        import.meta.url,
    ),
);
const coreJsRoot = dirname(requireFromTizenTube.resolve("core-js/package.json"));

const resolveCoreJs = {
    name: "resolve-tizentube-core-js",
    resolveId(source) {
        const prefix = "core-js/";
        if (!source.startsWith(prefix)) {
            return null;
        }
        return join(coreJsRoot, source.slice(prefix.length));
    },
};

export default {
    input: bootstrapSource,
    output: {
        file: outputFile,
        format: "iife",
        intro: `(function () {
            var userAgent = typeof navigator !== "undefined" ?
                String(navigator.userAgent || "") : "";
            var cobaltVersion = /Cobalt\\/(\\d+)/.exec(userAgent);
            window.__nxtubeLegacyCobalt = cobaltVersion ?
                parseInt(cobaltVersion[1], 10) < 22 :
                !Object.values || !Object.entries;
        }());`,
    },
    plugins: [resolveCoreJs, ...upstreamConfig.plugins],
};
