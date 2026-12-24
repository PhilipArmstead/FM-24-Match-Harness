"""Play real Defensive Midfielders, unmodified, in the left DM slot and compare them with the formulas.

Run from bin/ with the main save loaded and FM24 idle, after role_weights.py `design --slot 2 7
... --label dm-support/<opponent>` has made the fixtures:

    python -I ../tools/experiments/dm_players.py candidates
    python -I ../tools/experiments/dm_players.py predict
    python -I ../tools/experiments/dm_players.py play --batches 12
    python -I ../tools/experiments/dm_players.py report

candidates: scores every `get-player` file in results/role_weights/dm-support/real/candidates
(offline), to choose PLAYERS.

predict: saves every formula's prediction for PLAYERS to real/predictions.csv, never rewritten:
- dm_v1: the fitted weights (dm-support/weights.csv, copied to real/weights-used.csv);
- key: FM24's own Defensive Midfielder (support) lists, key attributes 1 and preferable ½
  (the game's 100/50, sub_1419D07B0);
- pl31: the PL 3.1 DM formula; fm27: the FM27 DM weights, on the FM27 ST curves where one exists;
- ca: Current Ability (no scale: judged on order and on a line only).
Each gain is over Tinubu, the left DM. dm_v1 is on its own scale; key, pl31 and fm27 get theirs
from the random profiles (the profile outcome against both slots' summed scores).

play: first replays design profile 0 against Woking and stops on any difference. Then plays
Tinubu and each player in home.player[2] (inject-player, so the slot keeps its familiarity),
everyone at Tinubu's condition, sharpness and fatigue and at morale 18, Trueman unchanged in
home.player[7], against each opponent, in batches of 100 seeds from 2001 (the profiles used 1-20).
Batches are interleaved, so an interrupted run stays balanced; it resumes where it stopped.

report: each player's measured gain over Tinubu (team xG difference + his own goals - xG, the
opponents weighing the same) against every formula, judged on order first (rank correlation,
share of pairs measured more than 0.10 apart in the right order), then on size.
"""

import argparse
import csv
import itertools
import json
import math
import statistics
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import af_strikers as af
import role_weights as rw

FOLDER = rw.RESULTS / "dm-support"
REAL = FOLDER / "real"
OPPONENTS = ("Woking", "Walsall", "Arsenal")
SLOT, OTHER = 2, 7  # OTHER None: the role has one slot
SIDE = "home"  # the human's side
BATCH = 100
LEVELS = ("condition", "sharpness[0]", "sharpness[1]", "fatigue")
BASELINE_NAME = "Tinubu"
# chosen from `candidates` (2026-12-17) to spread the predictions and set the formulas against each other
PLAYERS = {
    49056243: "Camavinga", 86078360: "Caicedo",                              # elite, quick
    67217524: "Rodri", 78084541: "Ugarte",                                   # elite, defensive
    19061518: "Casemiro", 24016529: "Brozović", 28005568: "Henderson",      # slow, strong defenders
    91207274: "Onana", 37071197: "Gravenberch", 28066821: "Rothwell",       # quick, weaker defenders
    28000909: "Matty James", 28070576: "Josh Sheehan",                       # lower level
}

# FM24's Defensive Midfielder (support) lists (sub_1419D07B0, support duty path)
KEY = ("tackling", "anticipation", "positioning", "teamwork", "concentration")
PREFERABLE = ("marking", "passing", "decisions", "work_rate", "strength", "stamina", "aggression", "composure", "first_touch")

