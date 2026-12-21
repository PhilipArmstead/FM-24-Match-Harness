"""Build the Ball Playing Defender (defend) formulas and check them on real centre-backs.

Run from bin/ with the main save loaded and FM24 idle, after role_weights.py `design --slot 1 3
... --label bpd-defend/<opponent>` and `fit --label bpd-defend`:

    python -I ../tools/experiments/bpd_players.py weights
    python -I ../tools/experiments/bpd_players.py predict
    python -I ../tools/experiments/bpd_players.py play --batches 6
    python -I ../tools/experiments/bpd_players.py report

weights (offline): applies the recipe fixed before the full run and writes bpd-defend/weights-<name>.csv:
- fit: the plain fit (bpd-defend/weights.csv);
- blend: pulled towards the forum formulas (PL 3.1 match-only, FM27), the strength chosen by
  cross-validation, without negative Natural Fitness or Determination;
- positive: blend without any negative weight;
- side: blend plus or minus half the measured difference between the sides in Jumping Reach and Heading. Added after
  the full run: in this tactic only the right centre-back goes up for set pieces, which is where they pay him more.

predict, play and report are dm_players.py's, run once per side (bpd-defend/real/right and real/left): the player in
home.player[1] or [3], the other centre-back unchanged. report also gives the mean of the two sides, which is what
fit, blend and positive predict. The players are in bpd-defend/real/players.json ({uid: name}) and their `get-player`
files in bpd-defend/real/candidates.

--set new (before the mode) does the same in bpd-defend/new/ for 12 further players on the right side only, chosen so
that `side` disagrees with the others; the right centre-back's own matches are copied from real/ first. Use --batches 12.
"""

import argparse
import csv
import json
import math
import shutil
import statistics
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import af_strikers as af
import dm_players as dm
import role_weights as rw

FOLDER = rw.RESULTS / "bpd-defend"
NAME = "centre-back"  # fb_players.py replaces this and the other constants
SIDES = {"right": (1, 3), "left": (3, 1)}  # (the player's slot, the other centre-back's)
SET = "real"  # main() switches it, and SIDES, for --set new
FITTED = ("fit", "blend", "positive", "side")
SIDED = ("leap", "heading", "heading*leap")
PERSONALITY = ("natural_fitness", "determination")  # never negative (the user's rule)

# FM24's Ball Playing Defender (defend) lists (sub_1419CFE40)
KEY = ("heading", "marking", "passing", "tackling", "positioning", "strength", "jumping_reach", "composure")
PREFERABLE = ("vision", "anticipation", "decisions", "first_touch", "technique", "pace", "bravery", "aggression", "concentration")

# as the user gave it (2026-12-20)
PL31 = ("((((pace ^ 0.9) * 1.3) * 63.96) + (((acceleration ^ 0.89) * 1.3) * 84.59) + ((pace * acceleration) * 0.566) + "
        "(((jumping_reach ^ 1.4) / 2.7) * 75.40) + ((pace * jumping_reach) * 0.2323) + (((work_rate ^ 0.84) * 1.3) * 36.36) + "
        "(((finishing ^ 1.9) / 10) * 9.90) + (((balance ^ 0.9) * 1.3) * 47.35) + (((anticipation ^ 0.9) * 1.3) * 32.58) + "
        "(((professionalism ^ 0.9) * 1.3) * 22.28) + (((dribbling ^ 0.9) * 1.3) * 17.61) + (((agility ^ 0.9) * 1.3) * 19.99) + "
        "((consistency - (pace / 4)) * 19.82) + concentration * 32.30 + (((determination ^ 0.9) * 1.3) * 17.72) + "
        "(((composure ^ 0.9) * 1.3) * 16.30) + (((stamina ^ 0.87) * 1.3) * 15.73) + (((ambition ^ 0.9) * 1.3) * 11.08) + "
        "((((heading * jumping_reach) / heading) * 1.2) * 10.03) + ((important_matches + (pace / 4)) * 10.00) + "
        "(((passing ^ 1.9) / 10) * 12.42) + (((leadership ^ 2) / 10) * 16.45) + (((temperament ^ 0.87) * 1.3) * 6.99) + "
        "((vision * 10.42) / passing) + (((first_touch ^ 0.9) * 1.3) * 6.74) + (((pressure ^ 0.87) * 1.3) * 6.4) + "
        "((strength + (jumping_reach / 10)) * 7.50) + (((long_shots ^ 1.9) / 10) * 6.00) + (((aggression ^ 0.84) * 1.3) * 7.90) + "
        "(((crossing ^ 1.9) / 10) * 2.65) + (((adaptability ^ 0.9) * 1.3) * 4.67) + left_foot * 4.17 + "
        "(((sportsmanship ^ 0.87) * 1.3) * 3.79) + (((positioning ^ 0.9) * 1.3) * 3.62) + teamwork * 2.92 + right_foot * 2.81 + "
        "loyalty * 2.72 + (((free_kicks ^ 1.9) / 10) * 2.32) + (((technique ^ 1.9) / 10) * 1.82) + (((tackling ^ 1.9) / 10) * 0.75) + "
        "bravery * 0.58 + versatility * 0.55 + (((corners ^ 1.9) / 10) * 0.49) - marking * 1.82 - off_the_ball * 2.88 - "
        "(dirtiness * 7.45 * ((aggression - sportsmanship)/20)) - ((decisions - (passing / 4)) * 7.63) - "
        "(((long_throws ^ 0.86) * 1.3) * 9.18) - (((injury_proneness ^ 1.4) / 2.7) * (60 - natural_fitness))) / 104")
