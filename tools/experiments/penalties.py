"""Which attributes make a good penalty taker and a good penalty-saving goalkeeper, from forced shootouts.

Run from bin/ on Windows, with the harness built there, the main save loaded and FM24 idle. The design is in the
knowledge base ("FM24 Penalties — Experiment Design"); results/penalties/fixture.json is the match played.

    python ../tools/experiments/awake.py -I ../tools/experiments/penalties.py pilot
    python ../tools/experiments/awake.py -I ../tools/experiments/penalties.py design --variants 90 --label full
    python -I ../tools/experiments/penalties.py fit --label full

pilot: checks a fixed Penalty Taking of 5 against 20 (everything else 12), how long the kicks take, that conversion doesn't drift
from kick to kick, and that a seed repeats.

design: each variant draws four profiles from 5-20: the home taker, away taker, home keeper and away keeper. A side's outfield
players all get its taker's values and its goalkeepers its keeper's, so the profile holds whoever the game picks to take
(kicks.csv says who did). A variant plays --seeds with 50 kicks a side. Deterministic, and it resumes where it stopped.

real: takes real players from their get-player files into the home side's last slot (keepers into the away side's), alone with
the penalties, and compares what they score (or let in) with what the label's fit predicts; its predictions are written
first. Everyone else is at 12.

fit: logistic regression of scored on taker and keeper values, with an intercept per side and standard errors clustered by variant.
"""

import argparse
import csv
import json
import math
import random
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))  # -I leaves the script's folder out
import role_weights as rw

RESULTS = rw.ROOT / "results" / "penalties"
KICKS = 50
MATCH_KICKS = 5  # with --in-match; the game can't stand a match with very many goals
TAKER = ("penalty_taking,technique,pressure,composure,decisions,concentration,determination,finishing,"
         "important_matches,consistency").split(",")
KEEPER = ("anticipation,reflexes,agility,aerial_reach,handling,concentration,one_on_ones,positioning,decisions,"
          "acceleration,height").split(",")
HEIGHTS = (180, 200)  # cm
# real players, chosen to spread Penalty Taking, Pressure and Agility (2026-12-23)
REAL_TAKERS = {28049320: "Kane", 43010773: "Immobile", 29179241: "Haaland", 98028755: "Salah", 62182055: "Vlahović",
               92051583: "Werner", 11022221: "Muriqi", 28059683: "Ironside", 28005568: "Henderson",
               28104124: "Alexander-Arnold", 67217524: "Rodri", 14186894: "Foyth", 28121779: "Gardner", 2002076942: "Dudley"}
REAL_KEEPERS = {98040383: "Kobel", 14020367: "Martínez", 29111433: "Raya", 43252073: "Donnarumma", 19058734: "Alisson",
                28054565: "Pickford", 29023036: "Sam Walker", 2000298712: "Warren"}
LEVELS = ("condition", "sharpness[0]", "sharpness[1]", "fatigue")
SIDES = ("home", "away")
COLUMNS = [f"{side}_{role}_{a}" for side in SIDES for role, names in (("taker", TAKER), ("keeper", KEEPER)) for a in names]


def draw(index):
    """{side_role_attribute: value} of variant `index`, the same on every invocation."""
    rng = random.Random(f"penalties-{index}")
    return {c: rng.randint(*(HEIGHTS if c.endswith("height") else (5, 20))) for c in COLUMNS}


def level(**changes):
    """Every attribute at 12 (height 190), but for `changes` to both sides' values, e.g. taker_penalty_taking=5."""
    return {c: changes.get(c.split("_", 1)[1], 190 if c.endswith("height") else 12) for c in COLUMNS}


def apply_variant(fixture, values):
    fields = {x["name"]: x for x in fixture["fields"] if ".player[" in x.get("name", "")}
    for name in [n for n in fields if n.endswith("].ratings")]:
        player, side = name[:-len("ratings")], name.split(".")[0]
        ratings = fields[name]["u8map"]
        role, names = ("keeper", KEEPER) if ratings["pos_gk"] == 20 else ("taker", TAKER)
        for a in names:
            value = values[f"{side}_{role}_{a}"]
            if a == "pressure":
                fields[player + "personality.pressure"]["u8"] = value
            elif a == "height":
                fields[player + "height"]["u32"] = struct.unpack("<I", struct.pack("<f", value / 100))[0]
            else:
                ratings[a] = value * 5