PL31 = ("((((pace ^ 0.9) * 1.3) * 53.64) + (((acceleration ^ 0.89) * 1.3) * 55.70) + ((pace * acceleration) * 0.417) + "
        "(((jumping_reach ^ 1.4) / 2.7) * 15.42) + ((pace * jumping_reach) * 0.115) + (((work_rate ^ 0.84) * 1.3) * 36.36) + "
        "(((finishing ^ 1.9) / 10) * 9.90) + (((balance ^ 0.9) * 1.3) * 11.84) + (((anticipation ^ 0.9) * 1.3) * 21.72) + "
        "(((professionalism ^ 0.9) * 1.3) * 22.28) + (((dribbling ^ 0.9) * 1.3) * 22.01) + (((agility ^ 0.9) * 1.3) * 19.99) + "
        "((consistency - (pace / 4)) * 19.82) + concentration * 21.53 + (((determination ^ 0.9) * 1.3) * 17.72) + "
        "(((composure ^ 0.9) * 1.3) * 16.30) + (((stamina ^ 0.87) * 1.3) * 15.73) + (((ambition ^ 0.9) * 1.3) * 11.08) + "
        "((((heading * jumping_reach) / heading) * 1.2) * 10.03) + ((important_matches + (pace / 4)) * 10.00) + "
        "(((passing ^ 1.9) / 10) * 20.7) + (((leadership ^ 2) / 10) * 12.65) + (((temperament ^ 0.87) * 1.3) * 6.99) + "
        "((vision * 17.38) / passing) + (((first_touch ^ 0.9) * 1.3) * 6.74) + (((pressure ^ 0.87) * 1.3) * 6.4) + "
        "((strength + (jumping_reach / 10)) * 6.50) + (((long_shots ^ 1.9) / 10) * 6.00) + (((aggression ^ 0.84) * 1.3) * 7.05) + "
        "(((crossing ^ 1.9) / 10) * 2.65) + (((adaptability ^ 0.9) * 1.3) * 4.67) + left_foot * 4.17 + "
        "(((sportsmanship ^ 0.87) * 1.3) * 3.79) + (((positioning ^ 0.9) * 1.3) * 3.62) + teamwork * 2.92 + right_foot * 2.81 + "
        "loyalty * 2.72 + (((free_kicks ^ 1.9) / 10) * 2.32) + (((technique ^ 1.9) / 10) * 1.82) + (((tackling ^ 1.9) / 10) * 0.75) + "
        "bravery * 0.58 + versatility * 0.55 + (((corners ^ 1.9) / 10) * 0.49) - marking * 1.82 - off_the_ball * 2.88 - "
        "(dirtiness * 3.99 * ((aggression - sportsmanship)/20)) - ((decisions - (passing / 4)) * 7.63) - "
        "(((long_throws ^ 0.86) * 1.3) * 9.18) - (((injury_proneness ^ 1.4) / 2.7) * (60 - natural_fitness))) / 83")
PL31_CODE = compile(PL31.replace("^", "**"), "pl31", "eval")
# the user's match-only edit, as for the AF (2026-12-17, after predict, so not in predictions.csv): no Professionalism,
# Determination, Leadership, Ambition, Temperament, Adaptability, Sportsmanship, Loyalty, Versatility or injury
# penalty (its Natural Fitness with it), and (aggression - 10) for (aggression - sportsmanship)
DROPPED = ("(((professionalism ^ 0.9) * 1.3) * 22.28) + ", "(((determination ^ 0.9) * 1.3) * 17.72) + ",
           "(((ambition ^ 0.9) * 1.3) * 11.08) + ", "(((leadership ^ 2) / 10) * 12.65) + ", "(((temperament ^ 0.87) * 1.3) * 6.99) + ",
           "(((adaptability ^ 0.9) * 1.3) * 4.67) + ", "(((sportsmanship ^ 0.87) * 1.3) * 3.79) + ", "loyalty * 2.72 + ",
           "versatility * 0.55 + ", " - (((injury_proneness ^ 1.4) / 2.7) * (60 - natural_fitness))")
PL31M = PL31.replace("(aggression - sportsmanship)", "(aggression - 10)")
for term_ in DROPPED:
    assert PL31M.count(term_) == 1, term_
    PL31M = PL31M.replace(term_, "")
