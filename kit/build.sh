#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
CTR_KIT="$ROOT/deps/starboard-ctr/kit"
export STARBOARD_TITLE_NAME="A Link Between Worlds"
export STARBOARD_TITLE_SLUG="albw"
export STARBOARD_SD_DIR="switch/albw"
export STARBOARD_NRO_NAME="albw.nro"
export STARBOARD_PLUGIN_NAME="albw_title_aot.so"
export STARBOARD_MANIFEST_NAME="albw_native_process_manifest.json"
export STARBOARD_GAME_CONFIG="${STARBOARD_GAME_CONFIG:-$ROOT/kit/starboard-game.json}"
exec bash "$CTR_KIT/build.sh" "$@"