def goalkeepers(fixture):
    uids = {x["name"]: x["u32"] for x in fixture["fields"] if x.get("name", "").endswith("].person_uid")}
    return {uids[x["name"].replace("ratings", "person_uid")] for x in fixture["fields"]
            if x.get("name", "").endswith("].ratings") and x["u8map"]["pos_gk"] == 20}


def kicks_a_side(flags):
    return MATCH_KICKS if "--in-match" in flags else KICKS


def play(fm24ctl, directory, values, seeds, *flags):
    """The kicks (as dicts) of one variant."""
    fixture = json.loads((RESULTS / "fixture.json").read_text(encoding="utf-8"))
    apply_variant(fixture, values)
    variant, output = directory / "variant.json", directory / "variant.csv"
    variant.write_text(json.dumps(fixture, ensure_ascii=False), encoding="utf-8")
    rw.fm24ctl_run(fm24ctl, "run", variant, seeds, output, "--keep-build", "--shootout", kicks_a_side(flags), *flags)
    with (directory / "variant-kicks.csv").open(encoding="utf-8", newline="") as f:
        kicks = list(csv.DictReader(f))
    expected = 2 * kicks_a_side(flags) * rw.seed_count(seeds)
    if len(kicks) != expected:
        print(f"note: {len(kicks)} of {expected} kicks (a match reached the last tick)")
    return kicks


def proportion(kicks):
    n = len(kicks)
    p = sum(k["scored"] == "1" for k in kicks) / n
    return p, 1.96 * math.sqrt(p * (1 - p) / n)


def pilot(args):
    fm24ctl = rw.find_fm24ctl()
    directory = RESULTS / "pilot"
    directory.mkdir(parents=True, exist_ok=True)
    started = time.perf_counter()
    low = play(fm24ctl, directory, level(taker_penalty_taking=5), args.seeds)
    seconds = time.perf_counter() - started
    print(f"one variant ({args.seeds}, {len(low)} kicks): {seconds:.1f} s")
    print("same seeds, same kicks:", play(fm24ctl, directory, level(taker_penalty_taking=5), args.seeds) == low)
    high = play(fm24ctl, directory, level(taker_penalty_taking=20), args.seeds)
    everything = low + high
    for name, kicks in (("Penalty Taking 5", low), ("Penalty Taking 20", high), ("both", everything)):
        p, margin = proportion(kicks)
        saved = sum(k["saved"] == "1" for k in kicks) / len(kicks)
        print(f"{name}: scored {p:.1%} ± {margin:.1%}, saved {saved:.1%}, off target {1 - p - saved:.1%}")
    for side in SIDES:
        mine = [k for k in everything if k["side"] == side]
        early, late = ([k for k in mine if low_ <= int(k["kick"]) <= low_ + 9] for low_ in (1, 41))
        print(f"{side}: importance {sorted({k['importance'] for k in mine})}, takers {len({k['taker_uid'] for k in mine})}, "
              + ", ".join("kicks {} {:.1%} ± {:.1%}".format(n, *proportion(ks)) for n, ks in (("1-10", early), ("41-50", late))))
    print("last kick at tick", max(int(k["clock_ticks"]) for k in everything), "of 48001")


