#!/bin/sh
# Replays every stage recording (extracted/scene/Stage_NN_<name>.scn/.rng, from TMNTExtract scene) through the port
# and prints each one's result: "ok: N frames exact", or where it first differs. 8 at a time.
#
#   bash tools/scene_test/run_all.sh [filter]     (filter: a substring of the recordings' names, e.g. Stage_12)
#
# Each replay: the stage's first scene file (multi-room stages load the others), its level, Leo, and the knobs the
# recording was made with: SCNLIVES=99 for the l99/d recordings, SCNSEED its seed (the number in its name: l99 3,
# s5 5, np4 4, ...), SCNNP=1 for the np recordings, SCNDIFF for the difficulty ones (d0 easy, d2 hard).
# Needs the CLion MinGW gcc on PATH (tools/scene_test/run.sh builds scene_test.exe).
# SCN_JOBS_ONLY=1: only lists the runs ("<name>|<env> <command>"), with SCN_EXE in place of scene_test.exe.
# The recordings may be kept xz-compressed (<name>.scn.xz, <name>.rng.xz: tools/scene_test/unxz.py --pack): scene_test
# unpacks them as it reads them.
cd "$(dirname "$0")/../.."
export PATH="/c/Program Files/JetBrains/CLion 2025.2.4/bin/mingw/bin:$PATH"
[ -n "$SCN_JOBS_ONLY" ] || [ -x tools/scene_test/scene_test.exe ] || bash tools/scene_test/run.sh > /dev/null || exit 1
exe=${SCN_EXE:-tools/scene_test/scene_test.exe}
filter="${1:-}"
jobs=$(mktemp)
for scn in extracted/scene/Stage_*.scn extracted/scene/Stage_*.scn.xz; do
	[ -f "$scn" ] || continue
	base=$(basename "${scn%.xz}" .scn)
	case "$base" in *"$filter"*) ;; *) continue ;; esac
	[ -f "extracted/scene/$base.rng" ] || [ -f "extracted/scene/$base.rng.xz" ] || continue
	stage=$(echo "$base" | sed -E 's/^(Stage_[0-9]+)_.*/\1/')
	name=${base#${stage}_}
	stg=$(ls romfs/stage/Stage/$stage/*.stg 2>/dev/null | sort | head -1)
	[ -n "$stg" ] || continue
	env=""
	lvl="$stage"
	case "$name" in
		storyl99*) # (story mode, power level 10 and score 2000, 99 lives: the story runs of Stages 2-16)
			env="SCNSTORY=1 SCNSEED=3 SCNPL=10 SCNSCORE=2000 SCNLIVES=99"
			lvl="${stage}_story" ;;
		storyrad*) # (story mode with radical mode used (SCNRADICAL=1 when recorded): power level, score 2000)
			pl=${name#storyrad}
			env="SCNSTORY=1 SCNSEED=1 SCNPL=$pl SCNSCORE=2000"
			lvl="${stage}_story" ;;
		storyp*) # (story mode: the level's story export; the hero's power level, its score 2000 from level 10)
			pl=${name#storyp}
			env="SCNSTORY=1 SCNSEED=1 SCNPL=$pl SCNSCORE=$([ "$pl" -ge 10 ] && echo 2000 || echo 0)"
			lvl="${stage}_story" ;;
		l99*) env="SCNLIVES=99 SCNSEED=3" ;;
		d0) env="SCNLIVES=99 SCNSEED=1 SCNDIFF=0" ;;
		d2) env="SCNLIVES=99 SCNSEED=1 SCNDIFF=2" ;;
		np*) env="SCNNP=1 SCNSEED=${name#np}" ;;
		s5) env="SCNLIVES=99 SCNSEED=5" ;;
		s3c) env="SCNSEED=3" ;;
		s*) env="SCNSEED=${name#s}" ;;
	esac
	echo "$base|$env $exe romfs $stg romfs/level/$lvl.lvl Leo extracted/scene/$base.scn extracted/scene/$base.rng" >> "$jobs"
done
# The How To Play demo (TMNTExtract howtoplay, seed 1): HowToPlay_a1 in arcade mode, HowToPlay_s1 in story mode,
# HowToPlay_s1pl6 in story mode with a played save (every hero at power level 6, score 1166: SCNPL, SCNSCORE)
for base in HowToPlay_a1 HowToPlay_s1 HowToPlay_s1pl6; do
	case "$base" in *"$filter"*) ;; *) continue ;; esac
	[ -f "extracted/scene/$base.rng" ] || [ -f "extracted/scene/$base.rng.xz" ] || continue
	env=""
	[ "$base" = HowToPlay_s1 ] && env="SCNSTORY=1"
	[ "$base" = HowToPlay_s1pl6 ] && env="SCNSTORY=1 SCNPL=6 SCNSCORE=1166"
	echo "$base|$env $exe romfs romfs/stage/HowToPlay.stg romfs/level/HowToPlay.lvl Leo extracted/scene/$base.scn extracted/scene/$base.rng" >> "$jobs"
done
if [ -n "$SCN_JOBS_ONLY" ]; then
	cat "$jobs"
	rm -f "$jobs"
	exit 0
fi
xargs -P 8 -I{} sh -c 'line="{}"; name=${line%%|*}; cmd=${line#*|}; echo "$name: $(eval env $cmd 2>&1 | tail -1)"' < "$jobs"
rm -f "$jobs"
