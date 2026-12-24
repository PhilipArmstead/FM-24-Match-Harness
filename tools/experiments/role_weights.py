"""Fit attribute weights for one home slot (e.g. an Advanced Forward) by random design + regression.

Run from bin/ on Windows, with the harness built there and FM24 idle after
"Simulate Match", before "Continue":

    python -I ../tools/experiments/role_weights.py design --slot 10 --opponent "Barrow" --profiles 400 --seeds 1-50
    python -I ../tools/experiments/role_weights.py design --slot 9 --opponent Woking --profiles 600 --seeds 1-20 --range 13 20 --label top-13/Woking --keep-build
    python -I ../tools/experiments/role_weights.py design --slot 2 7 --opponent Woking --profiles 100 --seeds 1-20 --label dm-support/Woking --keep-build
    python -I ../tools/experiments/role_weights.py fit
    python -I ../tools/experiments/role_weights.py fit --label dm-support
    python -I ../tools/experiments/role_weights.py design --slot 0 --role gk --opponent Woking --profiles 150 --seeds 1-20 --label gk-sk/Woking --keep-build
    python -I ../tools/experiments/role_weights.py fit --label gk-sk
    python -I ../tools/experiments/role_weights.py design --slot 4 8 --role fb --opponent Woking --profiles 100 --seeds 1-20 --label fb-attack/Woking --keep-build
    python -I ../tools/experiments/role_weights.py design --slot 5 10 --role if --opponent Woking --profiles 100 --seeds 1-20 --label if-attack/Woking --keep-build
    python -I ../tools/experiments/role_weights.py design --slot 6 --side away --opponent Woking --profiles 150 --seeds 1-20 --label am-attack/Woking --keep-build
    python -I ../tools/experiments/role_weights.py score 2000040347 2000334661

design: exports the next fixture (seed 42), replaces the away side with --opponent (the home
side with --side away; omit it to keep the real opponent), then plays --profiles random profiles of
<side>.player[slot]. Each profile draws every attribute in VARIED independently and
uniformly from shown 5-20; the rest stay as the player has them. Every profile
plays the same seeds with --human-control (no substitutions, so the player plays
the full match). One row per profile is appended to
results/role_weights/<opponent>/profiles.csv; an interrupted design resumes
where it stopped (profiles are deterministic in their index). With several --slot values
(one role played twice, e.g. two Defensive Midfielders) each slot gets its own profile
every match, and fit shares one set of weights between them. With --role gk (one slot, the
goalkeeper) it varies GK_VARIED instead, records GK_STATS, and fit regresses xG for - goals
against: shot-stopping acts after xG, sweeping and distribution move both sides' xG. --role fb (full-backs, who
take the throw-ins) varies FB_EXTRA besides VARIED, which keeps the other roles' profiles, and records FB_STATS;
--role if (Inside Forwards, the AML taking the corners) likewise varies IF_EXTRA and records IF_STATS.

fit: two ordinary least squares fits, summed, on the shown values of VARIED minus 10:
- creation: team xG difference (home xG - away xG, per match), without Heading and
  Finishing, which act only after xG is assessed;
- conversion: the slot player's own goals - xG, with Heading x leap added.
Both use "leap", Jumping Reach counted as at least 10: below that it costs nothing more.
Per opponent and pooled (with one intercept per opponent). Writes
results/role_weights/weights.csv: weight per shown point (per point x point for the
product), its standard error, and per-opponent weights. Also prints the player's own goals
per match as base x exp(sum of weight x term) over GOAL_TERMS, without penalties: the player
replaced has Penalty Taking 1.4, and the attribute was not varied.

score: exports each player with get-player and prints sum(weight * term),
relative to the same player with every varied attribute at 10, ranked, with the
three attributes contributing most.
"""

import argparse
import csv
import json
import math
import random
import re
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RESULTS = ROOT / "results" / "role_weights"