PL31M = PL31.replace("(aggression - sportsmanship)", "(aggression - 10)")
for term_ in (t.replace("12.65", "16.45") for t in dm.DROPPED):  # the match-only edit; only Leadership's number differs from the DM's
    assert PL31M.count(term_) == 1, term_
    PL31M = PL31M.replace(term_, "")

FM27 = {"jumping_reach": 100, "acceleration": 86, "pace": 62, "balance": 34, "stamina": 33, "anticipation": 30, "concentration": 20,
        "strength": 20, "consistency": 12, "work_rate": 12, "pressure": 11, "agility": 10, "professionalism": 8, "sportsmanship": 5, "weak": 4}
FM27_SYNERGY = 10.5
CURVES = {k: af.FM27[k][1] if k in af.FM27 else dm.LINE for k in FM27}
CODES = {name: compile(text.replace("^", "**"), name, "eval") for name, text in (("pl31", PL31), ("pl31m", PL31M))}


def raw_scores(q):
    """{formula: raw score}; the FITTED ones are in goals per match vs an all-10 player."""
    shown = {**{a: q[a] for a in rw.VARIED if a != "weak_foot"}, "weak_foot": q["weak"]}
    return {
        **{f: sum(w * rw.term(shown, t) for t, w in WEIGHTS[f"side-{side()}" if f == "side" else f].items()) for f in FITTED},
        "key": sum(q[a] for a in KEY) + 0.5 * sum(q[a] for a in PREFERABLE),
        **{name: eval(code, {}, dict(q)) for name, code in CODES.items()},
        "fm27": sum(w * CURVES[k](q[k]) for k, w in FM27.items()) + FM27_SYNERGY * CURVES["pace"](q["pace"]) * CURVES["acceleration"](q["acceleration"]),
        "fm27_line": sum(w * dm.LINE(q[k]) for k, w in FM27.items()) + FM27_SYNERGY * dm.LINE(q["pace"]) * dm.LINE(q["acceleration"]),
    }


def describe(q, fields):
    ca = next(x["u16"] for x in fields if x.get("name", "").endswith("current_ability"))
    return {"ca": ca, "pos_dc": round(q["pos_dc"] * 5),  # stored 1-20, not five per point
            "pace": q["pace"], "acceleration": q["acceleration"], "jumping_reach": q["jumping_reach"],
            "defending": round(statistics.mean(q[a] for a in KEY), 1)}


def read_weights(name):
    path = FOLDER / f"weights-{name}.csv"
    if not path.is_file():
        return {}
    with path.open(encoding="utf-8", newline="") as f:
        return {r["attribute"]: float(r["weight"]) for r in csv.DictReader(f)}


WEIGHTS = {}


def side():
    return next(s for s, (slot, _) in SIDES.items() if slot == dm.SLOT)