PL31M_CODE = compile(PL31M.replace("^", "**"), "pl31m", "eval")

# FM27 DM weights on the FM27 ST curves (af_strikers.FM27); a straight line where the ST formula has none
LINE = af.curve({1: 0, 20: 100})
FM27_DM = {"acceleration": 100, "pace": 64, "stamina": 49, "jumping_reach": 38, "strength": 33, "agility": 24,
           "anticipation": 24, "concentration": 20, "dribbling": 20, "balance": 18, "consistency": 12, "work_rate": 12,
           "pressure": 11, "vision": 10, "professionalism": 8, "weak": 6, "sportsmanship": 5}
FM27_SYNERGY = 11.5


def inputs(fields, prefix=""):
    """Shown values by name (personality included), as the forum formulas take them."""
    q = af.forum_inputs(fields, prefix)
    q["weak"] = min(q["left_foot"], q["right_foot"])
    return q


def raw_scores(q):
    """{formula: raw score} of one player's inputs; dm_v1 is in goals per match vs an all-10 player."""
    shown = {**{a: q[a] for a in rw.VARIED if a != "weak_foot"}, "weak_foot": q["weak"]}
    curves = {k: af.FM27[k][1] if k in af.FM27 else LINE for k in FM27_DM}
    return {
        "dm_v1": sum(w * rw.term(shown, t) for t, w in WEIGHTS.items()),
        "key": sum(q[a] for a in KEY) + 0.5 * sum(q[a] for a in PREFERABLE),
        "pl31": eval(PL31_CODE, {}, dict(q)),
        "pl31m": eval(PL31M_CODE, {}, dict(q)),
        "fm27": sum(w * curves[k](q[k]) for k, w in FM27_DM.items()) + FM27_SYNERGY * curves["pace"](q["pace"]) * curves["acceleration"](q["acceleration"]),
    }


def load_weights():
    with (FOLDER / "weights.csv").open(encoding="utf-8", newline="") as f:
        return {r["attribute"]: float(r["weight"]) for r in csv.DictReader(f)}


WEIGHTS = load_weights()
FITTED = ("dm_v1",)  # already in goals per match; bpd_players.py replaces these and the other constants
SCALED = ("key", "pl31", "fm27")
POSTHOC = ("pl31m",)  # scored in `report` from the player files, after the predictions were saved


def fixture_of(opponent):
    return af.load(FOLDER / opponent / "fixture.json")


def profile_scales():
    """{formula: goals per match per raw point}: the profile outcome (as `fit`) on both slots' summed score."""
    fixture = fixture_of(OPPONENTS[0])
    prefixes = [f"{SIDE}.player[{s}]." for s in (SLOT, OTHER) if s is not None]
    base = [inputs(fixture["fields"], p) for p in prefixes]
    rows, y = [], []
    for o in OPPONENTS:
        for r in af.rows_of(FOLDER / o / "profiles.csv"):
            total = dict.fromkeys((*SCALED, *POSTHOC), 0.0)
            for k, p in enumerate(rw.slot_prefixes(r)):
                ratings = {**{a: v * 5 for a, v in base[k].items() if a in rw.VARIED or a.endswith("_foot")}}
                rw.apply_profile(ratings, {a: int(r[p + a]) for a in rw.VARIED})
                q = {**base[k], **{a: v / 5 for a, v in ratings.items()}}
                q["weak"] = min(q["left_foot"], q["right_foot"])
                s = raw_scores(q)
                for f in total:
                    total[f] += s[f]
            rows.append((o, total))
            y.append(float(r["xg_for"]) - float(r["xg_against"]) + sum(float(r[p + "goals"]) - float(r[p + "xg"]) for p in rw.slot_prefixes(r)))
    scales = {}
    for f in (*SCALED, *POSTHOC):
        b, se, _ = rw.solve_ols([[float(o == p) for p in OPPONENTS] + [t[f]] for o, t in rows], y)
        scales[f] = (b[-1], se[-1])
    return scales


