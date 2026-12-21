"""Set a fixture's hidden set-piece familiarity and compare goals and xG.

Run with the harness built and FM24 idle, on an export from the loaded save:

    python -I tools/experiments/set_piece_familiarity.py results/set_piece_familiarity/base.json 1-1000

One side must be human-managed and the other AI-managed. "human=V" sets the
familiarity of every routine the human side uses (0-100 in the game; V+1 in 120
is each player's chance of the lift). "ai=V" sets the AI manager's
set_piece_familiarity, which the engine copies to its routines (75 or more;
lower is recomputed). "base" is the unedited fixture. All figures are from the
human side's point of view. See the knowledge base's "FM24 Set
Piece Coach". Prints each variant's per-match means and its difference from the
first variant over the same seeds, with a 95% interval, after every 1,000 seeds.
Finished blocks are kept and not played again.
"""

import argparse
import csv
import json
import math
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BLOCK = 1000  # seeds per file; results so far are printed after each block


def human_side(fixture):
    """The side whose manager has exactly 75: the builder gives every AI manager a bonus of 1 or more."""
    values = {f.get("name"): f.get("u8") for f in fixture["fields"]}
    human = [s for s in ("home", "away") if values.get(f"{s}.manager.set_piece_familiarity") == 75]
    if len(human) != 1:
        raise ValueError("expected one human-managed side (set_piece_familiarity 75); export the fixture again")
    return human[0]


def write_variant(fixture, label, path):
    kind, _, value = label.partition("=")
    human = human_side(fixture)
    ai = "home" if human == "away" else "away"
    names = {
        "base": None,
        "human": re.compile(rf"{human}\.manager\.tactic\.set_pieces\.\w+\[\d+\]\.familiarity"),
        "ai": re.compile(rf"{ai}\.manager\.set_piece_familiarity"),
    }[kind]
    fields = [dict(f) for f in fixture["fields"]]
    if names:
        targets = [f for f in fields if names.fullmatch(f.get("name", ""))]
        if not targets:
            raise ValueError(f"{label}: the fixture has no set-piece familiarity names; export it again")
        for f in targets:
            f["u8"] = int(value)
    with path.open("w", encoding="utf-8") as f:
        json.dump({**fixture, "fields": fields}, f, ensure_ascii=False)


def read_matches(output, human):
    """{seed: {"gf", "ga", "xgf", "xga", "corners"}} for the human side, plus {seed: rng_final}."""
    with output.open(encoding="utf-8", newline="") as f:
        main = {int(r["seed"]): r for r in csv.DictReader(f)}
    if any(r["finished"] != "1" for r in main.values()):
        raise ValueError(f"{output}: unfinished matches")
    matches = {}
    with output.with_name(output.stem + "-teams-per-match.csv").open(encoding="utf-8", newline="") as f:
        for r in csv.DictReader(f):
            m = matches.setdefault(int(r["seed"]), {})
            own = r["side"] == human
            m["gf" if own else "ga"] = float(r["goals"])
            m["xgf" if own else "xga"] = float(r["xg"])
            m["cf" if own else "ca"] = float(r["corners"])
    for m in matches.values():
        m["gd"] = m["gf"] - m["ga"]
        m["xgd"] = m["xgf"] - m["xga"]
    return matches, {s: r["rng_final"] for s, r in main.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("fixture", type=Path)
    parser.add_argument("seeds", help="one range, e.g. 1-1000")
    parser.add_argument("--variants", default="human=0,human=18,human=60,human=100")
    args = parser.parse_args()
    first, last = map(int, args.seeds.split("-"))
    fm24ctl = ROOT / "bin" / "fm24ctl.exe"
    with args.fixture.open(encoding="utf-8") as f:
        fixture = json.load(f)
    directory = args.fixture.resolve().parent
    labels = args.variants.split(",")
    played = {label: ({}, {}) for label in labels}
    for start in range(first, last + 1, BLOCK):
        seeds = f"{start}-{min(start + BLOCK - 1, last)}"
        for label in labels:
            matches, rng = play(fm24ctl, fixture, args.fixture.stem, directory, label, seeds)
            played[label][0].update(matches)
            played[label][1].update(rng)
        report(labels, played)


def play(fm24ctl, fixture, stem, directory, label, seeds):
    name = f"{stem}-{label.replace('=', '')}-{seeds}"
    output = directory / (name + ".csv")
    # fm24ctl writes -teams.csv only after every seed has succeeded
    if not output.with_name(name + "-teams.csv").is_file():
        variant = directory / (name + ".json")
        write_variant(fixture, label, variant)
        subprocess.run(
            [str(fm24ctl), "run", str(variant), seeds, str(output), "--per-match"],
            cwd=fm24ctl.parent, check=True, stdout=subprocess.DEVNULL,
        )
        variant.unlink()
    low, high = map(int, seeds.split("-"))
    matches, rng = read_matches(output, human_side(fixture))
    if len(matches) != high - low + 1:
        raise ValueError(f"{output}: {len(matches)} matches")
    return matches, rng


def report(labels, played):
    keys = ("gf", "ga", "gd", "xgf", "xga", "xgd", "cf", "ca")
    base, base_rng = played[labels[0]]
    n = len(base)
    print(f"{'variant':<9} {'n':>5} " + " ".join(f"{k:>13}" for k in keys) + "  rng changed")
    print(f"{labels[0]:<9} {n:>5} " + " ".join(f"{sum(m[k] for m in base.values()) / n:>13.3f}" for k in keys))
    for label in labels[1:]:
        matches, rng = played[label]
        cells = []
        for k in keys:
            d = [matches[s][k] - base[s][k] for s in base]
            mean = sum(d) / n
            half = 1.96 * math.sqrt(sum((x - mean) ** 2 for x in d) / (n - 1) / n)
            cells.append(f"{mean:+.3f}±{half:.3f}")
        changed = sum(rng[s] != base_rng[s] for s in rng)
        print(f"{label:<9} {n:>5} " + " ".join(f"{c:>13}" for c in cells) + f"  {changed}")
    print(flush=True)


if __name__ == "__main__":
    main()
