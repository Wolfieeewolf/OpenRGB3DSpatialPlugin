#!/usr/bin/env bash
# start_test.py on an X display (run it under xvfb-run), with a window manager so keys reach OpenRGB,
# pictures, and the plugin's tab (the last one) opened. Results go in start-test/.
set -euo pipefail
openbox >/dev/null 2>&1 &
trap 'kill %1' EXIT
open_tab='xdotool search --onlyvisible --name "^OpenRGB" windowactivate --sync windowmove 0 0 windowsize 1600 1000
sleep 1; xdotool mousemove 60 45 click 1 sleep 1 key ctrl+shift+Tab'
python3 "$(dirname "$0")/start_test.py" --out start-test --screenshot "import -window root '{}'" \
  --show-tab "$open_tab" --close 'xdotool search --onlyvisible --name "^OpenRGB" windowactivate --sync key alt+F4' "$@"