def player_file(uid):
    return REAL / "players" / f"{uid}.json"


def describe(q, fields):
    ca = next(x["u16"] for x in fields if x.get("name", "").endswith("current_ability"))
    return {"ca": ca, "pos_dm": round(q["pos_dm"] * 5),  # stored 1-20, not five per point
            "pace": q["pace"], "acceleration": q["acceleration"], "jumping_reach": q["jumping_reach"], "defending": round(sum(q[a] for a in KEY) / len(KEY), 1)}


def baseline_scores():
    fields = fixture_of(OPPONENTS[0])["fields"]
    q = inputs(fields, f"{SIDE}.player[{SLOT}].")
    return raw_scores(q), describe(q, [x for x in fields if x.get("name", "").startswith(f"{SIDE}.player[{SLOT}].")])


def candidates(_args):
    scales = profile_scales()
    print("scale per raw point (±95%): " + ", ".join(f"{f} {s:.5f} ± {1.96 * e:.5f}" for f, (s, e) in scales.items()))
    base, info = baseline_scores()
    print(f"{BASELINE_NAME}: {info}")
    rows = []
    for path in sorted((REAL / "candidates").glob("*.json")):
        data = af.load(path)
        q = inputs(data["fields"])
        s = raw_scores(q)
        gains = {**{f: s[f] - base[f] for f in FITTED}, **{f: scales[f][0] * (s[f] - base[f]) for f in SCALED}}
        rows.append((path.stem, data.get("source", ""), describe(q, data["fields"]), gains))
    print(f"{'uid':>11} {'name':<26} {'CA':>3} {'DM':>3} {'pac':>4} {'acc':>4} {'jum':>4} {'def':>5}  {'dm_v1':>6} {'key':>6} {'pl31':>6} {'fm27':>6}")
    for uid, name, d, g in sorted(rows, key=lambda r: -r[3][FITTED[0]]):
        print(f"{uid:>11} {name[:26]:<26} {d['ca']:>3} {d['pos_dm']:>3} {d['pace']:>4.1f} {d['acceleration']:>4.1f} {d['jumping_reach']:>4.1f} {d['defending']:>5}  "
              + " ".join(f"{g[f]:+6.3f}" for f in (*FITTED, *SCALED)))


def predict(_args):
    path = REAL / "predictions.csv"
    if path.is_file():
        raise SystemExit(f"{path} exists; predictions are never rewritten")
    if not PLAYERS:
        raise SystemExit("fill in PLAYERS first")
    (REAL / "players").mkdir(parents=True, exist_ok=True)
    (REAL / "weights-used.csv").write_bytes((FOLDER / "weights.csv").read_bytes())
    scales = profile_scales()
    base, info = baseline_scores()
    for uid, name in PLAYERS.items():
        target = player_file(uid)
        if not target.is_file():
            target.write_bytes((REAL / "candidates" / f"{uid}.json").read_bytes())
        data = af.load(target)
        q = inputs(data["fields"])
        s = raw_scores(q)
        af.append(path, {"uid": uid, "player": name, **describe(q, data["fields"]),
                         **{f: round(s[f] - base[f], 4) for f in FITTED},
                         **{f: round(scales[f][0] * (s[f] - base[f]), 4) for f in SCALED},
                         "ca_gain": describe(q, data["fields"])["ca"] - info["ca"],
                         **{f"raw_{f}": round(s[f], 4) for f in s}})
    print(f"predictions saved to {path}; scale per raw point: " + ", ".join(f"{f} {s:.5f}" for f, (s, _) in scales.items()))


