"""Play real goalkeepers, unmodified, as the Sweeper Keeper (defend) and compare them with the formulas.

Run from bin/ with the main save loaded and FM24 idle, after role_weights.py `design --slot 0 --role gk
... --label gk-sk/<opponent>` has made the fixtures and profiles:

    python -I ../tools/experiments/gk_players.py candidates
    python -I ../tools/experiments/gk_players.py predict
    python -I ../tools/experiments/gk_players.py play --batches 12
    python -I ../tools/experiments/gk_players.py report
    python -I ../tools/experiments/gk_players.py swap --batches 24

--set new (before the mode) works on NEW_PLAYERS in gk-sk/new/ instead: keepers nobody had tested, chosen so
that the formulas disagree. Their predictions include v3, and the incumbent's matches are taken from real/.

candidates: scores every `get-player` file in results/role_weights/gk-sk/real/candidates (offline),
to choose PLAYERS.

predict: saves every formula's prediction for PLAYERS to real/predictions.csv, never rewritten:
- gk_v1: the fitted weights (gk-sk/weights.csv, copied to real/weights-used.csv), linear in shown - 10;
- v3: the two-part fit pulled towards the forum formulas (gk-sk/weights-v3.csv), on its own scale too;
- key: FM24's own Sweeper Keeper (defend) lists, key 1 and preferable ½ (sub_1419CFC60);
- pl31: PL 3.1 GK as the user gave it; pl31m: its match-only edit (the user's ST/DM rule);
- fm27: FM27 GK weights, on the FM27 ST curves where one exists, a straight line otherwise;
- ca: Current Ability (no scale: judged on order and on a line only).
Each gain is over the incumbent keeper. gk_v1 is on its own scale; the others get theirs from the
random profiles (the profile outcome against the formula's score).

play: first replays design profile 0 against Arsenal and stops on any difference. Then plays the
incumbent and each keeper in home.player[0] (inject-player keeps the slot's role and familiarity),
everyone at the incumbent's condition, sharpness and fatigue and at morale 18, against each
opponent, in batches of 100 seeds from 2001 (the profiles used 1-20). Batches are interleaved, so an
interrupted run stays balanced; it resumes where it stopped.

report: each keeper's measured gain (xG for - goals against, the opponents weighing the same)
against every formula, judged on order first, then on size, as dm_players.py.

swap: is what gk_v1 misses in Kobel inside the 36 varied attributes or outside them? Plays the incumbent
with Kobel's 36, Kobel with the incumbent's 36, and each with the other's value of each further part in PARTS
(real/swap.csv), on the seeds of `play`. `play`'s matches of the two unmodified keepers are reused, and their further
batches go to swap.csv too. Then prints the gains and the effect of each part. Same resuming; --batches 0 only prints.
"""

import argparse
import csv
import itertools
import math
import statistics
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import af_strikers as af
import dm_players as dm
import role_weights as rw

FOLDER = rw.RESULTS / "gk-sk"
REAL = FOLDER / "real"  # main() switches REAL and PLAYERS for --set new
OPPONENTS = ("Arsenal", "Bayern", "Leverkusen")
SLOT = 0
BATCH = 100
LEVELS = ("condition", "sharpness[0]", "sharpness[1]", "fatigue")
BASELINE_NAME = "incumbent"
# chosen from `candidates` (2026-12-18) to spread the predictions and set the formulas against each other
PLAYERS = {
    98040383: "Kobel", 43252073: "Donnarumma", 29111433: "Raya",            # agile: gk_v1's top
    55057659: "Ederson", 64016316: "Oblak", 69000199: "Sommer",              # high CA / key, low agility or acceleration
    18026122: "Courtois", 29083750: "Pope",                                  # aerial giants: FM27 and PL 3.1 rate them higher
    29137376: "Harry Lewis", 28010402: "Foderingham",                        # CA and key disagree with gk_v1
    28060298: "Fitzsimons", 29085912: "Townsend",                            # lower level; Fitzsimons quick but not agile
}
# chosen 2026-12-19 from all 5,839 keepers of CA 65+ in the save: CA 115-155 (so what CA itself is worth stays out of it),
# no newgens, and the set of 12 on which the formulas' predictions differ most after fitting a line
NEW_PLAYERS = {
    19270232: "Hugo Souza", 43094150: "Provedel", 67030171: "De Gea", 28108492: "Murić", 67156610: "Rubén Blanco",
    25059073: "Markovič", 51016028: "Lajud", 75058374: "Ahumada", 14023026: "Andrada", 43206243: "Reinholds",
    35017377: "Baumann", 45112057: "Osako",
}

