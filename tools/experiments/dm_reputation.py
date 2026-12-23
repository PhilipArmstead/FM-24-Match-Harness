"""Does reputation explain the real-player offsets? Replays a role's real-player check with the incumbent's reputations.

Run from bin/ with the main save loaded and FM24 idle (and no fm.exe patch in place):

    python -I ../tools/experiments/dm_reputation.py [--role dm|if|fb|gk] play --batches 6
    python -I ../tools/experiments/dm_reputation.py [--role dm|if|fb|gk] report

--role (default dm) points dm_players at that role's real-player check (if: right side, if_players.setup; fb: right side;
gk: gk-sk/real, the first 12 keepers, outcome xG for - goals against) and picks the formulas the report compares (MODELS). Below, "Tinubu" is the role's slot holder.

play: replays design profile 0 and one stored real-player batch and stops on any difference (the pairing needs the
stored matches to repeat). Then plays each of dm_players.PLAYERS from his stored real/<opponent>-<uid>.json with only
home, current and world reputation set to Tinubu's (the slot holder's, from the opponent's fixture.json), on the stored
seeds (batches from 0, 100 seeds from 2001), interleaved, resuming. Rows go to real/matches-tinubu-rep.csv.

report: per player, what his own reputations are worth (stored gain − gain with Tinubu's), paired by batch and
opponent; then dm_v1's mean miss and RMS with the stored gains and with the Tinubu-reputation gains, on the same batches.
"""

import argparse
import itertools
import math
import statistics
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import af_strikers as af
import dm_players as dm
import role_weights as rw

REPUTATIONS = ("home_reputation", "current_reputation", "world_reputation")
MODELS = {"dm": ("dm_v1",), "if": ("fm27_line", "positive"), "fb": ("positive", "fm27"), "gk": ("gk_v1", "fm27", "pl31")}
TABLE = None  # set by configure()
OUTCOME = af.outcome  # the keepers' is gk_players.outcome


def configure(role):
    """Points dm_players at the role's real-player check; returns the formulas to compare."""
    global TABLE
    if role == "if":
        import bpd_players as bpd, if_players as ip
        ip.setup()
        bpd.configure()
    elif role == "fb":
        import bpd_players as bpd, fb_players as fb
        fb.setup()
        bpd.configure("right")
    elif role == "gk":
        import gk_players as gk
        global OUTCOME
        for name in ("FOLDER", "REAL", "OPPONENTS", "SLOT", "PLAYERS", "replay_profile"):
            setattr(dm, name, getattr(gk, name))
        OUTCOME = gk.outcome
    TABLE = dm.REAL / ("matches-tinubu-rep.csv" if role == "dm" else "matches-incumbent-rep.csv")
    return MODELS[role]


def field(fixture, name):
    return next(x for x in fixture["fields"] if x.get("name") == f"home.player[{dm.SLOT}].{name}")


def variant(opponent, uid):
    """The player's stored fixture with Tinubu's three reputations."""
    fixture = af.load(dm.REAL / f"{opponent}-{uid}.json")
    tinubu = af.load(dm.FOLDER / opponent / "fixture.json")
    for name in REPUTATIONS:
        field(fixture, name)["u16"] = field(tinubu, name)["u16"]
    return fixture