def make_fixture(fm24ctl, opponent, uid):
    """The opponent's fixture with the player in SLOT at Tinubu's condition, sharpness and fatigue, and morale 18."""
    output = REAL / f"{opponent}-{uid}.json"
    if output.is_file():
        return output
    base = FOLDER / opponent / "fixture.json"
    if uid is None:
        fixture = af.load(base)
    else:
        levels = {x["name"]: x["u16"] for x in af.load(base)["fields"] if x.get("name") in {f"{SIDE}.player[{SLOT}].{n}" for n in LEVELS}}
        player = af.load(player_file(uid))
        for x in player["fields"]:
            if x.get("name") in LEVELS:
                x["u16"] = levels[f"{SIDE}.player[{SLOT}].{x['name']}"]
        levelled = REAL / "levelled.json"
        af.save(player, levelled)
        rw.fm24ctl_run(fm24ctl, "inject-player", base, f"{SIDE}.player[{SLOT}]", levelled, output)
        levelled.unlink()
        fixture = af.load(output)
    next(x for x in fixture["fields"] if x.get("name") == f"{SIDE}.player[{SLOT}].morale")["u8"] = 18
    af.save(fixture, output)
    return output


def replay_profile():
    """Replays design profile 0 against the first opponent and stops unless it repeats the stored row exactly."""
    fm24ctl = rw.find_fm24ctl()
    stored = next(r for r in af.rows_of(FOLDER / OPPONENTS[0] / "profiles.csv") if r["profile"] == "0")
    fixture = fixture_of(OPPONENTS[0])
    for k, slot in enumerate(s for s in (SLOT, OTHER) if s is not None):
        rw.apply_profile(rw.ratings_of(fixture, slot, SIDE), rw.profile(k))
    variant = REAL / "replay.json"
    af.save(fixture, variant)
    row = rw.play(fm24ctl, variant, stored["seeds"], rw.seed_count(stored["seeds"]), rw.uid_of(fixture, SLOT, SIDE), "--keep-build",
                  others={} if OTHER is None else {str(OTHER): rw.uid_of(fixture, OTHER, SIDE)}, side=SIDE)
    variant.unlink()
    changed = {k: (stored[k], str(v)) for k, v in row.items() if stored[k] != str(v)}
    if changed:
        raise SystemExit(f"{OPPONENTS[0]} profile 0: the replay differs from `design` (before, now): {changed}")
    print(f"{OPPONENTS[0]} profile 0: replay identical", flush=True)


def play(args):
    if not PLAYERS:
        raise SystemExit("fill in PLAYERS first")
    if not (REAL / "predictions.csv").is_file():
        raise SystemExit("run predict first: predictions are saved before any match is played")
    replay_profile()
    fm24ctl = rw.find_fm24ctl()
    table = REAL / "matches.csv"
    done = {(r["opponent"], r["uid"], int(r["batch"])) for r in af.rows_of(table)}
    variant = REAL / "variant.json"
    for batch, opponent, uid in itertools.product(range(args.batches), OPPONENTS, (None, *PLAYERS)):
        key = str(uid or 0)
        if (opponent, key, batch) in done:
            continue
        variant.write_bytes(make_fixture(fm24ctl, opponent, uid).read_bytes())
        first = 2001 + batch * BATCH
        me = uid or rw.uid_of(fixture_of(opponent), SLOT, SIDE)
        row = rw.play(fm24ctl, variant, f"{first}-{first + BATCH - 1}", BATCH, me, "--keep-build", side=SIDE)
        af.append(table, {"opponent": opponent, "uid": key, "batch": batch, **row})
        print(f"batch {batch} {opponent} {PLAYERS.get(uid, BASELINE_NAME)}: {af.outcome(row):+.3f}", flush=True)
    variant.unlink(missing_ok=True)


def mean_se(rows, uid):
    """Mean and standard error over the batches, the opponents weighing the same."""
    groups = [[af.outcome(r) for r in rows if (r["opponent"], r["uid"]) == (o, uid)] for o in OPPONENTS]
    return (statistics.mean(map(statistics.mean, groups)),
            math.sqrt(sum(statistics.variance(g) / len(g) for g in groups)) / len(groups))


