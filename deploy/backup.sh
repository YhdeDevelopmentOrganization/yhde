#!/bin/sh
# Runs inside the `backup` container: a compressed pg_dump of the whole
# database once a day (and on start), keeping KEEP_DAYS days, plus a copy of
# the asset blobs.
#
# Blob copy (/backups/blobs mirrors the server's /blobs/sha256):
# - A blob's content never changes, so new blobs are copied once and never
#   again.
# - The server compresses stored files to `<hash>.br` (BlobStore). When the
#   backup holds the other form of a hash the server now has, that twin is
#   removed at once: same bytes, nothing lost.
# - A blob the server no longer has (its project was deleted) moves to
#   /backups/blobs-gone and is deleted KEEP_DAYS later, when no kept dump can
#   refer to it any more. If it comes back first, it moves back.
#   /backup.sh        loop forever (the container's job)
#   /backup.sh once   take one backup now
set -u
export LC_ALL=C # one sort order for comm

LIVE=/blobs/sha256
COPY=/backups/blobs
GONE=/backups/blobs-gone
KEEP="${KEEP_DAYS:-14}"

# Relative paths of the stored blobs under $1, sorted (Compact's temporary
# files have other names and are left out).
list_blobs() {
	[ -d "$1" ] || return 0
	(cd "$1" && find . -type f) | grep -E '/[0-9a-f]{64}(\.br)?$' | sort
}

copy_blobs() {
	mkdir -p "$COPY" "$GONE"
	tmp=$(mktemp -d) || return 1
	list_blobs "$LIVE" >"$tmp/live"
	list_blobs "$COPY" >"$tmp/copy"
	list_blobs "$GONE" >"$tmp/gone"
	failed=0

	# New on the server: bring it back from blobs-gone, or copy it.
	comm -23 "$tmp/live" "$tmp/copy" >"$tmp/new"
	comm -12 "$tmp/new" "$tmp/gone" >"$tmp/back"
	while IFS= read -r f; do
		mkdir -p "$COPY/${f%/*}"
		mv "$GONE/$f" "$COPY/$f" || failed=1
	done <"$tmp/back"
	comm -23 "$tmp/new" "$tmp/gone" >"$tmp/copyme"
	while IFS= read -r f; do
		mkdir -p "$COPY/${f%/*}"
		cp -p "$LIVE/$f" "$COPY/$f.part" && mv "$COPY/$f.part" "$COPY/$f" || {
			rm -f "$COPY/$f.part"
			failed=1
		}
	done <"$tmp/copyme"

	# In the copy but not on the server. A twin (the other form of a hash the
	# server has) goes; anything else waits in blobs-gone, its time there
	# starting now (touch), not at upload.
	comm -13 "$tmp/live" "$tmp/copy" >"$tmp/extra"
	toggle() { sed -e 's/\.br$//;t' -e 's/$/.br/' | sort; }
	toggle <"$tmp/extra" | comm -12 - "$tmp/live" | toggle >"$tmp/twins"
	comm -23 "$tmp/extra" "$tmp/twins" >"$tmp/orphans"
	while IFS= read -r f; do
		rm -f "$COPY/$f"
	done <"$tmp/twins"
	while IFS= read -r f; do
		mkdir -p "$GONE/${f%/*}"
		mv "$COPY/$f" "$GONE/$f" && touch "$GONE/$f" || failed=1
	done <"$tmp/orphans"
	twins=$(wc -l <"$tmp/twins")
	gone=$(wc -l <"$tmp/orphans")

	find "$GONE" -type f -mtime +"$KEEP" -delete
	find "$COPY" "$GONE" -mindepth 1 -type d -empty -delete 2>/dev/null
	rm -rf "$tmp"
	echo "backup: asset files $(du -sh "$COPY" | cut -f1), deleted projects' files $(du -sh "$GONE" | cut -f1) (removed $twins twins, $gone newly gone)"
	return $failed
}

take() {
	f="/backups/yhde-$(date -u +%Y%m%d-%H%M%S).dump"
	if pg_dump -Fc -f "$f.part"; then
		mv "$f.part" "$f"
		echo "backup: wrote $f ($(du -h "$f" | cut -f1))"
	else
		rm -f "$f.part"
		echo "backup: FAILED" >&2
		return 1
	fi
	find /backups -name 'yhde-*.dump' -mtime +"$KEEP" -delete
	if [ -d "$LIVE" ]; then
		copy_blobs || {
			echo "backup: asset copy FAILED" >&2
			return 1
		}
	fi
}

if [ "${1:-}" = "once" ]; then
	take
	exit $?
fi

while true; do
	take || true
	sleep 86400
done