# Every outfield attribute the player can use in open play. Fixed at his own values:
# goalkeeping, set pieces (they depend on who takes them), leadership, injury
# proneness, versatility and important matches.
VARIED = (
    "crossing,dribbling,finishing,heading,long_shots,marking,off_the_ball,passing,tackling,"
    "vision,first_touch,technique,anticipation,decisions,positioning,composure,concentration,"
    "flair,teamwork,work_rate,aggression,bravery,determination,acceleration,pace,strength,"
    "stamina,jumping_reach,balance,agility,natural_fitness,consistency,dirtiness,weak_foot"
).split(",")
AFTER_XG = ("heading", "finishing")
# "leap" is Jumping Reach with everything below 10 counted as 10; a product is of (shown - 10)
TERMS = (*("leap" if a == "jumping_reach" else a for a in VARIED), "heading*leap")
# the terms of a log-linear fit of own goals with |z| >= 2; they predict better than all of them
GOAL_TERMS = (
    "jumping_reach,acceleration,pace,heading,balance,anticipation,weak_foot,strength,consistency,"
    "dribbling,finishing,agility,concentration,stamina,heading*jumping_reach"
).split(",")
# Goalkeeper (--role gk): the goalkeeping attributes (with the tendencies Rushing Out, Punching and Eccentricity),
# mentals, physicals and distribution. Outfield-only attributes, set pieces and the hidden ones stay his own.
GK_VARIED = (
    "handling,reflexes,aerial_reach,one_on_ones,command_of_area,communication,kicking,throwing,rushing_out,punching,"
    "eccentricity,anticipation,decisions,positioning,concentration,composure,bravery,teamwork,work_rate,determination,"
    "aggression,agility,acceleration,pace,strength,stamina,jumping_reach,balance,natural_fitness,passing,first_touch,"
    "vision,technique,weak_foot,consistency,dirtiness"
).split(",")
GK_STATS = ("saves_held", "saves_parried", "saves_tipped", "goals_conceded", "passes_attempted", "passes_completed")
FB_EXTRA = ("long_throws",)
FB_STATS = ("throw_ins", "crosses_attempted", "crosses_completed", "corners", "attacking_free_kicks")
# Inside Forwards (--role if): the AML takes the corners; "corners_taken" is the count, as "corners" is the attribute
IF_EXTRA = ("corners",)
IF_STATS = ("crosses_attempted", "crosses_completed", "dribbles", "corners_taken", "attacking_free_kicks", "key_passes")
STAT_SOURCE = {"corners_taken": "corners"}  # profile column: players.csv column
PLAYER_OUTCOMES = ("minutes", "rating", "goals", "xg", "xa", "assists", "shots")
OUTCOMES = ("xg_for", "xg_against", "goals_for", "goals_against", "minutes", "rating", "goals", "xg", "xa", "assists", "shots")


def find_fm24ctl():
    for path in (Path("fm24ctl.exe"), Path("../bin/fm24ctl.exe")):
        if path.resolve().is_file():
            return path.resolve()
    raise FileNotFoundError("fm24ctl.exe not found in the working directory or ../bin/")


def fm24ctl_run(fm24ctl, *args):
    subprocess.run([str(fm24ctl), *map(str, args)], cwd=fm24ctl.parent, check=True, stdout=subprocess.DEVNULL)


def profile(index, low=5, high=20, role="outfield"):
    """Shown values (low-high) of VARIED (GK_VARIED for role "gk") for profile `index`, the same on every invocation."""
    if role == "gk":
        rng = random.Random(f"role_weights-gk-{low}-{high}-{index}")
        return {a: rng.randint(low, high) for a in GK_VARIED}
    rng = random.Random(f"role_weights-{index}" if (low, high) == (5, 20) else f"role_weights-{low}-{high}-{index}")
    shown = {a: rng.randint(low, high) for a in VARIED}
    if role == "fb":
        rng = random.Random(f"role_weights-fb-{low}-{high}-{index}")
        shown |= {a: rng.randint(low, high) for a in FB_EXTRA}
    elif role == "if":
        rng = random.Random(f"role_weights-if-{low}-{high}-{index}")
        shown |= {a: rng.randint(low, high) for a in IF_EXTRA}
    return shown