def design(args):
    fm24ctl = rw.find_fm24ctl()
    directory = RESULTS / args.label
    directory.mkdir(parents=True, exist_ok=True)
    keepers = goalkeepers(json.loads((RESULTS / "fixture.json").read_text(encoding="utf-8")))
    table = directory / "kicks.csv"
    header = ["variant", "seeds", "seed", "side", "kick", "scored", "saved", "taker_uid", "keeper_uid", "importance", "clock_ticks",
              "dive_delay", "lead"]
    done = set()
    if table.is_file():
        with table.open(encoding="utf-8", newline="") as f:
            for r in csv.DictReader(f):
                if r["seeds"] != args.seeds:
                    raise ValueError(f"{table} was made with other --seeds; use a new --label")
                done.add(int(r["variant"]))
    else:
        with table.open("w", encoding="utf-8", newline="") as f:
            csv.writer(f).writerow(header)
    todo = [i for i in range(args.variants) if i not in done]
    started = time.perf_counter()
    for n, i in enumerate(todo, 1):
        kicks = play(fm24ctl, directory, draw(i), args.seeds, *args.flags)
        # a sent-off or injured goalkeeper's stand-in doesn't have the keeper's profile
        kept = [k for k in kicks if int(k["keeper_uid"]) in keepers and int(k["taker_uid"]) not in keepers]
        rows = [{"variant": i, "seeds": args.seeds, **k} for k in kept]
        with table.open("a", encoding="utf-8", newline="") as f:
            csv.DictWriter(f, fieldnames=header).writerows(rows)
        print(f"variant {i}: scored {proportion(kept)[0]:.1%} of {len(kept)}, {len(kicks) - len(kept)} dropped "
              f"({n}/{len(todo)}, {(time.perf_counter() - started) / n:.1f} s each)", flush=True)
    for name in ("variant.json", "variant.csv", "variant-kicks.csv"):
        (directory / name).unlink(missing_ok=True)


def inverse(a):
    k = len(a)
    a = [row[:] + [float(i == j) for j in range(k)] for i, row in enumerate(a)]
    for c in range(k):
        p = max(range(c, k), key=lambda r: abs(a[r][c]))
        if abs(a[p][c]) < 1e-9:
            raise ValueError("singular design: too few variants for the attributes")
        a[c], a[p] = a[p], a[c]
        a[c] = [v / a[c][c] for v in a[c]]
        for r in range(k):
            if r != c:
                f = a[r][c]
                a[r] = [v - f * w for v, w in zip(a[r], a[c])]
    return [row[k:] for row in a]


def fit_logistic(rows):
    """rows: (cluster, x, kicks, goals), one per variant and side. Returns (coefficients, clustered standard errors)."""
    k = len(rows[0][1])
    b = [0.0] * k
    for _ in range(50):
        gradient, hessian, scores = [0.0] * k, [[0.0] * k for _ in range(k)], {}
        for cluster, x, n, goals in rows:
            p = 1 / (1 + math.exp(-sum(bi * xi for bi, xi in zip(b, x))))
            score = scores.setdefault(cluster, [0.0] * k)
            for i, xi in enumerate(x):
                gradient[i] += (goals - n * p) * xi
                score[i] += (goals - n * p) * xi
                for j, xj in enumerate(x):
                    hessian[i][j] += n * p * (1 - p) * xi * xj
        bread = inverse(hessian)
        move = [sum(h * g for h, g in zip(row, gradient)) for row in bread]
        b = [bi + m for bi, m in zip(b, move)]
        if max(map(abs, move)) < 1e-9:
            influence = [[sum(h * s for h, s in zip(row, score)) for row in bread] for score in scores.values()]
            g = len(scores)
            return b, [math.sqrt(sum(v[i] ** 2 for v in influence) * g / (g - k)) for i in range(k)]
    raise ValueError("the logistic fit did not converge")


def predictors(values, side):
    """1, home, then the taker's values - 12.5 and the other side's keeper's (height - 190 cm)."""
    other = SIDES[side == "home"]
    return [1.0, float(side == "home"), *(values[f"{side}_taker_{a}"] - 12.5 for a in TAKER),
            *(values[f"{other}_keeper_{a}"] - (190 if a == "height" else 12.5) for a in KEEPER)]


def shown(player, a):
    """An attribute (height in cm) of a get-player file, on the 1-20 scale without rounding."""
    fields = {x["name"]: x for x in player["fields"] if x.get("name")}
    if a == "pressure":
        return fields["personality.pressure"]["u8"]
    if a == "height":
        return 100 * struct.unpack("<f", struct.pack("<I", fields["height"]["u32"]))[0]
    return fields["ratings"]["u8map"][a] / 5