# FM24's Sweeper Keeper (defend) lists (sub_1419CFC60, role bit 0x1000, defend duty 0x200000)
KEY = ("command_of_area", "kicking", "anticipation", "one_on_ones", "positioning", "reflexes", "agility", "concentration")
PREFERABLE = ("handling", "aerial_reach", "communication", "throwing", "first_touch", "passing", "vision", "decisions",
              "rushing_out", "acceleration", "composure")

# as the user gave it (2026-12-17); First Touch appears twice, kept as given
PL31 = ("(agility * 34 + reflexes * 27.73 + acceleration * 9.44 + aerial_reach * 8.32 + handling * 5 + command_of_area * 5 + "
        "determination * 5.17 + pace * 3.96 + aggression * 3.5 + consistency * 2.54 + teamwork * 2.54 + one_on_ones * 2.31 + "
        "bravery * 2.29 + first_touch * 2.19 + composure * 2.08 + vision * 2 + decisions * 1.875 + first_touch * 1.84 + "
        "rushing_out * 1.74 + punching * 1.70 + concentration * 1.46 + off_the_ball * 1.17 + work_rate * 0.96 + "
        "anticipation * 0.83 + professionalism * 1.84 + leadership * 1 + ambition * 0.8 + jumping_reach * 0.5 + "
        "natural_fitness * 0.5 + pressure * 0.2 + loyalty * 0.2 + important_matches * 0.2 + temperament * 0.1 - "
        "throwing * 0.24 - technique * 0.31 - stamina * 2.23 - strength * 3.11 - kicking * 3.41 - positioning * 0.92 - "
        "eccentricity * 2.55 - injury_proneness * 5) / 20.5")
# match-only, the user's rule from the ST and DM: no Professionalism, Determination, Leadership, Ambition, Natural Fitness,
# Temperament, Adaptability, Sportsmanship, Loyalty, Versatility or injury penalty (those absent here are skipped)
DROPPED = ("determination * 5.17 + ", "professionalism * 1.84 + ", "leadership * 1 + ", "ambition * 0.8 + ",
           "natural_fitness * 0.5 + ", "loyalty * 0.2 + ", " + temperament * 0.1", " - injury_proneness * 5")
PL31M = PL31
for term_ in DROPPED:
    assert PL31M.count(term_) == 1, term_
    PL31M = PL31M.replace(term_, "")
PL31_CODE, PL31M_CODE = compile(PL31, "pl31", "eval"), compile(PL31M, "pl31m", "eval")

FM27_GK = {"agility": 100, "reflexes": 91, "aerial_reach": 30, "acceleration": 21, "concentration": 18, "handling": 11,
           "consistency": 10, "anticipation": 9, "command_of_area": 9, "important_matches": 8, "pressure": 8,
           "professionalism": 6, "sportsmanship": 3}
CURVES = {k: af.FM27[k][1] if k in af.FM27 else dm.LINE for k in FM27_GK}
SCALED = ("key", "pl31", "pl31m", "fm27")


def load_weights(name="weights.csv"):
    with (FOLDER / name).open(encoding="utf-8", newline="") as f:
        return {r["attribute"]: float(r["weight"]) for r in csv.DictReader(f)}


WEIGHTS, WEIGHTS_V3 = load_weights(), load_weights("weights-v3.csv")
FITTED = ("gk_v1", "v3")  # already in xG for - goals against


def inputs(fields, prefix=""):
    q = af.forum_inputs(fields, prefix)
    q["weak_foot"] = min(q["left_foot"], q["right_foot"])
    return q


def raw_scores(q):
    """{formula: raw score}; gk_v1 and v3 are in xG for - goals against per match vs an all-10 keeper."""
    return {
        "gk_v1": sum(w * (q[a] - 10) for a, w in WEIGHTS.items()),
        "v3": sum(w * (q[a] - 10) for a, w in WEIGHTS_V3.items()),
        "key": sum(q[a] for a in KEY) + 0.5 * sum(q[a] for a in PREFERABLE),
        "pl31": eval(PL31_CODE, {}, dict(q)),
        "pl31m": eval(PL31M_CODE, {}, dict(q)),
        "fm27": sum(w * CURVES[k](q[k]) for k, w in FM27_GK.items()),
    }