def apply_profile(ratings, shown):
    for a, value in shown.items():
        if a != "weak_foot":
            ratings[a] = value * 5
    strong, weak = ("right_foot", "left_foot") if ratings["right_foot"] >= ratings["left_foot"] else ("left_foot", "right_foot")
    ratings[strong] = 100
    ratings[weak] = shown["weak_foot"] * 5


def shown_values(ratings):
    shown = {a: ratings[a] / 5 for a in VARIED if a != "weak_foot"}
    shown["weak_foot"] = min(ratings["left_foot"], ratings["right_foot"]) / 5
    return shown


def term(shown, name):
    return math.prod((max(shown["jumping_reach"], 10) if a == "leap" else shown[a]) - 10 for a in name.split("*"))


def ratings_of(fixture, slot, side="home"):
    name = f"{side}.player[{slot}].ratings"
    field = next((x for x in fixture["fields"] if x.get("name") == name), None)
    if field is None:
        raise ValueError(f"{name}: not in the fixture")
    return field["u8map"]


def uid_of(fixture, slot, side="home"):
    return next(x["u32"] for x in fixture["fields"] if x.get("name") == f"{side}.player[{slot}].person_uid")


def play(fm24ctl, fixture_path, seeds, count, uid, *flags, stats=(), others=None, side="home"):
    """Plays the fixture; returns the outcome row (plus the player's `stats`) and deletes the run's files.
    "for" and "against" are from `side`'s view (the human's side).
    others: {prefix: uid} of more players on `side`, whose PLAYER_OUTCOMES and `stats` are added as "<prefix>_<name>"."""
    output = fixture_path.with_suffix(".csv")
    fm24ctl_run(fm24ctl, "run", fixture_path, seeds, output, "--detailed", "--human-control", *flags)
    players = output.with_name(output.stem + "-players.csv")
    teams = output.with_name(output.stem + "-teams.csv")
    with output.open(encoding="utf-8", newline="") as f:
        finished = sum(r["finished"] == "1" for r in csv.DictReader(f))
    if finished != count:
        raise ValueError(f"{output}: {finished} of {count} matches finished")
    with teams.open(encoding="utf-8", newline="") as f:
        sides = {r["side"]: r for r in csv.DictReader(f)}
    other = "away" if side == "home" else "home"
    with players.open(encoding="utf-8", newline="") as f:
        home = {int(r["person_uid"]): r for r in csv.DictReader(f) if r["side"] == side}
    for u in (uid, *(others or {}).values()):
        if u not in home:
            raise ValueError(f"{players}: player {u} has no row")
    me = home[uid]
    row = {
        "xg_for": sides[side]["xg"],
        "xg_against": sides[other]["xg"],
        "goals_for": sides[side]["goals"],
        "goals_against": sides[other]["goals"],
        "minutes": float(me["minutes"]),
        **{k: me[STAT_SOURCE.get(k, k)] for k in ("rating", "goals", "xg", "xa", "assists", "shots", *stats)},
    }
    for prefix, u in (others or {}).items():
        row.update({f"{prefix}_{k}": float(home[u][k]) if k == "minutes" else home[u][STAT_SOURCE.get(k, k)] for k in (*PLAYER_OUTCOMES, *stats)})
    for path in (output, players, teams):
        path.unlink()
    return row


def seed_count(seeds):
    count = 0
    for part in seeds.split(","):
        low, _, high = part.partition("-")
        count += int(high or low) - int(low) + 1
    return count


