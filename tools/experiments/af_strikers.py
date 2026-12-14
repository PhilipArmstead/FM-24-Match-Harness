"""Play real strikers, unmodified, in the Advanced Forward slot and compare them with the fitted weights.

Run from bin/ with FM24 idle, after role_weights.py `design` has made its fixtures:

    python -I ../tools/experiments/af_strikers.py run
    python -I ../tools/experiments/af_strikers.py check
    python -I ../tools/experiments/af_strikers.py report
    python -I ../tools/experiments/af_strikers.py finishing
    python -I ../tools/experiments/af_strikers.py swap
    python -I ../tools/experiments/af_strikers.py penalties
    python -I ../tools/experiments/af_strikers.py fresh
    python -I ../tools/experiments/af_strikers.py ranking

run: injects each striker into home.player[9] of each opponent's fixture.json and plays
--batches batches of 100 seeds from 2001 (the weights were fitted on seeds 1-20). Only
condition, sharpness and fatigue are changed, to the values of the player replaced (Luke
Pearce, who is also played as the baseline). Batches are interleaved, so an interrupted run
stays balanced; it resumes where it stopped. Uses --keep-build, because the save has moved
past the fixture: weather, attendance etc. stay as built for seed 42.

check: replays the first profiles of `design` with --keep-build, to show whether the weights
(fitted with per-seed rebuilding) still hold.

report: each striker's outcome (as in role_weights.py `fit`) and own goals against the formulas' predictions.

finishing: does Finishing add goals in proportion to the chances a striker gets? Plays Haaland
(many) and Pearce (few), each with Finishing 5 and 20 and nothing else changed, on seeds from
4001, then prints the effect on each. Resumes like run; --batches 0 only prints.

swap: what lets Haaland and Mbappé beat their xG? Plays each as he is, with Pearce's traits,
and with Pearce's Composure, Heading, Technique or Balance, and with Heading 5, on seeds from 6001, then prints what each swap costs. Same resuming.

penalties: do penalties give real strikers the xG that the weights miss? Plays Haaland and
Mbappé with Pearce's Penalty Taking (1.4) and Pearce with 18, on seeds from 6001, against
their unmodified matches from `swap` and `run`. Same resuming.

fresh: do the formulas predict strikers they were not built on? Saves the predictions
(fresh-predictions.csv, never rewritten), then plays 12 new strikers on seeds from 2001, all at
the baseline's morale (18) as well as his condition, sharpness and fatigue. Toney also plays at
his own morale (2), and Lautaro at 18, against his 13 in `run`. Same resuming.

ranking: are fast dribblers worth more than v3 says? Plays 8 strikers as they are in a newer save
(results/af_strikers/ranking-check/players, kept apart from the older versions of the same people)
at the baseline's levels and morale, on seeds from 2001, against predictions.csv. It first
replays one baseline batch per opponent and stops unless it repeats `run` exactly, because the
fixtures come from another save. Same resuming.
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
import player_score
import role_weights as rw

RESULTS = rw.ROOT / "results" / "af_strikers"
OPPONENTS = ("Woking", "Walsall", "Arsenal")
SLOT = 9
BASELINE = 29243422
STRIKERS = {
    BASELINE: "Pearce",
    29179241: "Haaland",
    85139014: "Mbappé",
    14110660: "Lautaro",
    19302146: "Vinícius",
    19351309: "Martinelli",
    28049320: "Kane",
    719601: "Lewandowski",
}
FRESH = {
    2000220941: "Endrick",
    16279486: "Adeyemi",
    29141828: "Lookman",
    62096282: "Mitrović",
    11022221: "Muriqi",
    92018043: "Füllkrug",
    13158205: "Osimhen",
    29116247: "Toney",
    29125191: "Solanke",
    2000009596: "Tovide",
    28126166: "Dackers",
    29235374: "Weston",
}
FAST = {85139014: "Mbappé", 19302146: "Vinícius", 98028755: "Salah"}
AERIAL = {18007344: "Lukaku", 29123128: "Calvert-Lewin", 14181375: "González", 719601: "Lewandowski", 34000647: "Giroud"}
NAMES = STRIKERS | FRESH | FAST | AERIAL
TONEY, LAUTARO = 29116247, 14110660
LEVELS = ("condition", "sharpness[0]", "sharpness[1]", "fatigue")
STATS = ("shots_on_target", "clear_cut_chances", "headers_attempted", "headers_won", "dribbles",
         "key_passes", "offsides", "possession_lost", "high_intensity_sprints", "distance_km")
TOP3 = ("acceleration", "pace", "leap")
BATCH = 100


def load(path):
    with path.open(encoding="utf-8") as f:
        return json.load(f)


def save(data, path):
    with path.open("w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False)


def rows_of(path):
    if not path.is_file():
        return []
    with path.open(encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))


def append(path, row):
    new = not path.is_file()
    with path.open("a", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(row))
        if new:
            writer.writeheader()
        writer.writerow(row)


def make_fixture(fm24ctl, opponent, uid):
    """The opponent's fixture with the striker in SLOT at the baseline's condition, sharpness and fatigue."""
    base = rw.RESULTS / opponent / "fixture.json"
    if uid == BASELINE:
        return base
    output = RESULTS / f"{opponent}-{uid}.json"
    if output.is_file():
        return output
    levels = {x["name"]: x["u16"] for x in load(base)["fields"]
              if x.get("name") in {f"home.player[{SLOT}].{n}" for n in LEVELS}}
    source = RESULTS / "players" / f"{uid}.json"
    if not source.is_file():
        source.parent.mkdir(parents=True, exist_ok=True)
        rw.fm24ctl_run(fm24ctl, "get-player", uid, source)
    player = load(source)
    for x in player["fields"]:
        if x.get("name") in LEVELS:
            x["u16"] = levels[f"home.player[{SLOT}].{x['name']}"]
    levelled = RESULTS / "levelled.json"
    save(player, levelled)
    # Arsenal field Martinelli themselves, so the same person may play on both sides
    rw.fm24ctl_run(fm24ctl, "inject-player", base, f"home.player[{SLOT}]", levelled, output, "--allow-duplicate")
    levelled.unlink()
    return output


def run(args):
    fm24ctl = rw.find_fm24ctl()
    RESULTS.mkdir(parents=True, exist_ok=True)
    table = RESULTS / "batches.csv"
    done = {(r["opponent"], int(r["uid"]), int(r["batch"])) for r in rows_of(table)}
    variant = RESULTS / "variant.json"
    for batch, opponent, uid in itertools.product(range(args.batches), OPPONENTS, STRIKERS):
        if (opponent, uid, batch) in done:
            continue
        variant.write_bytes(make_fixture(fm24ctl, opponent, uid).read_bytes())
        first = 2001 + batch * BATCH
        row = rw.play(fm24ctl, variant, f"{first}-{first + BATCH - 1}", BATCH, uid, "--keep-build", stats=STATS)
        append(table, {"opponent": opponent, "uid": uid, "batch": batch, **row})
        print(f"batch {batch} {opponent} {STRIKERS[uid]}: {outcome(row):+.3f}", flush=True)
    variant.unlink(missing_ok=True)


def check(args):
    fm24ctl = rw.find_fm24ctl()
    table = RESULTS / "check.csv"
    done = {(r["opponent"], int(r["profile"])) for r in rows_of(table)}
    variant = RESULTS / "variant.json"
    for index, opponent in itertools.product(range(args.profiles), OPPONENTS):
        if (opponent, index) in done:
            continue
        fixture = load(rw.RESULTS / opponent / "fixture.json")
        rw.apply_profile(rw.ratings_of(fixture, SLOT), rw.profile(index))
        save(fixture, variant)
        row = rw.play(fm24ctl, variant, "1-20", 20, BASELINE, "--keep-build")
        append(table, {"opponent": opponent, "profile": index, **row})
    variant.unlink(missing_ok=True)
    for opponent in OPPONENTS:
        rebuilt = {int(r["profile"]): outcome(r) for r in rows_of(rw.RESULTS / opponent / "profiles.csv")}
        kept = {int(r["profile"]): outcome(r) for r in rows_of(table) if r["opponent"] == opponent}
        predicted = [sum(w * rw.term(rw.profile(i), t) for t, w in player_score.ROLES["AF"].items()) for i in kept]
        gaps = [kept[i] - rebuilt[i] for i in kept]
        fits = [statistics.linear_regression(predicted, [source[i] for i in kept]).slope for source in (rebuilt, kept)]
        print(f"{opponent}: kept - rebuilt {statistics.mean(gaps):+.3f} ± {1.96 * statistics.stdev(gaps) / math.sqrt(len(gaps)):.3f}; "
              f"slope on the weights' prediction: rebuilt {fits[0]:.2f}, kept {fits[1]:.2f} ({len(kept)} profiles)")


VALUES = {
    "own goals - xG": lambda r: float(r["goals"]) - float(r["xg"]),
    "own goals": lambda r: float(r["goals"]),
    "own xG": lambda r: float(r["xg"]),
    "shots": lambda r: float(r["shots"]),
    "shots on target": lambda r: float(r["shots_on_target"]),
    "goal difference": lambda r: goal_difference(r),
    "xG difference": lambda r: float(r["xg_for"]) - float(r["xg_against"]),
}


def play_versions(table, column, uids, versions, first_seed, batches, wanted=lambda uid, version: True):
    """Plays each player in each `wanted` version ({value of `column`: edit of the fixture}) and appends to the table."""
    done = {(r["opponent"], int(r["uid"]), r[column], int(r["batch"])) for r in rows_of(table)}
    variant = RESULTS / "variant.json"
    for batch, opponent, uid, version in itertools.product(range(batches), OPPONENTS, uids, versions):
        if (opponent, uid, version, batch) in done or not wanted(uid, version):
            continue
        fm24ctl = rw.find_fm24ctl()
        fixture = load(make_fixture(fm24ctl, opponent, uid))
        versions[version](fixture)
        save(fixture, variant)
        first = first_seed + batch * BATCH
        row = rw.play(fm24ctl, variant, f"{first}-{first + BATCH - 1}", BATCH, uid, "--keep-build", stats=STATS)
        append(table, {"opponent": opponent, "uid": uid, column: version, "batch": batch, **row})
        print(f"batch {batch} {opponent} {NAMES[uid]} {column} {version}: {row['goals']} goals, {row['xg']} xG", flush=True)
    variant.unlink(missing_ok=True)


def cell(rows, column, uid, version, value, opponents):
    """Mean and standard error over the batches, the opponents weighing the same."""
    groups = [[value(r) for r in rows if (r["opponent"], int(r["uid"]), r[column]) == (o, uid, version)] for o in opponents]
    return (statistics.mean(map(statistics.mean, groups)),
            math.sqrt(sum(statistics.variance(g) / len(g) for g in groups)) / len(groups))


def scopes():
    return [("all three", OPPONENTS), *((o, (o,)) for o in OPPONENTS)]


def finishing(args):
    table = RESULTS / "finishing.csv"
    uids = (29179241, BASELINE)
    versions = {str(v): lambda fixture, v=v: rw.ratings_of(fixture, SLOT).update(finishing=v * 5) for v in (5, 20)}
    play_versions(table, "finishing", uids, versions, 4001, args.batches)
    rows = rows_of(table)
    for label, opponents in scopes():
        print(f"\n{label}: per match, Finishing 5 and 20, effect ±95%")
        for name, value in VALUES.items():
            effects = []
            for uid in uids:
                (low, low_se), (high, high_se) = (cell(rows, "finishing", uid, v, value, opponents) for v in versions)
                effects.append((high - low, math.hypot(low_se, high_se)))
                print(f"  {name:<16} {STRIKERS[uid]:<8} {low:+.3f} {high:+.3f}  {high - low:+.3f} ± {1.96 * effects[-1][1]:.3f}")
            gap, se = effects[0][0] - effects[1][0], math.hypot(effects[0][1], effects[1][1])
            print(f"  {'':<16} Haaland's effect - Pearce's: {gap:+.3f} ± {1.96 * se:.3f}, p = {p_value(gap / se):.4f}")


def swap(args):
    table = RESULTS / "swap.csv"
    uids = (29179241, 85139014)
    pearce = load(rw.RESULTS / OPPONENTS[0] / "fixture.json")
    name = f"home.player[{SLOT}].traits"
    traits = next(x for x in pearce["fields"] if x.get("name") == name)

    def swap_traits(fixture):
        next(x for x in fixture["fields"] if x.get("name") == name).update(traits)

    versions = {
        "none": lambda fixture: None,
        "traits": swap_traits,
        **{a: lambda fixture, a=a: rw.ratings_of(fixture, SLOT).update({a: rw.ratings_of(pearce, SLOT)[a]})
           for a in ("composure", "heading", "technique", "balance")},
        # Pearce's Heading is close to Haaland's and above Mbappé's, so also try a low one
        "heading 5": lambda fixture: rw.ratings_of(fixture, SLOT).update(heading=25),
    }
    play_versions(table, "swap", uids, versions, 6001, args.batches)
    rows = rows_of(table)
    for label, opponents in scopes():
        print(f"\n{label}: per match, as he is, then the change with Pearce's value ±95%")
        for metric, value in VALUES.items():
            for uid in uids:
                base, base_se = cell(rows, "swap", uid, "none", value, opponents)
                line = f"  {metric:<16} {STRIKERS[uid]:<8} {base:+.3f}"
                for version in [v for v in versions if v != "none" and any(r["swap"] == v for r in rows)]:
                    mean, se = cell(rows, "swap", uid, version, value, opponents)
                    change, se = mean - base, math.hypot(se, base_se)
                    line += f"   {version} {change:+.3f} ± {1.96 * se:.3f} (p = {p_value(change / se):.4f})"
                print(line)


def penalties(args):
    table = RESULTS / "penalties.csv"
    uids = (29179241, 85139014, BASELINE)

    def swapped(fixture):
        ratings = rw.ratings_of(fixture, SLOT)
        ratings["penalty_taking"] = 7 if ratings["penalty_taking"] > 50 else 90

    play_versions(table, "penalty_taking", uids, {"swapped": swapped}, 6001, args.batches)
    rows, own = rows_of(table), rows_of(RESULTS / "swap.csv")
    own += [{**r, "swap": "none"} for r in rows_of(RESULTS / "batches.csv") if int(r["uid"]) == BASELINE]
    for label, opponents in scopes():
        print(f"\n{label}: per match, as he is, then the change with Penalty Taking swapped ±95%")
        for metric, value in VALUES.items():
            for uid in uids:
                base, base_se = cell(own, "swap", uid, "none", value, opponents)
                mean, se = cell(rows, "penalty_taking", uid, "swapped", value, opponents)
                change, se = mean - base, math.hypot(se, base_se)
                print(f"  {metric:<16} {STRIKERS[uid]:<8} {base:+.3f}   {change:+.3f} ± {1.96 * se:.3f} (p = {p_value(change / se):.4f})")


def fresh(args):
    fixture = load(rw.RESULTS / OPPONENTS[0] / "fixture.json")
    weights = player_score.ROLES["AF"]
    ours = [rw.ratings_of(fixture, i)["penalty_taking"] for i in range(11) if i != SLOT]
    path = RESULTS / "fresh-predictions.csv"
    if not path.is_file():
        base = player_score.score(rw.ratings_of(fixture, SLOT), weights)[0]
        predictions = []
        for uid in (*FRESH, LAUTARO):
            for opponent in OPPONENTS:
                make_fixture(rw.find_fm24ctl(), opponent, uid)  # exports the player first
            ratings = player_score.load_ratings(str(RESULTS / "players" / f"{uid}.json"))[0]
            taker = ratings["penalty_taking"] > max(ours)
            predictions.append({"uid": uid, "player": NAMES[uid], "gain": round(player_score.score(ratings, weights)[0] - base, 4),
                                "own_goals": round(player_score.own_goals(ratings, "AF", taker), 4), "taker": int(taker)})
        for row in predictions:
            append(path, row)

    def morale(value):
        def edit(fixture):
            next(x for x in fixture["fields"] if x.get("name") == f"home.player[{SLOT}].morale")["u8"] = value
        return edit

    table = RESULTS / "fresh.csv"
    play_versions(table, "morale", (*FRESH, LAUTARO), {"18": morale(18), "2": morale(2)}, 2001, args.batches,
                  lambda uid, version: version == "18" or uid == TONEY)
    rows = rows_of(table)
    before = [{**r, "morale": "run"} for r in rows_of(RESULTS / "batches.csv")]
    predicted = {int(r["uid"]): r for r in rows_of(path)}
    for label, opponents in scopes()[:1]:  # the predictions are for the mean of the opponents
        base, base_se = cell(before, "morale", BASELINE, "run", outcome, opponents)
        print(f"\n{label}: gain over Pearce per match ±95%, and predicted; own goals, and predicted")
        misses, goal_misses = [], []
        for uid in FRESH:
            mean, se = cell(rows, "morale", uid, "18", outcome, opponents)
            goals = cell(rows, "morale", uid, "18", VALUES["own goals"], opponents)[0]
            gain, se = mean - base, math.hypot(se, base_se)
            misses.append(gain - float(predicted[uid]["gain"]))
            goal_misses.append(goals - float(predicted[uid]["own_goals"]))
            print(f"  {NAMES[uid]:<10} {gain:+.3f} ± {1.96 * se:.3f}  {float(predicted[uid]['gain']):+.3f}  miss {misses[-1]:+.3f}"
                  f"   {goals:.3f}  {float(predicted[uid]['own_goals']):.3f}  miss {goal_misses[-1]:+.3f}")
        gains = [m + float(predicted[u]["gain"]) for m, u in zip(misses, FRESH)]
        print(f"  mean miss {statistics.mean(misses):+.3f}, RMS {math.sqrt(statistics.mean(m * m for m in misses)):.3f}, "
              f"correlation {statistics.correlation(gains, [float(predicted[u]['gain']) for u in FRESH]):.2f}; "
              f"own goals: mean {statistics.mean(goal_misses):+.3f}, RMS {math.sqrt(statistics.mean(m * m for m in goal_misses)):.3f}")
        for uid, low in ((TONEY, (rows, "2")), (LAUTARO, (before, "run"))):
            for metric, value in {"outcome": outcome, **VALUES}.items():
                (high, high_se), (mean, se) = cell(rows, "morale", uid, "18", value, opponents), cell(low[0], "morale", uid, low[1], value, opponents)
                se = math.hypot(se, high_se)
                print(f"  {NAMES[uid]:<8} morale 18 - {'2' if uid == TONEY else '13'}: {metric:<16} {high - mean:+.3f} ± {1.96 * se:.3f} (p = {p_value((high - mean) / se):.4f})")


def replay_baseline():
    before = {r["opponent"]: r for r in rows_of(RESULTS / "batches.csv") if (int(r["uid"]), r["batch"]) == (BASELINE, "0")}
    variant = RESULTS / "replay.json"
    for opponent in OPPONENTS:
        variant.write_bytes((rw.RESULTS / opponent / "fixture.json").read_bytes())
        row = rw.play(rw.find_fm24ctl(), variant, f"2001-{2000 + BATCH}", BATCH, BASELINE, "--keep-build", stats=STATS)
        changed = {k: (before[opponent][k], str(v)) for k, v in row.items() if before[opponent][k] != str(v)}
        if changed:
            raise SystemExit(f"{opponent}: the replay differs from `run` (before, now): {changed}")
        print(f"{opponent}: replay identical", flush=True)
    variant.unlink()


def ranking(args):
    global RESULTS
    if args.batches:
        replay_baseline()
    before = [{**r, "morale": "run"} for r in rows_of(RESULTS / "batches.csv")]
    RESULTS = RESULTS / "ranking-check"

    def morale(fixture):
        next(x for x in fixture["fields"] if x.get("name") == f"home.player[{SLOT}].morale")["u8"] = 18

    table = RESULTS / "ranking.csv"
    play_versions(table, "morale", (*FAST, *AERIAL), {"18": morale}, 2001, args.batches)
    rows = rows_of(table)
    predicted = {int(r["uid"]): r for r in rows_of(RESULTS / "predictions.csv")}
    base, base_se = cell(before, "morale", BASELINE, "run", outcome, OPPONENTS)
    result = {u: cell(rows, "morale", u, "18", outcome, OPPONENTS) for u in predicted}
    models = ("v3", "speed_x_dribbling")
    print(f"gain over Pearce per match ±95%, then each prediction and its miss ({', '.join(models)})")
    for uid in sorted(result, key=lambda u: -result[u][0]):
        gain = result[uid][0] - base
        print(f"  {NAMES[uid]:<14} {gain:+.3f} ± {1.96 * math.hypot(result[uid][1], base_se):.3f}  "
              + "  ".join(f"{float(predicted[uid][m]):+.3f} ({gain - float(predicted[uid][m]):+.3f})" for m in models))

    def contrast(value):
        return statistics.mean(map(value, FAST)) - statistics.mean(map(value, AERIAL))

    se = math.hypot(*(result[u][1] / len(FAST) for u in FAST), *(result[u][1] / len(AERIAL) for u in AERIAL))
    print(f"fast dribblers - the other five: {contrast(lambda u: result[u][0]):+.3f} ± {1.96 * se:.3f}; predicted "
          + ", ".join(f"{m} {contrast(lambda u: float(predicted[u][m])):+.3f}" for m in models))


def outcome(row):
    return float(row["xg_for"]) - float(row["xg_against"]) + float(row["goals"]) - float(row["xg"])


def goal_difference(row):
    return float(row["goals_for"]) - float(row["goals_against"])


def estimate(batches, value):
    """{uid: (mean, se)}; batches is {opponent: {uid: [row]}}, the opponents weigh the same."""
    result = {}
    for uid in STRIKERS:
        means, variances = [], []
        for table in batches.values():
            # every striker's batches vary alike, so pool the variance for a steadier error
            variance = statistics.mean(statistics.variance([value(r) for r in rows]) for rows in table.values())
            means.append(statistics.mean(value(r) for r in table[uid]))
            variances.append(variance / len(table[uid]))
        result[uid] = (statistics.mean(means), math.sqrt(sum(variances)) / len(means))
    return result


def holm(p_values):
    """Holm-adjusted p-values, in the order given."""
    adjusted, worst = [0.0] * len(p_values), 0.0
    for rank, i in enumerate(sorted(range(len(p_values)), key=p_values.__getitem__)):
        worst = max(worst, min(1.0, (len(p_values) - rank) * p_values[i]))
        adjusted[i] = worst
    return adjusted


def p_value(z):
    return math.erfc(abs(z) / math.sqrt(2))


def report(_args):
    assert all(abs(a - b) < 1e-12 for a, b in zip(holm([0.01, 0.04, 0.03]), [0.03, 0.06, 0.06]))
    batches = {o: {uid: [] for uid in STRIKERS} for o in OPPONENTS}
    for r in rows_of(RESULTS / "batches.csv"):
        batches[r["opponent"]][int(r["uid"])].append(r)
    table = rows_of(rw.RESULTS / "weights.csv")
    fitted = {o: ({r["attribute"]: float(r[f"weight_{o}"]) for r in table},
                  {r["attribute"]: float(r[f"se_{o}"]) for r in table}) for o in OPPONENTS}
    fitted["all three"] = player_score.ROLES["AF"], {r["attribute"]: float(r["se"]) for r in table}
    weights, errors = fitted["all three"]
    fixture = load(rw.RESULTS / OPPONENTS[0] / "fixture.json")
    shown = {}
    for uid in STRIKERS:
        ratings = (rw.ratings_of(fixture, SLOT) if uid == BASELINE
                   else player_score.load_ratings(str(RESULTS / "players" / f"{uid}.json"))[0])
        shown[uid] = {a: player_score.shown(ratings, a) for a in rw.VARIED}

    def lead(uid, name):  # over the baseline
        return rw.term(shown[uid], name) - rw.term(shown[BASELINE], name)

    def predict(uid, terms=rw.TERMS):  # with the weights of the opponent being reported
        return sum(weights[t] * lead(uid, t) for t in terms)

    for label, part in [("all three", batches), *((o, {o: batches[o]}) for o in OPPONENTS)]:
        weights, errors = fitted[label]
        result, goals = estimate(part, outcome), estimate(part, goal_difference)
        base, base_se = result[BASELINE]
        print(f"\n{label}: gain over {STRIKERS[BASELINE]} per match (his own: {base:+.3f}), {[len(t[BASELINE]) for t in part.values()]} batches of {BATCH}")
        print(f"{'player':<12} {'measured':>9} {'±95%':>6} {'predicted':>9} {'±95%':>6} {'top 3':>7} {'miss':>7} {'p':>7}  {'goal diff':>9}")
        for uid in sorted(STRIKERS, key=lambda u: -result[u][0]):
            if uid == BASELINE:
                continue
            gain, se = result[uid][0] - base, math.hypot(result[uid][1], base_se)
            # the design draws attributes independently, so the weights' errors are treated as independent
            prediction_se = math.sqrt(sum((errors[t] * lead(uid, t)) ** 2 for t in rw.TERMS))
            miss = gain - predict(uid)
            print(f"{STRIKERS[uid]:<12} {gain:+9.3f} {1.96 * se:6.3f} {predict(uid):+9.3f} {1.96 * prediction_se:6.3f} "
                  f"{predict(uid, TOP3):+7.3f} {miss:+7.3f} {p_value(miss / math.hypot(se, prediction_se)):7.4f}  {goals[uid][0] - goals[BASELINE][0]:+9.3f}")
        pairs = list(itertools.combinations(sorted(STRIKERS, key=lambda u: -result[u][0]), 2))
        adjusted = holm([p_value((result[a][0] - result[b][0]) / math.hypot(result[a][1], result[b][1])) for a, b in pairs])
        ties = [f"{STRIKERS[a]}-{STRIKERS[b]}" for (a, b), p in zip(pairs, adjusted) if p >= 0.05]
        print(f"pairs not separated (Holm, 5%): {', '.join(ties) or 'none'} ({len(ties)} of {len(pairs)})")
        stars = [u for u in STRIKERS if u != BASELINE]
        measured = [result[u][0] for u in stars]
        print("correlation with measured, 7 strikers: "
              f"all weights {statistics.correlation([predict(u) for u in stars], measured):.2f}, "
              f"top 3 {statistics.correlation([predict(u, TOP3) for u in stars], measured):.2f}")
    print("\nown goals per match, measured and predicted (the real strikers as penalty takers)")
    for uid in STRIKERS:
        ratings = (rw.ratings_of(fixture, SLOT) if uid == BASELINE
                   else player_score.load_ratings(str(RESULTS / "players" / f"{uid}.json"))[0])
        measured = statistics.mean(statistics.mean(float(r["goals"]) for r in batches[o][uid]) for o in OPPONENTS)
        print(f"{STRIKERS[uid]:<12} {measured:6.3f} {player_score.own_goals(ratings, 'AF', uid != BASELINE):6.3f}")
    print("\nper match, mean of the opponents")
    columns = ("minutes", "rating", "goals", "xg", "xa", "assists", "shots", *STATS)
    print(f"{'player':<12} {'g-xg':>6} " + " ".join(f"{c[:8]:>8}" for c in columns))
    for uid in STRIKERS:
        mean = lambda value: statistics.mean(statistics.mean(value(r) for r in batches[o][uid]) for o in OPPONENTS)
        print(f"{STRIKERS[uid]:<12} {mean(lambda r: float(r['goals']) - float(r['xg'])):+6.3f} "
              + " ".join(f"{mean(lambda r: float(r[c])):8.2f}" for c in columns))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="mode", required=True)
    sub.add_parser("run").add_argument("--batches", type=int, default=20, help="per striker and opponent, 100 matches each")
    sub.add_parser("check").add_argument("--profiles", type=int, default=40)
    sub.add_parser("report")
    sub.add_parser("finishing").add_argument("--batches", type=int, default=20, help="per variant and opponent, 100 matches each")
    sub.add_parser("swap").add_argument("--batches", type=int, default=20, help="per version and opponent, 100 matches each")
    sub.add_parser("penalties").add_argument("--batches", type=int, default=20, help="per player and opponent, 100 matches each")
    sub.add_parser("fresh").add_argument("--batches", type=int, default=10, help="per player and opponent, 100 matches each")
    sub.add_parser("ranking").add_argument("--batches", type=int, default=20, help="per player and opponent, 100 matches each")
    args = parser.parse_args()
    {"run": run, "check": check, "report": report, "finishing": finishing, "swap": swap, "penalties": penalties, "fresh": fresh, "ranking": ranking}[args.mode](args)


if __name__ == "__main__":
    sys.exit(main())