def configure(which="right"):
    """Points dm_players at this role and side. The opponents are the folders with profiles."""
    WEIGHTS.update({f: read_weights(f) for f in ("fit", "blend", "positive", "side-right", "side-left")})
    players = FOLDER / SET / "players.json"
    for name, value in {
        "FOLDER": FOLDER, "REAL": FOLDER / SET / which, "SLOT": SIDES[which][0], "OTHER": SIDES[which][1], "BASELINE_NAME": f"{which} {NAME}",
        "OPPONENTS": tuple(sorted(p.parent.name for p in FOLDER.glob("*/profiles.csv"))),
        "PLAYERS": {int(u): n for u, n in json.loads(players.read_text(encoding="utf-8")).items()} if players.is_file() else {},
        "KEY": KEY, "PREFERABLE": PREFERABLE, "FITTED": FITTED, "SCALED": ("key", "pl31", "pl31m", "fm27", "fm27_line"), "POSTHOC": (),
        "raw_scores": raw_scores, "describe": describe,
    }.items():
        assert hasattr(dm, name), name
        setattr(dm, name, value)


def weights(_args):
    sys.path.insert(0, str(rw.RESULTS))
    import random

    import blend_roles as br
    terms = list(rw.TERMS)
    fixture = dm.fixture_of(dm.OPPONENTS[0])["fields"]
    base = [dm.inputs(fixture, f"home.player[{s}].") for s in SIDES["right"]]
    groups, sided, outcomes = [], [], []
    for i, o in enumerate(dm.OPPONENTS):
        rows = []
        for r in af.rows_of(FOLDER / o / "profiles.csv"):
            x, f, contrast = [0.0] * len(terms), [0.0, 0.0], [0.0] * len(SIDED)
            for b, p, sign in zip(base, rw.slot_prefixes(r), (0.5, -0.5)):
                q = {a: float(r[p + a]) for a in rw.VARIED}
                s = raw_scores({**b, **q, "left_foot": q["weak_foot"], "right_foot": 20.0, "weak": q["weak_foot"]})
                x = [a + rw.term(q, t) for a, t in zip(x, terms)]
                f = [f[0] + s["pl31m"], f[1] + s["fm27"]]
                contrast = [c + sign * rw.term(q, t) for c, t in zip(contrast, SIDED)]
            own = sum(float(r[p + "goals"]) - float(r[p + "xg"]) for p in rw.slot_prefixes(r))
            rows.append((x, [float(r["xg_for"]) - float(r["xg_against"]), own], f))
            sided.append([float(o == p) for p in dm.OPPONENTS] + x + contrast)
            outcomes.append(sum(rows[-1][1]))
        random.Random(i).shuffle(rows)
        groups.append(rows)
    k = len(terms)
    parts = [list(range(k))] * 2
    errors = br.cross_validate(groups, {sd: (parts, sd) for sd in br.SDS}, k)
    for sd, e in errors.items():
        d = [a - b for a, b in zip(e, errors[math.inf])]
        print(f"pull {sd}: CV error {statistics.fmean(e):.5f}, change (1e-5) {1e5 * statistics.fmean(d):+.1f} ± {1e5 * statistics.stdev(d) / math.sqrt(len(d)):.1f}")
    best = min(errors, key=lambda sd: statistics.fmean(errors[sd]))
    plain, cov = br.fit(groups, parts, k)
    prior = br.forum_prior(groups, k)
    saved = {r["attribute"]: float(r["weight"]) for r in af.rows_of(FOLDER / "weights.csv")}
    assert all(abs(saved[t] - w) < 2e-5 for t, w in zip(terms, plain)), "weights.csv is stale: run role_weights.py fit first"
    blend = {t: w for t, w in zip(terms, br.pull(plain, cov, prior, best)) if w > 0 or t not in PERSONALITY}
    versions = {"fit": dict(zip(terms, plain)), "blend": blend, "positive": {t: w for t, w in blend.items() if w > 0}}
    b, se, _ = rw.solve_ols(sided, outcomes)
    difference = dict(zip(SIDED, b[-len(SIDED):]))
    print("right minus left (±95%): " + ", ".join(f"{t} {d:+.4f} ± {1.96 * s:.4f}" for (t, d), s in zip(difference.items(), se[-len(SIDED):])))
    for name, sign in (("side-right", 0.5), ("side-left", -0.5)):
        versions[name] = {t: blend.get(t, 0.0) + sign * difference.get(t, 0.0) for t in {**blend, **difference}}
    for name, w in versions.items():
        with (FOLDER / f"weights-{name}.csv").open("w", encoding="utf-8", newline="") as f:
            csv.writer(f).writerows([("attribute", "weight"), *((t, f"{v:.6f}") for t, v in w.items())])
    print(f"pull chosen: {best}\n{'term':<18} {'fit':>8} {'blend':>8} {'forum':>8}")
    for i in sorted(range(k), key=lambda i: -plain[i]):
        print(f"{terms[i]:<18} {plain[i]:+8.4f} {blend.get(terms[i], 0.0):+8.4f} {prior[i]:+8.4f}")