def design(args):
    fm24ctl = find_fm24ctl()
    count = seed_count(args.seeds)
    label = re.sub(r"[^\w-]+", "_", args.opponent or "next-opponent")
    directory = RESULTS / (args.label or label)
    directory.mkdir(parents=True, exist_ok=True)
    base = directory / "fixture.json"
    if not base.is_file():
        export = directory / "export.json"
        fm24ctl_run(fm24ctl, "get-next-fixture", export, "--seed", "42")
        if args.opponent:  # the opponent replaces the side that isn't ours
            fm24ctl_run(fm24ctl, "replace-home" if args.side == "away" else "replace-away", export, args.opponent, base)
        else:
            export.replace(base)
    with base.open(encoding="utf-8") as f:
        fixture = json.load(f)
    slots, key = args.slot, "+".join(map(str, args.slot))
    for slot in slots:
        ratings_of(fixture, slot, args.side)  # fails early on a bad slot
    uids = [uid_of(fixture, slot, args.side) for slot in slots]
    table = directory / "profiles.csv"
    # the first slot's columns are unprefixed, as with one slot; each other slot's are "<slot>_<name>"
    gk = args.role == "gk"
    if gk and len(slots) > 1:
        raise ValueError("--role gk takes one --slot")
    fb, inside = args.role == "fb", args.role == "if"
    attributes, stats = (GK_VARIED, GK_STATS) if gk else ((*VARIED, *FB_EXTRA), FB_STATS) if fb else \
        ((*VARIED, *IF_EXTRA), IF_STATS) if inside else (VARIED, ())
    header = ["profile", "slot", "seeds", *attributes, *OUTCOMES, *stats,
              *(f"{slot}_{c}" for slot in slots[1:] for c in (*attributes, *PLAYER_OUTCOMES, *stats))]
    done = set()
    if table.is_file():
        with table.open(encoding="utf-8", newline="") as f:
            for r in csv.DictReader(f):
                if r["slot"] != key or r["seeds"] != args.seeds or ("reflexes" in r) != gk or (FB_EXTRA[0] in r) != fb or ("corners_taken" in r) != inside:
                    raise ValueError(f"{table} was made with another --slot, --seeds or --role; use a new --opponent label or move it")
                done.add(int(r["profile"]))
    else:
        with table.open("w", encoding="utf-8", newline="") as f:
            csv.writer(f).writerow(header)
    variant = directory / "variant.json"
    started = time.perf_counter()
    todo = [i for i in range(args.profiles) if i not in done]
    for n, i in enumerate(todo, 1):
        # slot k of profile i gets profile i * len(slots) + k: independent, and profile i itself with one slot
        shown = [profile(i * len(slots) + k, *args.range, role=args.role) for k in range(len(slots))]
        with base.open(encoding="utf-8") as f:
            fixture = json.load(f)
        for slot, values in zip(slots, shown):
            apply_profile(ratings_of(fixture, slot, args.side), values)
        with variant.open("w", encoding="utf-8") as f:
            json.dump(fixture, f, ensure_ascii=False)
        row = play(fm24ctl, variant, args.seeds, count, uids[0], *(["--keep-build"] if args.keep_build else []),
                   stats=stats, others=dict(zip(map(str, slots[1:]), uids[1:])), side=args.side)
        extra = {f"{slot}_{a}": v for slot, values in zip(slots[1:], shown[1:]) for a, v in values.items()}
        with table.open("a", encoding="utf-8", newline="") as f:
            csv.DictWriter(f, fieldnames=header).writerow({"profile": i, "slot": key, "seeds": args.seeds, **shown[0], **extra, **row})
        elapsed = time.perf_counter() - started
        xgd = float(row["xg_for"]) - float(row["xg_against"])
        print(f"profile {i}: xGD {xgd:+.3f}, {row['minutes']:.0f} min ({n}/{len(todo)}, {elapsed / n:.1f} s each)", flush=True)
    variant.unlink(missing_ok=True)