def outcome(row):
    return float(row["xg_for"]) - float(row["goals_against"])


def fixture_of(opponent):
    return af.load(FOLDER / opponent / "fixture.json")


def profile_scales():
    """{formula: (goals per match per raw point, se)}: the profile outcome (as `fit`) on the formula's score."""
    base = inputs(fixture_of(OPPONENTS[0])["fields"], f"home.player[{SLOT}].")
    rows, y = [], []
    for o in OPPONENTS:
        for r in af.rows_of(FOLDER / o / "profiles.csv"):
            ratings = {a: v * 5 for a, v in base.items() if a in rw.GK_VARIED or a.endswith("_foot")}
            rw.apply_profile(ratings, {a: int(r[a]) for a in rw.GK_VARIED})
            q = {**base, **{a: v / 5 for a, v in ratings.items()}}
            q["weak_foot"] = min(q["left_foot"], q["right_foot"])
            rows.append((o, raw_scores(q)))
            y.append(outcome(r))
    scales = {}
    for f in SCALED:
        b, se, _ = rw.solve_ols([[float(o == p) for p in OPPONENTS] + [s[f]] for o, s in rows], y)
        scales[f] = (b[-1], se[-1])
    return scales


def player_file(uid):
    return REAL / "players" / f"{uid}.json"


def describe(q, fields):
    ca = next(x["u16"] for x in fields if x.get("name", "").endswith("current_ability"))
    return {"ca": ca, "pos_gk": round(q["pos_gk"] * 5),  # stored 1-20, not five per point
            "agility": q["agility"], "reflexes": q["reflexes"], "acceleration": q["acceleration"],
            "aerial_reach": q["aerial_reach"], "handling": q["handling"]}


def baseline_scores():
    fields = fixture_of(OPPONENTS[0])["fields"]
    prefix = f"home.player[{SLOT}]."
    q = inputs(fields, prefix)
    return raw_scores(q), describe(q, [x for x in fields if x.get("name", "").startswith(prefix)])


def gains_of(s, base, scales):
    return {**{f: s[f] - base[f] for f in FITTED}, **{f: scales[f][0] * (s[f] - base[f]) for f in SCALED}}


def candidates(_args):
    scales = profile_scales()
    print("scale per raw point (±95%): " + ", ".join(f"{f} {s:.5f} ± {1.96 * e:.5f}" for f, (s, e) in scales.items()))
    base, info = baseline_scores()
    print(f"{BASELINE_NAME}: {info}")
    rows = []
    for path in sorted((REAL / "candidates").glob("*.json")):
        data = af.load(path)
        q = inputs(data["fields"])
        rows.append((path.stem, data.get("source", ""), describe(q, data["fields"]), gains_of(raw_scores(q), base, scales)))
    print(f"{'uid':>11} {'name':<26} {'CA':>3} {'GK':>3} {'agi':>4} {'ref':>4} {'acc':>4} {'aer':>4} {'han':>4}  "
          + " ".join(f"{f:>6}" for f in (*FITTED, *SCALED)))
    for uid, name, d, g in sorted(rows, key=lambda r: -r[3]["gk_v1"]):
        print(f"{uid:>11} {name[:26]:<26} {d['ca']:>3} {d['pos_gk']:>3} {d['agility']:>4.1f} {d['reflexes']:>4.1f} "
              f"{d['acceleration']:>4.1f} {d['aerial_reach']:>4.1f} {d['handling']:>4.1f}  " + " ".join(f"{g[f]:+6.3f}" for f in (*FITTED, *SCALED)))


def predict(_args):
    path = REAL / "predictions.csv"
    if path.is_file():
        raise SystemExit(f"{path} exists; predictions are never rewritten")
    if not PLAYERS:
        raise SystemExit("fill in PLAYERS first")
    (REAL / "players").mkdir(parents=True, exist_ok=True)
    (REAL / "weights-used.csv").write_bytes((FOLDER / "weights.csv").read_bytes())
    (REAL / "weights-v3-used.csv").write_bytes((FOLDER / "weights-v3.csv").read_bytes())
    scales = profile_scales()
    base, info = baseline_scores()
    for uid, name in PLAYERS.items():
        target = player_file(uid)
        if not target.is_file():
            target.write_bytes((REAL / "candidates" / f"{uid}.json").read_bytes())
        data = af.load(target)
        q = inputs(data["fields"])
        s, d = raw_scores(q), describe(q, data["fields"])
        af.append(path, {"uid": uid, "player": name, **d, **{f: round(g, 4) for f, g in gains_of(s, base, scales).items()},
                         "ca_gain": d["ca"] - info["ca"], **{f"raw_{f}": round(v, 4) for f, v in s.items()}})
    print(f"predictions saved to {path}; scale per raw point: " + ", ".join(f"{f} {s:.5f}" for f, (s, _) in scales.items()))


