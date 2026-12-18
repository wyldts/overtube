#!/bin/sh

set -eu

project_root=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
tizentube_mods="$project_root/third_party/TizenTube/mods"
rollup_config="$project_root/misc/tizentube/rollup.config.mjs"
bootstrap_rollup_config="$project_root/misc/tizentube/bootstrap.rollup.config.mjs"
bootstrap_smoke_test="$project_root/misc/tizentube/bootstrap-smoke-test.mjs"

if [ ! -f "$tizentube_mods/package-lock.json" ]; then
    echo "TizenTube submodule is missing. Run: git submodule update --init --recursive" >&2
    exit 1
fi

if ! command -v npm >/dev/null 2>&1; then
    echo "npm is required to build the embedded TizenTube bundle." >&2
    exit 1
fi

(
    cd "$tizentube_mods"
    npm ci --ignore-scripts --no-audit --no-fund
    ./node_modules/.bin/rollup --config "$rollup_config"
    ./node_modules/.bin/rollup --config "$bootstrap_rollup_config"
    node "$bootstrap_smoke_test"
)