def predict(args):
    for which in SIDES:
        configure(which)
        shutil.copytree(FOLDER / SET / "candidates", dm.REAL / "candidates", dirs_exist_ok=True)
        dm.predict(args)
        for path in FOLDER.glob("weights-*.csv"):
            shutil.copy(path, dm.REAL / path.name)
        if SET == "new":
            for r in af.rows_of(FOLDER / "real" / which / "matches.csv"):
                if r["uid"] == "0":
                    af.append(dm.REAL / "matches.csv", r)


def play(args):
    dm.replay_profile()  # the profiles' slot order is the right side's
    dm.replay_profile = lambda: None
    for batches in range(1, args.batches + 1):  # alternates the sides, so an interrupted run stays balanced
        for which in SIDES:
            configure(which)
            dm.play(argparse.Namespace(batches=batches))


def report(args):
    gains, predicted, variance = {}, {}, {}
    for which in SIDES:
        configure(which)
        print(f"== {which} {NAME} ==")
        dm.report(args)
        rows = af.rows_of(dm.REAL / "matches.csv")
        base, base_se = dm.mean_se(rows, "0")
        for p in af.rows_of(dm.REAL / "predictions.csv"):
            mean, se = dm.mean_se(rows, p["uid"])
            gains[p["player"]] = gains.get(p["player"], 0.0) + (mean - base) / 2
            variance[p["player"]] = variance.get(p["player"], 0.0) + (se ** 2 + base_se ** 2) / 4
            for f in (*FITTED, *dm.SCALED, "ca_gain"):
                predicted.setdefault(f, {}).setdefault(p["player"], 0.0)
                predicted[f][p["player"]] += float(p[f]) / 2
    if len(SIDES) < 2:
        return
    print("== mean of the two sides: gain ±95%, then each prediction: " + ", ".join(predicted))
    for n in sorted(gains, key=lambda n: -gains[n]):
        print(f"  {n:<20} {gains[n]:+.3f} ± {1.96 * math.sqrt(variance[n]):.3f}  " + "  ".join(f"{p[n]:+.3f}" for p in predicted.values()))
    for f, p in predicted.items():
        x, y = [p[n] for n in gains], list(gains.values())
        line = statistics.linear_regression(x, y)
        right, total = dm.ordered(gains, p)
        size = "" if f == "ca_gain" else f"  mean {statistics.mean(b - a for a, b in zip(x, y)):+.3f}  RMS {math.sqrt(statistics.mean((b - a) ** 2 for a, b in zip(x, y))):.3f}  slope {line.slope:.2f}"
        print(f"  {f:<10} rank r {statistics.correlation(x, y, method='ranked'):+.2f}  pairs {right}/{total}{size}"
              f"  line RMS {math.sqrt(statistics.mean((b - line.intercept - line.slope * a) ** 2 for a, b in zip(x, y))):.3f}")


def self_test():
    ten = dict.fromkeys((*rw.VARIED, *FM27, "professionalism", "ambition", "important_matches", "leadership", "temperament",
                         "adaptability", "left_foot", "right_foot", "loyalty", "free_kicks", "versatility", "corners", "long_throws",
                         "injury_proneness"), 10.0)
    s = raw_scores(ten)
    assert all(abs(s[f]) < 1e-12 for f in FITTED)
    assert s["key"] == 10 * (len(KEY) + 0.5 * len(PREFERABLE))
    assert not any(w in PL31M for w in ("professionalism", "determination", "leadership", "injury", "natural_fitness", "sportsmanship"))


def main():
    global SET
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--set", choices=("real", "new"), default="real", help="the first 12 players on both sides, or 12 more on the right")
    sub = parser.add_subparsers(dest="mode", required=True)
    for mode in ("weights", "predict", "report"):
        sub.add_parser(mode)
    sub.add_parser("play").add_argument("--batches", type=int, default=6, help="per player, side and opponent, 100 matches each")
    args = parser.parse_args()
    SET = args.set
    if SET == "new":
        del SIDES["left"]
    configure()
    self_test()
    if args.mode in ("predict", "report") and not all(WEIGHTS.values()):
        raise SystemExit("run weights first")
    {"weights": weights, "predict": predict, "play": play, "report": report}[args.mode](args)


if __name__ == "__main__":
    sys.exit(main())