def play(args):
    stored = af.rows_of(dm.REAL / "matches.csv")
    dm.replay_profile()
    fm24ctl = rw.find_fm24ctl()
    path = dm.REAL / "variant-rep.json"
    uid0 = next(iter(dm.PLAYERS))  # the stored real matches must repeat too
    want = next(r for r in stored if (r["opponent"], r["uid"], r["batch"]) == (dm.OPPONENTS[0], str(uid0), "0"))
    path.write_bytes((dm.REAL / f"{dm.OPPONENTS[0]}-{uid0}.json").read_bytes())
    row = rw.play(fm24ctl, path, "2001-2100", dm.BATCH, uid0, "--keep-build")
    changed = {k: (want[k], str(v)) for k, v in row.items() if want[k] != str(v)}
    if changed:
        raise SystemExit(f"stored {dm.PLAYERS[uid0]} batch 0 differs (before, now): {changed}")
    print(f"{dm.OPPONENTS[0]} {dm.PLAYERS[uid0]} batch 0: replay identical", flush=True)
    done = {(r["opponent"], r["uid"], int(r["batch"])) for r in af.rows_of(TABLE)}
    for batch, opponent, uid in itertools.product(range(args.batches), dm.OPPONENTS, dm.PLAYERS):
        if (opponent, str(uid), batch) in done:
            continue
        af.save(variant(opponent, uid), path)
        first = 2001 + batch * dm.BATCH
        row = rw.play(fm24ctl, path, f"{first}-{first + dm.BATCH - 1}", dm.BATCH, uid, "--keep-build")
        af.append(TABLE, {"opponent": opponent, "uid": str(uid), "batch": batch, **row})
        print(f"batch {batch} {opponent} {dm.PLAYERS[uid]}: {OUTCOME(row):+.3f}", flush=True)
    path.unlink(missing_ok=True)


def paired(rows):
    return {(r["opponent"], r["batch"], r["uid"]): OUTCOME(r) for r in rows}


def report(args):
    stored, rep = paired(af.rows_of(dm.REAL / "matches.csv")), paired(af.rows_of(TABLE))
    keys = {(o, b) for o, b, _ in rep}
    base = statistics.mean(stored[(o, b, "0")] for o, b in keys)  # Tinubu on the same batches
    rows = {r["uid"]: r for r in af.rows_of(dm.REAL / "predictions.csv")}
    models = args.models
    print(f"{len(keys) // len(dm.OPPONENTS)} batches of {dm.BATCH} per opponent. Per player: gain over the slot holder as stored "
          f"and with his reputations, what the player's own are worth (paired ±95%), then {', '.join(models)}")
    gains = {"stored": {}, "tinubu_rep": {}}
    for uid, name in dm.PLAYERS.items():
        u = str(uid)
        both = sorted(k for k in keys if (*k, u) in rep)
        diffs = [stored[(*k, u)] - rep[(*k, u)] for k in both]
        gains["stored"][u] = statistics.mean(stored[(*k, u)] for k in both) - base
        gains["tinubu_rep"][u] = statistics.mean(rep[(*k, u)] for k in both) - base
        ci = 1.96 * statistics.stdev(diffs) / math.sqrt(len(diffs)) if len(diffs) > 1 else math.nan
        print(f"  {name:<20} {gains['stored'][u]:+.3f}  {gains['tinubu_rep'][u]:+.3f}  "
              f"{statistics.mean(diffs):+.3f} ± {ci:.3f}  " + "  ".join(f"{float(rows[u][m]):+.3f}" for m in models))
    for m in models:
        predicted = {u: float(rows[u][m]) for u in gains["stored"]}
        for label, g in gains.items():
            miss = [g[u] - predicted[u] for u in g]
            right, total = dm.ordered(g, predicted)
            line = statistics.linear_regression([predicted[u] for u in g], [g[u] for u in g])
            on_line = math.sqrt(statistics.mean((g[u] - line.intercept - line.slope * predicted[u]) ** 2 for u in g))
            print(f"  {m:<10} vs {label:<10}  mean miss {statistics.mean(miss):+.3f}  RMS {math.sqrt(statistics.mean(x * x for x in miss)):.3f}"
                  f"  line RMS {on_line:.3f}  rank r {statistics.correlation([predicted[u] for u in g], [g[u] for u in g], method='ranked'):+.2f}"
                  f"  pairs {right}/{total}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--role", choices=MODELS, default="dm")
    sub = parser.add_subparsers(dest="mode", required=True)
    sub.add_parser("play").add_argument("--batches", type=int, default=6, help="per player and opponent, 100 seeds each")
    sub.add_parser("report")
    args = parser.parse_args()
    args.models = configure(args.role)
    {"play": play, "report": report}[args.mode](args)


if __name__ == "__main__":
    sys.exit(main())