def real_fixture(fm24ctl, directory, uid, role):
    """The fixture at level() with the real player as the home side's only good taker, or as the away keeper."""
    source = next(rw.ROOT.joinpath("results").glob(f"**/{uid}.json"))
    player = json.loads(source.read_text(encoding="utf-8"))
    fixture = json.loads((RESULTS / "fixture.json").read_text(encoding="utf-8"))
    apply_variant(fixture, level())
    slot = "home.player[10]" if role == "taker" else "away.player[0]"
    fields = {x["name"]: x for x in fixture["fields"] if x.get("name")}
    if role == "taker":  # or the game would have the best of them take the kicks
        for name, x in fields.items():
            if name.startswith("home.player[") and name.endswith("].ratings"):
                x["u8map"].update(penalty_taking=1, composure=1, finishing=1)
    for x in player["fields"]:
        if x.get("name") in LEVELS:
            x["u16"] = fields[f"{slot}.{x['name']}"]["u16"]
    base, levelled, output = (directory / n for n in ("base.json", "player.json", "real.json"))
    base.write_text(json.dumps(fixture, ensure_ascii=False), encoding="utf-8")
    levelled.write_text(json.dumps(player, ensure_ascii=False), encoding="utf-8")
    rw.fm24ctl_run(fm24ctl, "inject-player", base, slot, levelled, output, "--allow-duplicate")
    return output, player


def real(args):
    directory = RESULTS / args.output
    directory.mkdir(parents=True, exist_ok=True)
    totals = {}
    with (RESULTS / args.label / "kicks.csv").open(encoding="utf-8", newline="") as f:
        for r in csv.DictReader(f):
            if args.label == "full" and r["kick"] == "1":
                continue  # a side's first kick is another matter
            t = totals.setdefault((int(r["variant"]), r["side"]), [0, 0])
            t[0] += 1
            t[1] += int(r["scored"])
    b, _ = fit_logistic([(i, predictors(draw(i), side), n, goals) for (i, side), (n, goals) in totals.items()])
    fm24ctl = rw.find_fm24ctl()
    jobs = [("taker", u, n) for u, n in REAL_TAKERS.items()] + [("keeper", u, n) for u, n in REAL_KEEPERS.items()]
    predicted = {}
    for role, uid, name in jobs:
        _, player = real_fixture(fm24ctl, directory, uid, role)
        values = level(**{f"{role}_{a}": shown(player, a) for a in (TAKER if role == "taker" else KEEPER)})
        predicted[uid] = 1 / (1 + math.exp(-sum(c * x for c, x in zip(b, predictors(values, "home")))))
    with (directory / "predictions.csv").open("w", encoding="utf-8", newline="") as f:
        csv.writer(f).writerows([("role", "uid", "name", "predicted"), *((r, u, n, f"{predicted[u]:.4f}") for r, u, n in jobs)])
    results = {}
    for role, uid, name in jobs:
        path, _ = real_fixture(fm24ctl, directory, uid, role)
        rw.fm24ctl_run(fm24ctl, "run", path, args.seeds, directory / "real.csv", "--keep-build",
                       "--human-control",  # or the assistant takes some of them off at half-time
                       "--shootout",
                       MATCH_KICKS if "--in-match" in args.flags else 100, *args.flags)
        with (directory / "real-kicks.csv").open(encoding="utf-8", newline="") as f:
            kicks = [k for k in csv.DictReader(f) if k["side"] == "home" and int(k[f"{role}_uid"]) == uid
                     and ("--in-match" in args.flags or k["kick"] != "1")]
        p, margin = proportion(kicks)
        results[uid] = p
        print(f"{role} {name:<17} predicted {predicted[uid]:.1%}, scored {p:.1%} ± {margin:.1%} ({len(kicks)} kicks, "
              f"miss {100 * (p - predicted[uid]):+.1f})", flush=True)
    for role, names in (("taker", REAL_TAKERS), ("keeper", REAL_KEEPERS)):
        uids = list(names)
        misses = [100 * (results[u] - predicted[u]) for u in uids]
        mean = sum(misses) / len(misses)
        # pairs further apart than the noise: 3 points
        pairs = [(u, v) for i, u in enumerate(uids) for v in uids[i + 1:] if abs(results[u] - results[v]) > 0.03]
        right = sum((results[u] > results[v]) == (predicted[u] > predicted[v]) for u, v in pairs)
        print(f"{role}s: mean miss {mean:+.1f} points, scatter {math.sqrt(sum((m - mean) ** 2 for m in misses) / len(misses)):.1f}, "
              f"clear pairs in the right order {right}/{len(pairs)}")