def make_fixture(fm24ctl, opponent, uid):
    """The opponent's fixture with the keeper in SLOT at the incumbent's condition, sharpness and fatigue, and morale 18."""
    output = REAL / f"{opponent}-{uid}.json"
    if output.is_file():
        return output
    base = FOLDER / opponent / "fixture.json"
    if uid is None:
        fixture = af.load(base)
    else:
        levels = {x["name"]: x["u16"] for x in af.load(base)["fields"] if x.get("name") in {f"home.player[{SLOT}].{n}" for n in LEVELS}}
        player = af.load(player_file(uid))
        for x in player["fields"]:
            if x.get("name") in LEVELS:
                x["u16"] = levels[f"home.player[{SLOT}].{x['name']}"]
        levelled = REAL / "levelled.json"
        af.save(player, levelled)
        rw.fm24ctl_run(fm24ctl, "inject-player", base, f"home.player[{SLOT}]", levelled, output)
        levelled.unlink()
        fixture = af.load(output)
    next(x for x in fixture["fields"] if x.get("name") == f"home.player[{SLOT}].morale")["u8"] = 18
    af.save(fixture, output)
    return output


def replay_profile():
    """Replays design profile 0 against Arsenal and stops unless it repeats the stored row exactly."""
    fm24ctl = rw.find_fm24ctl()
    stored = next(r for r in af.rows_of(FOLDER / "Arsenal" / "profiles.csv") if r["profile"] == "0")
    fixture = fixture_of("Arsenal")
    rw.apply_profile(rw.ratings_of(fixture, SLOT), rw.profile(0, role="gk"))
    variant = REAL / "replay.json"
    af.save(fixture, variant)
    row = rw.play(fm24ctl, variant, stored["seeds"], rw.seed_count(stored["seeds"]), rw.uid_of(fixture, SLOT), "--keep-build",
                  stats=rw.GK_STATS)
    variant.unlink()
    changed = {k: (stored[k], str(v)) for k, v in row.items() if stored[k] != str(v)}
    if changed:
        raise SystemExit(f"Arsenal profile 0: the replay differs from `design` (before, now): {changed}")
    print("Arsenal profile 0: replay identical", flush=True)


def set_rows():
    """The matches of this set; for --set new, with the incumbent's from real/ (the same seeds and fixtures)."""
    rows = af.rows_of(REAL / "matches.csv")
    if REAL.name == "new":
        rows += [r for name in ("matches.csv", "swap.csv") for r in af.rows_of(FOLDER / "real" / name) if r["uid"] == "0"]
    return rows


def play(args):
    if not PLAYERS:
        raise SystemExit("fill in PLAYERS first")
    if not (REAL / "predictions.csv").is_file():
        raise SystemExit("run predict first: predictions are saved before any match is played")
    replay_profile()
    fm24ctl = rw.find_fm24ctl()
    table = REAL / "matches.csv"
    done = {(r["opponent"], r["uid"], int(r["batch"])) for r in set_rows()}
    variant = REAL / "variant.json"
    for batch, opponent, uid in itertools.product(range(args.batches), OPPONENTS, (None, *PLAYERS)):
        key = str(uid or 0)
        if (opponent, key, batch) in done:
            continue
        variant.write_bytes(make_fixture(fm24ctl, opponent, uid).read_bytes())
        first = 2001 + batch * BATCH
        me = uid or rw.uid_of(fixture_of(opponent), SLOT)
        row = rw.play(fm24ctl, variant, f"{first}-{first + BATCH - 1}", BATCH, me, "--keep-build", stats=rw.GK_STATS)
        af.append(table, {"opponent": opponent, "uid": key, "batch": batch, **row})
        print(f"batch {batch} {opponent} {PLAYERS.get(uid, BASELINE_NAME)}: {outcome(row):+.3f}", flush=True)
    variant.unlink(missing_ok=True)