def solve_ols(rows, y):
    """Least squares b for y ~ rows·b; returns (b, se, r2). Pure Python: Gauss-Jordan on X'X."""
    n, k = len(rows), len(rows[0])
    if n <= k:
        raise ValueError(f"{n} observations for {k} parameters")
    a = [[sum(r[i] * r[j] for r in rows) for j in range(k)] + [1.0 if i == j else 0.0 for j in range(k)] for i in range(k)]
    for c in range(k):
        p = max(range(c, k), key=lambda r: abs(a[r][c]))
        if abs(a[p][c]) < 1e-12:
            raise ValueError("singular design: a predictor is constant or duplicated")
        a[c], a[p] = a[p], a[c]
        pivot = a[c][c]
        a[c] = [v / pivot for v in a[c]]
        for r in range(k):
            if r != c and a[r][c]:
                f = a[r][c]
                a[r] = [v - f * w for v, w in zip(a[r], a[c])]
    inv = [row[k:] for row in a]
    xty = [sum(r[i] * t for r, t in zip(rows, y)) for i in range(k)]
    b = [sum(inv[i][j] * xty[j] for j in range(k)) for i in range(k)]
    resid = [t - sum(bi * xi for bi, xi in zip(b, r)) for r, t in zip(rows, y)]
    sse = sum(e * e for e in resid)
    mean = sum(y) / n
    sst = sum((t - mean) ** 2 for t in y)
    sigma2 = sse / (n - k)
    se = [math.sqrt(sigma2 * inv[i][i]) for i in range(k)]
    return b, se, 1 - sse / sst if sst else 0.0


def fit_log(groups, rows, y):
    """y ~ exp(intercept of the group + rows·b), weighted as Poisson; returns (exp(intercepts), b, se)."""
    names = sorted(set(groups))
    x = [[float(g == n) for n in names] + r for g, r in zip(groups, rows)]
    b = [math.log(sum(t for g, t in zip(groups, y) if g == n) / groups.count(n)) for n in names] + [0.0] * len(rows[0])
    for _ in range(50):
        means = [math.exp(sum(bi * xi for bi, xi in zip(b, r))) for r in x]
        new, se, _ = solve_ols([[math.sqrt(m) * v for v in r] for m, r in zip(means, x)],
                               [math.sqrt(m) * (math.log(m) + t / m - 1) for m, t in zip(means, y)])
        moved = max(abs(p - q) for p, q in zip(b, new))
        b = new
        if moved < 1e-9:
            return [math.exp(v) for v in b[:len(names)]], b[len(names):], se[len(names):]
    raise ValueError("the log-linear fit did not converge")


def self_test():
    rng = random.Random(1)
    truth = [0.5, 0.03, -0.01, 0.0]
    rows = [[1.0] + [rng.randint(5, 20) for _ in range(3)] for _ in range(500)]
    y = [sum(t * x for t, x in zip(truth, r)) + rng.gauss(0, 0.2) for r in rows]
    b, se, _ = solve_ols(rows, y)
    for t, bi, s in zip(truth, b, se):
        assert abs(bi - t) < 4 * s, (t, bi, s)
    (base,), b, se = fit_log(["x"] * 500, [r[1:] for r in rows], [0.5 * math.exp(sum(t * x for t, x in zip(truth[1:], r[1:]))) + rng.gauss(0, 0.05) for r in rows])
    assert abs(base - 0.5) < 0.05, base
    for t, bi, s in zip(truth[1:], b, se):
        assert abs(bi - t) < 4 * s, (t, bi, s)


def slot_prefixes(r):
    """Column prefixes of a profile row's slots: "" for the first, "<slot>_" for each other."""
    return ["", *(f"{s}_" for s in r["slot"].split("+")[1:])]


def extra_terms(data):
    """FB_EXTRA or IF_EXTRA if the profiles varied it, else nothing."""
    row = next(iter(data.values()))[0]
    return FB_EXTRA if FB_EXTRA[0] in row else IF_EXTRA if "corners_taken" in row else ()