def self_test():
    rng = random.Random(1)
    truth = [1.1, 0.1] + [0.0] * (len(TAKER) + len(KEEPER))
    truth[2], truth[2 + len(TAKER)] = 0.05, -0.04
    rows = []
    for i in range(400):
        values = draw(i)
        for side in SIDES:
            x = predictors(values, side)
            p = 1 / (1 + math.exp(-sum(t * v for t, v in zip(truth, x))))
            rows.append((i, x, 200, sum(rng.random() < p for _ in range(200))))
    b, se = fit_logistic(rows)
    assert all(abs(bi - t) < 4 * s for bi, t, s in zip(b, truth, se)), (b, se)
    assert se[2] < 0.005 < truth[2], se[2]


def fit(args):
    self_test()
    totals = {}
    with (RESULTS / args.label / "kicks.csv").open(encoding="utf-8", newline="") as f:
        for r in csv.DictReader(f):
            t = totals.setdefault((int(r["variant"]), r["side"]), [0, 0])
            t[0] += 1
            t[1] += int(r["scored"])
    rows = [(i, predictors(draw(i), side), n, goals) for (i, side), (n, goals) in totals.items()]
    b, se = fit_logistic(rows)
    n, goals = (sum(t[i] for t in totals.values()) for i in (0, 1))
    p = goals / n
    slope = 100 * p * (1 - p)  # percentage points of conversion per unit of log-odds, at the average
    print(f"{len({i for i, _ in totals})} variants, {n} kicks, {p:.1%} scored; home takers {slope * b[1]:+.1f} ± {1.96 * slope * se[1]:.1f} points")
    terms = [("taker", a) for a in TAKER] + [("keeper", a) for a in KEEPER]
    with (RESULTS / args.label / "weights.csv").open("w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["role", "attribute", "log_odds", "se", "points", "points_se"])
        for (role, a), bi, s in zip(terms, b[2:], se[2:]):
            w.writerow([role, a, f"{bi:.5f}", f"{s:.5f}", f"{slope * bi:.4f}", f"{slope * s:.4f}"])
    print("percentage points of conversion per attribute point (height: per cm), ±95%, and over 5→20 (180→200 cm):")
    for role, names in (("taker", TAKER), ("keeper", KEEPER)):
        print(role)
        found = [(a, bi, s) for (r, a), bi, s in zip(terms, b[2:], se[2:]) if r == role]
        for a, bi, s in sorted(found, key=lambda t: -abs(t[1])):
            span = 20 if a == "height" else 15
            print(f"  {a:<18} {slope * bi:+7.3f} ± {1.96 * slope * s:.3f}  {span * slope * bi:+6.1f}  z {bi / s:+.1f}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    p = commands.add_parser("pilot")
    p.add_argument("--seeds", default="1-11")
    p.set_defaults(run=pilot)
    p = commands.add_parser("design")
    p.add_argument("--variants", type=int, required=True)
    p.add_argument("--seeds", default="1-11")
    p.add_argument("--label", required=True)
    p.add_argument("--rotate-takers", dest="flags", action="append_const", const="--rotate-takers", default=[],
                   help="everyone takes turns; goalkeepers' kicks are dropped")
    p.add_argument("--dive-at-once", dest="flags", action="append_const", const="--dive-at-once",
                   help="every kick is like the first a keeper faces after open play")
    p.add_argument("--in-match", dest="flags", action="append_const", const="--in-match",
                   help=f"penalties during the match instead of a shootout ({MATCH_KICKS} a side a match)")
    p.set_defaults(run=design)
    p = commands.add_parser("fit")
    p.add_argument("--label", required=True)
    p.set_defaults(run=fit)
    p = commands.add_parser("real")
    p.add_argument("--label", default="full", help="whose kicks give the predictions")
    p.add_argument("--output", default="real")
    p.add_argument("--seeds", default="1-44")
    p.add_argument("--in-match", dest="flags", action="append_const", const="--in-match", default=[])
    p.set_defaults(run=real)
    args = parser.parse_args()
    args.run(args)


if __name__ == "__main__":
    main()