def mean_se(rows, uid):
    """Mean and standard error over the batches, the opponents weighing the same."""
    groups = [[outcome(r) for r in rows if (r["opponent"], r["uid"]) == (o, uid)] for o in OPPONENTS]
    return (statistics.mean(map(statistics.mean, groups)),
            math.sqrt(sum(statistics.variance(g) / len(g) for g in groups)) / len(groups))


def report(_args):
    rows = set_rows()
    predicted = {r["uid"]: r for r in af.rows_of(REAL / "predictions.csv")}
    base, base_se = mean_se(rows, "0")
    gains, errors = {}, {}
    for uid in predicted:
        mean, se = mean_se(rows, uid)
        gains[uid], errors[uid] = mean - base, math.hypot(se, base_se)
    models = [m for m in (*FITTED, *SCALED, "ca_gain") if m in next(iter(predicted.values()))]  # real/ was saved before v3
    print(f"{len({r['batch'] for r in rows if r['uid'] != '0'})} batches of {BATCH} per opponent; gain over the {BASELINE_NAME} per match ±95%, "
          f"then each prediction (miss); CA: gain in CA")
    for uid in sorted(gains, key=lambda u: -gains[u]):
        p = predicted[uid]
        print(f"  {p['player']:<20} {gains[uid]:+.3f} ± {1.96 * errors[uid]:.3f}  "
              + "  ".join(f"{float(p[m]):+.3f} ({gains[uid] - float(p[m]):+.3f})" for m in models[:-1]) + f"  CA {int(p['ca_gain']):+d}")
    print("order: rank correlation, pairs measured >0.10 apart in the right order; size: mean miss, RMS miss (direct), RMS on a line fitted to these players")
    for m in models:
        pred = {u: float(predicted[u][m]) for u in gains}
        right, total = dm.ordered(gains, pred)
        line = statistics.linear_regression([pred[u] for u in gains], [gains[u] for u in gains])
        on_line = math.sqrt(statistics.mean((gains[u] - line.intercept - line.slope * pred[u]) ** 2 for u in gains))
        size = "" if m == "ca_gain" else (f"  mean {statistics.mean(gains[u] - pred[u] for u in gains):+.3f}"
                                          f"  RMS {math.sqrt(statistics.mean((gains[u] - pred[u]) ** 2 for u in gains)):.3f}")
        print(f"  {m:<8} rank r {statistics.correlation([pred[u] for u in gains], [gains[u] for u in gains], method='ranked'):+.2f}"
              f"  pairs {right}/{total}{size}  line RMS {on_line:.3f}")


COPIED = [a for a in rw.GK_VARIED if a != "weak_foot"] + ["left_foot", "right_foot"]
KOBEL = 98040383
PARTS = {  # name: (ratings, other fields) he gets from the other keeper
    "36": (COPIED, []),
    "IM": (["important_matches"], []),
    "body": ([], af.GROUPS["body"][0]),
    "status": ([], af.GROUPS["status"][0]),
}
SWAPS = {f"{uid or 0}{part and '+' + part}": (uid, part) for part in ("", *PARTS) for uid in (None, KOBEL)}


def swapped(fm24ctl, opponent, version):
    uid, part = SWAPS[version]
    fixture = af.load(make_fixture(fm24ctl, opponent, uid))
    if part:
        other = af.load(make_fixture(fm24ctl, opponent, KOBEL if uid is None else None))
        ratings, names = PARTS[part]
        theirs = rw.ratings_of(other, SLOT)
        rw.ratings_of(fixture, SLOT).update({a: theirs[a] for a in ratings})
        source, target = ({x["name"]: x for x in f["fields"] if "name" in x} for f in (other, fixture))
        for name in names:
            name = f"home.player[{SLOT}].{name}"
            target[name].update(source[name])
    return fixture


def effects(cells):
    """{part: (effect, se)} from {version: (mean, se)}: each part's effect is the mean of adding it to the incumbent
    and taking it from Kobel; "together" is what the 36 and the rest gain only in combination."""
    i, k = "0", str(KOBEL)

    def contrast(scale, *signs):
        return scale * sum(s * cells[v][0] for s, v in signs), scale * math.hypot(*(cells[v][1] for _, v in signs))

    return {**{p: contrast(0.5, (1, f"{i}+{p}"), (-1, i), (1, k), (-1, f"{k}+{p}")) for p in PARTS},
            "all but the 36": contrast(0.5, (1, k + "+36"), (-1, i), (1, k), (-1, i + "+36")),
            "together": contrast(1, (1, k), (1, i), (-1, i + "+36"), (-1, k + "+36"))}


