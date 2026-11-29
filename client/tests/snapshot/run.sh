#!/usr/bin/env bash
# Snapshot test: commits and pushes of github_snapshot.gd against a local bare
# repository standing in for GitHub. No server or native core needed.
#
#   a  first snapshot to an empty repository
#   b  nothing changed
#   c  a commit made by hand that the repository does not have yet is pushed
#   d  a local history pushed to a new, empty repository
#   e  a change makes a new commit on top
#
#   GODOT  Godot 4.7 or 4.8 editor binary
#   WORK   scratch directory (default: a new temp dir)
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ADDON="$(cd "$HERE/../../godot/addons/yhde" && pwd)"
GODOT="${GODOT:?set GODOT to a Godot 4.7 or 4.8 editor binary}"
WORK="${WORK:-$(mktemp -d)}"

echo "work dir: $WORK"
mkdir -p "$WORK/runner/addons/yhde_ui"
printf 'config_version=5\n\n[application]\nconfig/name="yhde-snapshot"\n' > "$WORK/runner/project.godot"
# Only the UI scripts: the test never loads the native core.
cp "$ADDON/ui/"*.gd "$WORK/runner/addons/yhde_ui/"
mkdir -p "$WORK/runner/addons/yhde"
ln -sfn "$WORK/runner/addons/yhde_ui" "$WORK/runner/addons/yhde/ui"
cp "$HERE/test.gd" "$WORK/runner/"
cd "$WORK/runner"
WORK="$WORK" timeout 120 "$GODOT" --headless --script res://test.gd 2>&1 | grep -E "^(FAIL|SNAPSHOT)|SCRIPT ERROR|Parse Error"
exit "${PIPESTATUS[0]}"
