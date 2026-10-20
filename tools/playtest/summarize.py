"""Summarize a playtest log (sdmc:/3ds/TMN3DS/playtest.log, source/playlog.c): per stage, the sheets its preload
missed (each with when it first loaded and how often) and its slow frames (how many, the worst, and the runs of them
together: a hitch is one, a heavy scene many in a row).

Usage:
    py tools/playtest/summarize.py [playtest.log]   (default: Azahar's SD card's)
"""
import os
import re
import sys
from collections import OrderedDict, defaultdict

DEFAULT = os.path.join(os.environ.get("APPDATA", ""), "Azahar", "sdmc", "3ds", "TMN3DS", "playtest.log")
RUN_GAP = 5  # (slow frames this close together are one run)


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else DEFAULT
    if not os.path.exists(path):
        sys.exit("No log at %s" % path)
    stages = OrderedDict()

    def stage(ctx):
        name = ctx.split(" room")[0]
        return stages.setdefault(name, {"late": OrderedDict(), "slow": [], "notes": []})

    for line in open(path, encoding="utf-8", errors="replace"):
        f = line.rstrip("\n").split("\t")
        if len(f) < 3:
            continue
        kind, ctx, frame = f[0], f[1], int(re.sub(r"\D", "", f[2]) or 0)
        s = stage(ctx)
        if kind == "LATE":
            entry = s["late"].setdefault(f[3], {"first": frame, "ctx": ctx, "count": 0})
            entry["count"] += 1
        elif kind == "SLOW":
            vals = {k: float(v) for k, v in re.findall(r"(frame|update|cpu|gpu) ([\d.]+)", "\t".join(f[4:]))}
            s["slow"].append({"frame": frame, "ctx": ctx, "state": f[3], "ms": vals.get("frame", 0),
                              "update": vals.get("update", 0), "cpu": vals.get("cpu", 0), "gpu": vals.get("gpu", 0),
                              "at": f[-1].replace("at ", "")})
        elif kind == "NOTE":
            s["notes"].append("frame %d: %s" % (frame, "\t".join(f[3:])))

    for name, s in stages.items():
        print("=" * 70)
        print(name)
        for n in s["notes"]:
            print("  " + n)
        print("  Late sheets: %d" % len(s["late"]))
        for sheet, e in s["late"].items():
            print("    frame %6d  %-50s%s" % (e["first"], sheet, "  (x%d)" % e["count"] if e["count"] > 1 else ""))
        slow = s["slow"]
        play = [x for x in slow if x["state"] == "play"]
        print("  Slow frames: %d (%d while playing)" % (len(slow), len(play)))
        if not slow:
            continue
        by_state = defaultdict(int)
        for x in slow:
            by_state[x["state"]] += 1
        print("    by state: " + ", ".join("%s %d" % kv for kv in sorted(by_state.items(), key=lambda kv: -kv[1])))
        worst = sorted(slow, key=lambda x: -x["ms"])[:5]
        for x in worst:
            print("    worst: frame %d %.1f ms (update %.1f cpu %.1f gpu %.1f) %s at %s" % (
                x["frame"], x["ms"], x["update"], x["cpu"], x["gpu"], x["state"], x["at"]))
        # runs of slow frames while playing
        runs, cur = [], []
        for x in play:
            if cur and x["frame"] - cur[-1]["frame"] > RUN_GAP:
                runs.append(cur)
                cur = []
            cur.append(x)
        if cur:
            runs.append(cur)
        long_runs = sorted((r for r in runs if len(r) > 1), key=lambda r: -len(r))[:8]
        for r in long_runs:
            avg = sum(x["update"] + x["cpu"] for x in r) / len(r)
            gpu = sum(x["gpu"] for x in r) / len(r)
            print("    run: frames %d-%d (%d slow), cpu+update avg %.1f, gpu avg %.1f, at %s (%s)" % (
                r[0]["frame"], r[-1]["frame"], len(r), avg, gpu, r[0]["at"], r[0]["ctx"]))


if __name__ == "__main__":
    main()
