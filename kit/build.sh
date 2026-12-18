#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
CTR_KIT="$ROOT/deps/starboard-ctr/kit"

if [ ! -f "$CTR_KIT/build.sh" ]; then
  echo "error: deps/starboard-ctr is not initialised; run:" >&2
  echo "  git submodule update --init --recursive" >&2
  exit 2
fi

export STARBOARD_TITLE_NAME="A Link Between Worlds"
export STARBOARD_TITLE_SLUG="albw"
export STARBOARD_SD_DIR="switch/albw"
export STARBOARD_NRO_NAME="albw.nro"
export STARBOARD_PLUGIN_NAME="albw_title_aot.so"
export STARBOARD_MANIFEST_NAME="albw_native_process_manifest.json"
export STARBOARD_GAME_CONFIG="${STARBOARD_GAME_CONFIG:-$ROOT/kit/starboard-game.json}"
export STARBOARD_SUPPORTED_JSON="${STARBOARD_SUPPORTED_JSON:-$ROOT/kit/supported.json}"
export STARBOARD_CONFIG_DEFAULTS_DIR="${STARBOARD_CONFIG_DEFAULTS_DIR:-$ROOT/kit/config-defaults}"

RECOMP_REL="$ROOT/deps/starboard-recomp/target/release"
if [ -z "${HOST_SM3DL_AOT_GEN:-}" ] && [ -x "$RECOMP_REL/sm3dl-aot-gen" ]; then
  export HOST_SM3DL_AOT_GEN="$RECOMP_REL/sm3dl-aot-gen"
fi
if [ -z "${HOST_STARBOARD_KIT_TOOLS:-}" ] && [ -x "$RECOMP_REL/starboard-kit-tools" ]; then
  export HOST_STARBOARD_KIT_TOOLS="$RECOMP_REL/starboard-kit-tools"
fi

exec bash "$CTR_KIT/build.sh" "$@"