def ordered(measured, predicted, gap=0.10):
    """(right, all) of the pairs measured more than `gap` apart."""
    pairs = [(a, b) for a, b in itertools.combinations(measured, 2) if abs(measured[a] - measured[b]) > gap]
    return sum((measured[a] - measured[b]) * (predicted[a] - predicted[b]) > 0 for a, b in pairs), len(pairs)


def report(_args):
    rows = af.rows_of(REAL / "matches.csv")
    predicted = {r["uid"]: r for r in af.rows_of(REAL / "predictions.csv")}
    scales, (start, _) = profile_scales(), baseline_scores()
    for uid, p in predicted.items():
        s = raw_scores(inputs(af.load(player_file(uid))["fields"]))
        p.update({f: scales[f][0] * (s[f] - start[f]) for f in POSTHOC})
    base, base_se = mean_se(rows, "0")
    gains, errors = {}, {}
    for uid in predicted:
        mean, se = mean_se(rows, uid)
        gains[uid], errors[uid] = mean - base, math.hypot(se, base_se)
    models = (*FITTED, *SCALED, *POSTHOC, "ca_gain")
    batches = len({r["batch"] for r in rows})
    print(f"{batches} batches of {BATCH} per opponent; gain over {BASELINE_NAME} per match ±95%, then each prediction (miss): "
          f"{', '.join(models[:-1])} ({', '.join(POSTHOC)} added after the matches); CA: gain in CA")
    for uid in sorted(gains, key=lambda u: -gains[u]):
        p = predicted[uid]
        print(f"  {p['player']:<20} {gains[uid]:+.3f} ± {1.96 * errors[uid]:.3f}  "
              + "  ".join(f"{float(p[m]):+.3f} ({gains[uid] - float(p[m]):+.3f})" for m in models[:-1]) + f"  CA {int(p['ca_gain']):+d}")
    print("order: rank correlation, pairs measured >0.10 apart in the right order; size: mean miss, RMS miss (direct), RMS on a line fitted to these players")
    for m in models:
        pred = {u: float(predicted[u][m]) for u in gains}
        right, total = ordered(gains, pred)
        line = statistics.linear_regression([pred[u] for u in gains], [gains[u] for u in gains])
        on_line = math.sqrt(statistics.mean((gains[u] - line.intercept - line.slope * pred[u]) ** 2 for u in gains))
        size = "" if m == "ca_gain" else (f"  mean {statistics.mean(gains[u] - pred[u] for u in gains):+.3f}"
                                          f"  RMS {math.sqrt(statistics.mean((gains[u] - pred[u]) ** 2 for u in gains)):.3f}")
        print(f"  {m:<8} rank r {statistics.correlation([pred[u] for u in gains], [gains[u] for u in gains], method='ranked'):+.2f}"
              f"  pairs {right}/{total}{size}  line RMS {on_line:.3f}")


def self_test():
    assert ordered({"a": 0.3, "b": 0.0, "c": 0.05}, {"a": 1, "b": 0, "c": -1}) == (2, 2)
    ten = {a: 10.0 for a in (*rw.VARIED, *FM27_DM, "professionalism", "ambition", "important_matches", "leadership",
                             "temperament", "pressure", "adaptability", "left_foot", "right_foot", "sportsmanship", "loyalty",
                             "free_kicks", "versatility", "corners", "long_throws", "injury_proneness")}
    assert abs(raw_scores(ten)["dm_v1"]) < 1e-12
    assert raw_scores(ten)["key"] == 10 * (len(KEY) + 0.5 * len(PREFERABLE))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)
    sub.add_parser("candidates")
    sub.add_parser("predict")
    sub.add_parser("play").add_argument("--batches", type=int, default=12, help="per player and opponent, 100 matches each")
    sub.add_parser("report")
    args = parser.parse_args()
    self_test()
    {"candidates": candidates, "predict": predict, "play": play, "report": report}[args.mode](args)


if __name__ == "__main__":
    sys.exit(main())
