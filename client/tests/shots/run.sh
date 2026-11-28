#!/usr/bin/env bash
# Screenshots of the real YHDE panel for the website's guide
# (server/admin-ui/public/media/guide/). The editor runs hidden in Xvfb with
# settings of its own; a second, headless editor is a teammate (Maya).
#
#   GODOT     Godot 4.7 or 4.8 editor binary
#   YHDE_URL  server websocket url (default ws://127.0.0.1:5000/ws)
#   YHDE_KEY  server access key, if the server requires one
#   OUT       where the pictures go (default: the website's guide folder)
#   WORK      scratch directory (default: a new temp dir)
#   PYTHON    a Python with Playwright (default python3), for web.py
#   VERIFY_CMD, CHROME, SITE: see web.py
# The server's default branch must be empty (fresh database). Start it with
# Yhde__Site__Official=true so the pages look like YHDE's own site.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ADDON="$(cd "$HERE/../../godot/addons/yhde" && pwd)"
GODOT="${GODOT:?set GODOT to a Godot 4.7 or 4.8 editor binary}"
export YHDE_URL="${YHDE_URL:-ws://127.0.0.1:5000/ws}"
OUT="${OUT:-$(cd "$HERE/../../../server/admin-ui/public/media" && pwd)/guide}"
WORK="${WORK:-$(mktemp -d)}"
mkdir -p "$OUT"
echo "work dir: $WORK"
rm -rf "$WORK/proj_a" "$WORK/proj_b" "$WORK/home_a" "$WORK/home_b" "$WORK/device.json" "$WORK/shots.done"

make_project() { # dir plugin-name
  local d=$1
  mkdir -p "$d/addons/$2" "$d/levels"
  cat > "$d/project.godot" <<P
config_version=5

[application]
config/name="Skyhop"
run/main_scene="res://levels/sky_island.tscn"

[editor_plugins]
enabled=PackedStringArray("res://addons/yhde/plugin.cfg", "res://addons/$2/plugin.cfg")
P
  cp "$HERE/sky_island.tscn" "$d/levels/"
  # The rig's own plugins stay out of the shared project.
  printf 'addons/yhde_shots*/\n' > "$d/.yhdeignore"
  ln -sfn "$ADDON" "$d/addons/yhde"
  cp "$HERE/$2.gd" "$d/addons/$2/plugin.gd"
  printf '[plugin]\nname="%s"\ndescription=""\nauthor=""\nversion="1"\nscript="plugin.gd"\n' "$2" > "$d/addons/$2/plugin.cfg"
}
make_project "$WORK/proj_a" yhde_shots
make_project "$WORK/proj_b" yhde_shots_peer

# Each editor has its own settings (English, nothing signed in), never this
# computer's own.
for p in a b; do
  mkdir -p "$WORK/home_$p"
  (cd "$WORK/proj_$p" && HOME="$WORK/home_$p" XDG_CONFIG_HOME="$WORK/home_$p/.config" XDG_DATA_HOME="$WORK/home_$p/.local/share" \
    XDG_CACHE_HOME="$WORK/home_$p/.cache" timeout -k 5 300 "$GODOT" --headless --import > /dev/null 2>&1) \
    || [[ -f "$WORK/proj_$p/.godot/extension_list.cfg" ]] || { echo "first import failed"; exit 1; }
done

run_env() { # role
  echo HOME="$WORK/home_$1" XDG_CONFIG_HOME="$WORK/home_$1/.config" XDG_DATA_HOME="$WORK/home_$1/.local/share" \
    XDG_CACHE_HOME="$WORK/home_$1/.cache" YHDE_SERVER="$YHDE_URL" YHDE_NO_BROWSER=1 SHOTS_OUT="$OUT" SHOTS_WORK="$WORK"
}

OUT="$OUT" WORK="$WORK" ${PYTHON:-python3} "$HERE/web.py" > "$WORK/web.log" 2>&1 &
PW=$!
(cd "$WORK/proj_b" && env $(run_env b) timeout -k 5 400 "$GODOT" --headless --editor --path . > "$WORK/b.log" 2>&1) &
PB=$!
(cd "$WORK/proj_a" && env $(run_env a) timeout -k 5 400 xvfb-run -a -s "-screen 0 1920x1080x24" \
  "$GODOT" --editor --path . --resolution 1920x1080 > "$WORK/a.log" 2>&1) || true
touch "$WORK/shots.done"
wait $PB || true
wait $PW || true
grep -hE "^\[shots" "$WORK/a.log" "$WORK/b.log" "$WORK/web.log" || true
ls "$OUT"