def fit_parts(data, opponents):
    """(weight, se) per term: the creation and conversion fits summed, and each fit's R². With several slots
    (one role) the weights are shared: each term is summed over the slots, and conversion is all their goals - xG.
    Heading and Finishing are left out of creation only with one slot: a defender's heading can change xG."""
    extra = extra_terms(data)
    rows = [(o, r, [{a: float(r[p + a]) for a in (*VARIED, *extra)} for p in slot_prefixes(r)]) for o in opponents for r in data[o]]
    single = all(len(shown) == 1 for _, _, shown in rows)
    parts = (
        ([t for t in (*TERMS, *extra) if not single or t not in (*AFTER_XG, "heading*leap")], lambda r: float(r["xg_for"]) - float(r["xg_against"])),
        ((*TERMS, *extra), lambda r: sum(float(r[p + "goals"]) - float(r[p + "xg"]) for p in slot_prefixes(r))),
    )
    weights, variances, fits = dict.fromkeys((*TERMS, *extra), 0.0), dict.fromkeys((*TERMS, *extra), 0.0), []
    for terms, outcome in parts:
        b, se, r2 = solve_ols([[float(o == p) for p in opponents] + [sum(term(v, t) for v in shown) for t in terms] for o, _, shown in rows],
                              [outcome(r) for _, r, _ in rows])
        fits.append(r2)
        for t, w, s in zip(terms, b[len(opponents):], se[len(opponents):]):
            weights[t] += w
            variances[t] += s * s
    return weights, {t: math.sqrt(v) for t, v in variances.items()}, fits


def fit_gk(data, opponents):
    """(weight, se) per GK_VARIED attribute and [R²]: xG for - goals against (the keeper's saves act after xG) on
    shown - 10, with one intercept per opponent."""
    rows = [(o, r) for o in opponents for r in data[o]]
    b, se, r2 = solve_ols([[float(o == p) for p in opponents] + [float(r[a]) - 10 for a in GK_VARIED] for o, r in rows],
                          [float(r["xg_for"]) - float(r["goals_against"]) for _, r in rows])
    return dict(zip(GK_VARIED, b[len(opponents):])), dict(zip(GK_VARIED, se[len(opponents):])), [r2]


def fit(args):
    self_test()
    data = {}
    folder = RESULTS / args.label if args.label else RESULTS
    for table in sorted(folder.glob("*/profiles.csv")):
        with table.open(encoding="utf-8", newline="") as f:
            data[table.parent.name] = list(csv.DictReader(f))
    if not data:
        raise FileNotFoundError(f"no profiles under {RESULTS}")
    opponents = list(data)
    gk = "reflexes" in next(iter(data.values()))[0]
    parts, terms = (fit_gk, GK_VARIED) if gk else (fit_parts, (*TERMS, *extra_terms(data)))
    results = {o: parts(data, [o]) for o in opponents}
    pooled, errors, fits = parts(data, opponents)
    weights = folder / "weights.csv"
    with weights.open("w", encoding="utf-8", newline="") as f:
        w = csv.writer(f)
        w.writerow(["attribute", "weight", "se", *(f"weight_{o}" for o in opponents), *(f"se_{o}" for o in opponents)])
        for t in terms:
            w.writerow([t, f"{pooled[t]:.5f}", f"{errors[t]:.5f}",
                        *(f"{results[o][0][t]:.5f}" for o in opponents), *(f"{results[o][1][t]:.5f}" for o in opponents)])
    if gk:
        print(f"pooled: {sum(map(len, data.values()))} profiles; R² of xG for - goals against {fits[0]:.3f} (mostly the opponent intercepts); "
              + ", ".join(f"{o} {results[o][2][0]:.3f} (n={len(data[o])})" for o in opponents))
    else:
        print(f"pooled: {sum(map(len, data.values()))} profiles; R² creation {fits[0]:.3f} (mostly the opponent intercepts), conversion {fits[1]:.3f}; "
              + ", ".join(f"{o} {results[o][2][0]:.3f} and {results[o][2][1]:.3f} (n={len(data[o])})" for o in opponents))
    print(f"{'term':<22} {'per pt':>8} {'±95%':>7} {'5→20':>7}  " + " ".join(f"{o[:10]:>10}" for o in opponents))
    for t in sorted(terms, key=lambda t: -pooled[t]):
        span = "" if "*" in t else f"{15 * pooled[t]:+.3f}"
        print(f"{t:<22} {pooled[t]:+8.4f} {1.96 * errors[t]:7.4f} {span:>7}  " + " ".join(f"{results[o][0][t]:+10.4f}" for o in opponents))
    print(f"weights written to {weights}")
    if gk or any("+" in r["slot"] for rows in data.values() for r in rows):
        return  # the own-goals fit below is for a forward
    rows = [(o, {a: float(r[a]) for a in VARIED}, float(r["goals"])) for o in opponents for r in data[o]]
    bases, b, se = fit_log([o for o, _, _ in rows], [[term(shown, t) for t in GOAL_TERMS] for _, shown, _ in rows], [g for *_, g in rows])
    print(f"own goals without penalties: {sum(bases) / len(bases):.3f} x exp(sum), ±95%: "
          + ", ".join(f"{t} {w:.4f} ± {1.96 * s:.4f}" for t, w, s in zip(GOAL_TERMS, b, se)))


