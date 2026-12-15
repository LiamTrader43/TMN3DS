#!/bin/sh
# The snapshot's test (source/snapshot.h): for each stage recording run_all.sh replays (filter: a substring of their
# names), a run to a frame writes the whole state there, then a second run of its own loads the stage, takes that state
# in place of its own and plays on to the recording's end. It must still match the game exactly ("ok: N frames exact").
# One run at a time (each replay takes a lot of memory).
#
#   bash tools/snapshot/run_snaptest.sh [filter] [frames, comma separated: 600,4000,12000,25000,45000] [run]
#
# run: how many frames the second run plays from the snapshot (4000; "end": to the recording's end).
#
# Builds tools/scene_test/scene_test_snap.exe (with debug information, without ASLR: the type table comes from it, and
# pointers into the program are the same in both runs); TYPES=1 makes tools/scene_test/snaptypes_pc.inc again first
# (needed when a registered type changes: the runs say so). The snapshots go to tools/snapshot/out/ (deleted after).
cd "$(dirname "$0")/../.."
export PATH="/c/Program Files/JetBrains/CLion 2025.2.4/bin/mingw/bin:$PATH"
filter="${1:-}"
frames="${2:-600,4000,12000,25000,45000}"
run="${3:-4000}"
exe=tools/scene_test/scene_test_snap.exe
flags="-g -Wl,--disable-dynamicbase"
if [ -n "$TYPES" ] || [ ! -f tools/scene_test/snaptypes_pc.inc ]; then
	SCN_OUT=$exe SCN_CFLAGS="$flags -DSNAP_NO_TYPES" SCN_BUILD_ONLY=1 bash tools/scene_test/run.sh || exit 1
	py tools/snapshot/gen_snaptypes.py $exe tools/scene_test/snaptypes_pc.inc || exit 1
fi
SCN_OUT=$exe SCN_CFLAGS="$flags" SCN_BUILD_ONLY=1 bash tools/scene_test/run.sh || exit 1
mkdir -p tools/snapshot/out
SCN_EXE=$exe SCN_JOBS_ONLY=1 bash tools/scene_test/run_all.sh "$filter" | grep -v '^HowToPlay' | while IFS= read -r line; do
	name=${line%%|*}
	cmd=${line#*|}
	for f in $(echo "$frames" | tr ',' ' '); do
		snap=tools/snapshot/out/$name.$f.snap
		rm -f "$snap"
		host=$(eval env SCNSNAP=$f SCNSNAPFILE=$snap SCNSNAPEXIT=1 $cmd 2>&1 | grep -E '^snapshot|FAIL|^ok|error' | tail -1)
		if [ ! -f "$snap" ]; then
			echo "$name @$f: no snapshot ($host)"
			continue
		fi
		until=""
		[ "$run" = end ] || until=$((f + 1 + run))
		join=$(eval env SCNRESTORE=$snap $cmd $until 2>&1 | tail -1)
		echo "$name @$f: $join"
		rm -f "$snap"
	done
done
