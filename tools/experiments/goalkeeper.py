"""Sweep the home goalkeeper's attributes one at a time and compare goals conceded.

Run from bin/ on Windows, with the harness built there and FM24 idle after
"Simulate Match", before "Continue":

    python -I ../tools/experiments/goalkeeper.py
    python -I ../tools/experiments/goalkeeper.py --seeds 1-100 --attributes handling,reflexes

It exports the next fixture with seed 42, picks the home starter with the
highest GK position rating (or --keeper N), runs the unmodified fixture, then
one variant per (attribute, level) with only that attribute changed. Levels are
stored values (1-100, five times the shown value; default 25 and 100 = shown 5
and 20). Every variant uses the same seeds.

Per variant it prints goals conceded per match (home keeper = away goals) with
a 95% interval on the paired difference from baseline, the opponent's xG, xG
minus goals conceded, saves, and how many seeds' rng_final changed (0 means the
engine never read the attribute in these matches). Results go in
results/goalkeeper/summary.csv. Later invocations overwrite their outputs.
"""

import argparse
import csv
import json
import math
import re
import subprocess
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

DEFAULT_ATTRIBUTES = (
    "handling,reflexes,agility,aerial_reach,one_on_ones,rushing_out,command_of_area,"
    "punching,eccentricity,communication,kicking,throwing,positioning,anticipation,"
    "decisions,concentration,composure"
)


def find_keeper(fixture):
    best = None
    for field in fixture["fields"]:
        m = re.fullmatch(r"home\.player\[(\d+)\]\.ratings", field.get("name", ""))
        if m and int(m.group(1)) < 11:
            gk = field["u8map"]["pos_gk"]
            if best is None or gk > best[1]:
                best = (int(m.group(1)), gk)
    if best is None:
        raise ValueError("The exported fixture has no labelled home player ratings")
    return best[0]


def write_variant(original, label, keeper, attribute, value):
    with original.open(encoding="utf-8") as f:
        fixture = json.load(f)
    name = f"home.player[{keeper}].ratings"
    ratings = next((x["u8map"] for x in fixture["fields"] if x.get("name") == name), None)
    if ratings is None or attribute not in ratings:
        raise ValueError(f"{name}: no rating {attribute!r}")
    ratings[attribute] = value
    variant = original.with_name(original.stem + "-" + label + ".json")
    with variant.open("w", encoding="utf-8") as f:
        json.dump(fixture, f, ensure_ascii=False)
        f.write("\n")
    return variant


def run_fixture(fixture, seeds, count, fm24ctl):
    """Returns ({seed: (goals_against, rng_final)}, opponent xg, keeper saves) per match."""
    output = fixture.with_suffix(".csv")
    subprocess.run(
        [str(fm24ctl), "run", str(fixture), seeds, str(output), "--detailed"],
        cwd=fm24ctl.parent,
        check=True,
        stdout=subprocess.DEVNULL,
    )
    results = {}
    with output.open(encoding="utf-8", newline="") as f:
        for row in csv.DictReader(f):
            if row["finished"] != "1":
                raise ValueError(f"{output}: seed {row['seed']} did not finish")
            results[int(row["seed"])] = (int(row["away_goals"]), row["rng_final"])
    if len(results) != count:
        raise ValueError(f"{output}: expected {count} results, got {len(results)}")
    with output.with_name(output.stem + "-teams.csv").open(encoding="utf-8", newline="") as f:
        xg = float(next(r for r in csv.DictReader(f) if r["side"] == "away")["xg"])
    with output.with_name(output.stem + "-players.csv").open(encoding="utf-8", newline="") as f:
        # shortcut: the keeper is the home player with the most saves; fine while he plays every match
        saves = max(
            float(r["saves_held"]) + float(r["saves_parried"]) + float(r["saves_tipped"])
            for r in csv.DictReader(f)
            if r["side"] == "home"
        )
    return results, xg, saves


