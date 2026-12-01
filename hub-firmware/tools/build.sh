#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
if [[ -f "$HOME/esp/master/esp-idf/export.sh" ]]; then
  # shellcheck disable=SC1091
  source "$HOME/esp/master/esp-idf/export.sh"
fi
if [[ -d "$ROOT/hub-web/dist" ]]; then
  python3 "$ROOT/hub-firmware/tools/pack_web.py"
fi
cd "$ROOT/hub-firmware"
idf.py build