def score(args):
    with (RESULTS / "weights.csv").open(encoding="utf-8", newline="") as f:
        weights = {r["attribute"]: float(r["weight"]) for r in csv.DictReader(f)}
    fm24ctl = find_fm24ctl()
    temp = RESULTS / "player.json"
    scored = []
    for uid in args.ids:
        fm24ctl_run(fm24ctl, "get-player", uid, temp)
        with temp.open(encoding="utf-8") as f:
            player = json.load(f)
        ratings = next(x["u8map"] for x in player["fields"] if x.get("name") == "ratings")
        shown = shown_values(ratings)
        parts = {t: w * term(shown, t) for t, w in weights.items()}
        scored.append((sum(parts.values()), uid, player.get("source", "?"), sorted(parts, key=lambda a: -parts[a])[:3]))
    temp.unlink(missing_ok=True)
    print(f"{'player':<24} {'id':>12} {'xGD vs all-10':>14}  top contributors")
    for total, uid, name, top in sorted(scored, reverse=True):
        print(f"{name:<24} {uid:>12} {total:+14.3f}  {', '.join(top)}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)
    d = sub.add_parser("design")
    d.add_argument("--slot", type=int, nargs="+", required=True,
                   help="player index (= tactic slot) on --side to vary; several for one role played twice, each with its own profile")
    d.add_argument("--side", choices=("home", "away"), default="home", help="the human's side, whose slot is varied")
    d.add_argument("--opponent", help="away team for replace-away (ID or short name); omit for the real opponent")
    d.add_argument("--profiles", type=int, default=400)
    d.add_argument("--seeds", default="1-50")
    d.add_argument("--range", type=int, nargs=2, default=(5, 20), metavar=("LOW", "HIGH"), help="shown range of each varied attribute")
    d.add_argument("--label", help="results subfolder instead of the opponent's name, e.g. top-13/Woking (fit reads only */profiles.csv)")
    d.add_argument("--keep-build", action="store_true", help="for an old fixture.json copied into the folder: the save has moved on")
    d.add_argument("--role", choices=("outfield", "gk", "fb", "if"), default="outfield",
                   help="gk: vary GK_VARIED instead of VARIED and record GK_STATS; fit then uses xG for - goals against; "
                        "fb: vary FB_EXTRA too and record FB_STATS; if: vary IF_EXTRA too and record IF_STATS")
    sub.add_parser("fit").add_argument("--label", help="fit the */profiles.csv under this results subfolder, e.g. dm-support")
    s = sub.add_parser("score")
    s.add_argument("ids", nargs="+", type=int, help="person unique IDs")
    args = parser.parse_args()
    {"design": design, "fit": fit, "score": score}[args.mode](args)


if __name__ == "__main__":
    sys.exit(main())