def summarise(label, results, xg, saves, baseline):
    against = sum(a for a, _ in results.values()) / len(results)
    row = {
        "variant": label,
        "goals_against": f"{against:.3f}",
        "diff": "",
        "ci95": "",
        "opponent_xg": f"{xg:.3f}",
        "xg_minus_ga": f"{xg - against:.3f}",
        "saves": f"{saves:.2f}",
        "seeds_rng_changed": "",
    }
    if baseline:
        d = [results[s][0] - baseline[s][0] for s in results]
        mean = sum(d) / len(d)
        sd = math.sqrt(sum((x - mean) ** 2 for x in d) / (len(d) - 1)) if len(d) > 1 else 0.0
        row["diff"] = f"{mean:+.3f}"
        row["ci95"] = f"{1.96 * sd / math.sqrt(len(d)):.3f}"
        row["seeds_rng_changed"] = sum(results[s][1] != baseline[s][1] for s in results)
    return row


def seed_count(seeds):
    count = 0
    for part in seeds.split(","):
        low, _, high = part.partition("-")
        count += int(high or low) - int(low) + 1
    return count


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--seeds", default="1-300", help="seed pattern (default 1-300)")
    parser.add_argument("--attributes", default=DEFAULT_ATTRIBUTES, help="comma-separated rating keys")
    parser.add_argument("--levels", default="25,100", help="stored values to test (default 25,100)")
    parser.add_argument("--keeper", type=int, help="home.player index of the keeper")
    args = parser.parse_args()
    started = time.perf_counter()
    fm24ctl = Path("fm24ctl.exe").resolve()
    if not fm24ctl.is_file():
        fm24ctl = Path("../bin/fm24ctl.exe").resolve()
    if not fm24ctl.is_file():
        raise FileNotFoundError("fm24ctl.exe not found in the working directory or ../bin/")
    count = seed_count(args.seeds)
    levels = [int(v) for v in args.levels.split(",")]
    if not all(1 <= v <= 100 for v in levels):
        raise ValueError("--levels must be stored values 1-100")
    directory = ROOT / "results" / "goalkeeper"
    directory.mkdir(parents=True, exist_ok=True)
    original = directory / "next-fixture.json"
    subprocess.run(
        [str(fm24ctl), "get-next-fixture", str(original), "--seed", "42"],
        cwd=fm24ctl.parent,
        check=True,
    )
    with original.open(encoding="utf-8") as f:
        fixture = json.load(f)
    keeper = args.keeper if args.keeper is not None else find_keeper(fixture)
    ratings = next(x["u8map"] for x in fixture["fields"] if x.get("name") == f"home.player[{keeper}].ratings")
    print(f"keeper home.player[{keeper}], pos_gk {ratings['pos_gk']}", flush=True)

    print(f"{'variant':<24} {'GA':>6} {'diff':>7} {'±95%':>6} {'xGA':>6} {'xG-GA':>6} {'saves':>6} rng", flush=True)
    rows = []

    def report(row):
        rows.append(row)
        print(
            f"{row['variant']:<24} {row['goals_against']:>6} {row['diff']:>7} {row['ci95']:>6}"
            f" {row['opponent_xg']:>6} {row['xg_minus_ga']:>6} {row['saves']:>6} {row['seeds_rng_changed']}",
            flush=True,
        )

    baseline, xg, saves = run_fixture(original, args.seeds, count, fm24ctl)
    report(summarise("baseline", baseline, xg, saves, None))
    for attribute in args.attributes.split(","):
        for value in levels:
            label = f"{attribute}-{value}"
            if ratings[attribute] == value:
                print(f"{label:<24} (same as baseline, skipped)", flush=True)
                continue
            results, xg, saves = run_fixture(
                write_variant(original, label, keeper, attribute, value), args.seeds, count, fm24ctl
            )
            report(summarise(label, results, xg, saves, baseline))

    with (directory / "summary.csv").open("w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)
    print(f"Experiment took {time.perf_counter() - started:.2f} seconds", flush=True)


if __name__ == "__main__":
    main()
