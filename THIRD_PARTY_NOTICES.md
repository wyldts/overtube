# Third-party notices

## TagNX and exlaunch

NxTube started from a local TagNX snapshot without Git metadata. The first
commit preserves that snapshot. The project is discussed in the
[TagNX development thread](https://gbatemp.net/threads/tagnx-a-wip-to-play-some-online-third-party-games-on-banned-switches.665752/).

TagNX is based on
[shadowninja108/exlaunch](https://github.com/shadowninja108/exlaunch). The
exlaunch checkout used for comparison was at commit
`f698816d6e198afb0029ad5c07d55e7017a620fe`.

The top-level `LICENSE` came from the TagNX snapshot and contains the
AGPL-3.0 text. The referenced exlaunch checkout contains the GPL-2.0 license.

## TizenTube

NxTube uses
[reisxd/TizenTube](https://github.com/reisxd/TizenTube) at commit
`3f28fc3d5e9412cf236763923d9b3a839ab5d4aa` (TizenTube 1.14.7). The source is
tracked as the `third_party/TizenTube` Git submodule.

`misc/tizentube/rollup.config.mjs` builds upstream's `mods/userScript.js` with
its Chrome 47 Babel target. Its Rollup wrapper waits for Cobalt's page load
event before starting TizenTube. The resulting script is embedded in
`subsdk9`.

`assets/nxtube_ota_bootstrap.js` checks the npm registry for the latest
`@foxreis/tizentube` version, fetches that version's `dist/userScript.js` from
unpkg, validates it, and saves it in Cobalt `localStorage`. The npm 1.14.7
entrypoint was checked byte for byte against the copy served by unpkg.

The bootstrap adapts SponsorBlock to Cobalt 22's limited `URL` implementation
and route lifecycle.

`source/program/TitleSpecific/YouTube/YouTube.cpp` keeps Cobalt's content
security policy in place while allowing the exact HTTPS hosts used for
TizenTube updates, SponsorBlock, and DeArrow requests. Other requests still use
Cobalt's normal policy.

TizenTube is licensed under GPL-3.0-only. Its license is available at
`third_party/TizenTube/LICENSE` after the submodule is initialized.

Embedded bundle SHA-256:
`0c911a0f2b1539eb3e7997b2f6f4e2ec13264a1a2b65250e624e65280cc657fb`.

## FFmpeg (OverTube Mini)

Since 1.4.0 the OverTube Mini sysmodule statically links the H.264 decoder of
FFmpeg 7.1 (libavcodec 61.19.100 and libavutil) from devkitPro's
`switch-ffmpeg` 7.1-5 package, whose package metadata lists the GPL license.
Only `ff_h264_decoder` is used: `mini/sysmodule/source/h264.cpp` replaces the
codec lookup functions of `allcodecs.c` so the rest of the codec list is not
linked. FFmpeg's source is available at <https://ffmpeg.org/>; devkitPro's
build scripts are at <https://github.com/devkitPro/pacman-packages>.

## FAAD2 (OverTube Mini)

Since 1.8.0 the OverTube Mini sysmodule decodes the AAC audio of HLS streams
with FAAD2 2.11.4, vendored in `mini/sysmodule/source/third_party/faad2`
(upstream <https://github.com/knik0/faad2>, commit
`a335040022e14ff9b6c54bbd459590d4c7edffe8`). Only `libfaad` is included. The
single local change is in `libfaad/common.h`, which includes
`../faad_config.h` (marked "WyldTube") instead of the autotools `config.h`.

FAAD2 is licensed under the GNU General Public License, version 2 or later
(`third_party/faad2/COPYING`). As its license requires:

> Code from FAAD2 is copyright (c) Nero AG, www.nero.com

FAAD2 replaced the Helix AAC decoder used from 1.3.0 to 1.7.x, whose RealNetworks
Public Source License is not compatible with the GPL.

## License of OverTube

OverTube, like NxTube and TagNX, is distributed under the GNU Affero General
Public License v3.0 (`LICENSE`). The combined sysmodule binary includes GPL
components (FFmpeg, FAAD2) and is distributed under the AGPL-3.0, which is
compatible with them under section 13 of the GPL-3.0 and the "or later"
terms of FAAD2. Anyone distributing the binaries must also offer the
corresponding source code.