def swap(args):
    table = REAL / "swap.csv"
    earlier = [r for r in af.rows_of(REAL / "matches.csv") if r["uid"] in SWAPS]
    if args.batches:
        replay_profile()
        fm24ctl = rw.find_fm24ctl()
        done = {(r["opponent"], r["uid"], int(r["batch"])) for r in (*earlier, *af.rows_of(table))}
        variant = REAL / "swap-variant.json"
        for batch, opponent, version in itertools.product(range(args.batches), OPPONENTS, SWAPS):
            if (opponent, version, batch) in done:
                continue
            fixture = swapped(fm24ctl, opponent, version)
            af.save(fixture, variant)
            first = 2001 + batch * BATCH
            row = rw.play(fm24ctl, variant, f"{first}-{first + BATCH - 1}", BATCH, rw.uid_of(fixture, SLOT), "--keep-build",
                          stats=rw.GK_STATS)
            af.append(table, {"opponent": opponent, "uid": version, "batch": batch, **row})
            print(f"batch {batch} {opponent} {version}: {outcome(row):+.3f}", flush=True)
        variant.unlink(missing_ok=True)
    rows = earlier + af.rows_of(table)
    cells = {v: mean_se(rows, v) for v in SWAPS}
    print("gain over the incumbent per match ±95% (0: incumbent; +part: with the other's)")
    for v, (mean, se) in cells.items():
        if v != "0":
            print(f"  {v:<12} {mean - cells['0'][0]:+.3f} ± {1.96 * math.hypot(se, cells['0'][1]):.3f}")
    predicted = next(r for r in af.rows_of(REAL / "predictions.csv") if r["uid"] == str(KOBEL))["gk_v1"]
    print(f"effect of each part ±95% (gk_v1 predicts {float(predicted):+.3f} for the 36)")
    for name, (effect, se) in effects(cells).items():
        print(f"  {name:<18} {effect:+.3f} ± {1.96 * se:.3f}")


def self_test():
    k = str(KOBEL)  # 36 worth 0.4, the rest 0.1, of which Important Matches 0.04
    e = effects({v: (m, 0.1) for v, m in {"0": 0.0, k: 0.5, "0+36": 0.4, k + "+36": 0.1, "0+IM": 0.04, k + "+IM": 0.46,
                                              "0+body": 0.1, k + "+body": 0.4, "0+status": 0.0, k + "+status": 0.5}.items()})
    assert [round(v, 9) for v, _ in e.values()] == [0.4, 0.04, 0.1, 0.0, 0.1, 0.0] and abs(e["together"][1] - 0.2) < 1e-9
    ten = {a: 10.0 for a in (*rw.GK_VARIED, *FM27_GK, *KEY, *PREFERABLE, "professionalism", "ambition", "leadership", "temperament",
                             "loyalty", "off_the_ball", "important_matches", "injury_proneness", "pressure", "sportsmanship")}
    s = raw_scores(ten)
    assert abs(s["gk_v1"]) < 1e-12
    assert s["key"] == 10 * (len(KEY) + 0.5 * len(PREFERABLE))
    assert set(WEIGHTS) == set(rw.GK_VARIED)
    # the edit removes exactly the personality terms: 10 * (5.17 + 1.84 + 1 + 0.8 + 0.5 + 0.2 + 0.1 - 5) / 20.5
    assert abs(s["pl31"] - s["pl31m"] - 10 * 4.61 / 20.5) < 1e-9


def main():
    global REAL, PLAYERS
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--set", choices=("real", "new"), default="real", help="the first 12 keepers, or NEW_PLAYERS (not for swap)")
    sub = parser.add_subparsers(dest="mode", required=True)
    sub.add_parser("candidates")
    sub.add_parser("predict")
    sub.add_parser("play").add_argument("--batches", type=int, default=12, help="per player and opponent, 100 matches each")
    sub.add_parser("report")
    sub.add_parser("swap").add_argument("--batches", type=int, default=24, help="per version and opponent, 100 matches each")
    args = parser.parse_args()
    if args.set == "new":
        if args.mode == "swap":
            parser.error("swap works on --set real only")
        REAL, PLAYERS = FOLDER / "new", NEW_PLAYERS
    self_test()
    {"candidates": candidates, "predict": predict, "play": play, "report": report, "swap": swap}[args.mode](args)


if __name__ == "__main__":
    sys.exit(main())
