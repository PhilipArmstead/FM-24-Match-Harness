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
    python -I ../tools/experiments/af_strikers.py transplant
    python -I ../tools/experiments/af_strikers.py groups
    python -I ../tools/experiments/af_strikers.py split
    python -I ../tools/experiments/af_strikers.py bigmatch
    python -I ../tools/experiments/af_strikers.py fullcopy
    python -I ../tools/experiments/af_strikers.py extremes --attributes stamina anticipation --table extremes
    python -I ../tools/experiments/af_strikers.py fair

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

transplant: are the 34 varied attributes enough to explain the best strikers? Plays Pearce with
those of Mbappé (the ranking version), Osimhen and Haaland, all else his own, on seeds from 2001.
Saves both predictions (transplant-predictions.csv, never rewritten): the real striker's measured
gain, and v3's. Same replay check and resuming.

groups: what else makes Mbappé and Osimhen better than that? Plays the `transplant` Pearce with one
group of their other values added (GROUPS), on the same seeds, and compares with `transplant`.
Same replay check and resuming.

split: the same with the "hidden" group split in four (SPLITS), in split.csv.

bigmatch: which of Important Matches and Pressure matters? Plays Pearce with each at 5 and at 20,
the other his own, on seeds from 2001, then prints each 5 -> 20 effect. Same replay check and resuming.

extremes: bigmatch for any --attributes (ratings, or pressure), into <--table>.csv; with --donor,
on the `transplant` Pearce with that striker's 34 attributes instead of Pearce as he is; --values for
other levels than 5 and 20, e.g. `--attributes pos_st --values 15 20 --table striker-rating`.

fullcopy: groups with all four groups at once: everything but traits, morale, Penalty Taking and the
person ID. Does Pearce then match the real striker?

teammates: does the order hold with elite team-mates? Pearce and 11 tested strikers (MATES) as the AF
with Man City's best natural player in each other slot (CITY; each keeps the slot's familiarity and
takes the replaced man's condition, sharpness, fatigue and morale), against Arsenal only, morale 18.
Compares with their earlier Arsenal results with Warrington team-mates and with v4. Same replay check.

fair: test D2, a fair test of v3 and the forum formulas on 10 strikers never played before (FAIR,
from the newer save's files in ranking-check/analysis/new, copied to fair/players). Saves every
prediction first (fair/predictions.csv, never rewritten): v3's gain and own goals, and the raw
scores of PL 3.1's match part and the FM27 ST weights, which are put on a line fitted to the 27
earlier results. Plays them at morale 18 like `ranking`, with the same replay check and resuming.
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

# The Advanced Forward weights adopted until 2026-12-27 (v3; v4 is v3 with player_score's bend). Every report here and under
# results/ that says "adopted" or "v3" means these, not player_score.ROLES["AF"], which has been refitted since.
AF_V3 = {
    "acceleration": 0.02325, "leap": 0.02132, "pace": 0.01721, "strength": 0.00716, "work_rate": 0.00534,
    "balance": 0.00485, "heading": 0.00438, "first_touch": 0.00405, "anticipation": 0.00382,
    "concentration": 0.00333, "agility": 0.00323, "consistency": 0.00319, "determination": 0.00268,
    "dribbling": 0.00260, "stamina": 0.00248, "technique": 0.00208, "crossing": 0.00203, "positioning": 0.00189,
    "flair": 0.00177, "bravery": 0.00148, "heading*leap": 0.00141, "weak_foot": 0.00138, "tackling": 0.00119,
    "aggression": 0.00113, "composure": 0.00110, "vision": 0.00087, "dirtiness": 0.00067, "long_shots": 0.00035,
    "teamwork": 0.00024, "passing": -0.00014, "marking": -0.00087, "off_the_ball": -0.00101, "decisions": -0.00173,
    "finishing": 0.0057,
}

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
FAIR = {
    48043873: "Kolo Muani",
    93070286: "Isak",
    28100266: "Rashford",
    19306929: "Rodrygo",
    14183207: "Julián Álvarez",
    85071175: "Ben Yedder",
    43010773: "Immobile",
    86047798: "Franklin González",
    2000298715: "Mikey Moore",
    2000207486: "Andrés González",
}
NAMES = STRIKERS | FRESH | FAST | AERIAL | FAIR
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
        predicted = [sum(w * rw.term(rw.profile(i), t) for t, w in AF_V3.items()) for i in kept]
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
    weights = AF_V3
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


def forum_inputs(fields, prefix=""):
    """Shown values by name, the personality 1-20 ones included, for the forum formulas."""
    g = {x["name"][len(prefix):]: x for x in fields if x.get("name", "").startswith(prefix)}
    q = {k: v / 5 for k, v in g["ratings"]["u8map"].items()}
    q.update({k.removeprefix("personality."): float(g[k]["u8"]) for k in g if k.startswith("personality.")})
    return q


def curve(points):
    points = sorted(points.items())

    def value(x):
        x = min(20, max(1, x))
        for (x0, y0), (x1, y1) in zip(points, points[1:]):
            if x <= x1:
                return (y0 + (y1 - y0) * (x - x0) / (x1 - x0)) / 100
    return value


# FM27 ST weights (fm27666), without their professionalism and sportsmanship terms, which were held at Pearce's
FM27 = {k: (w, curve(p)) for k, (w, p) in {
    "pace": (100, {1: 0, 4: 17, 8: 39, 12: 64, 16: 85, 20: 100}), "acceleration": (92, {1: 0, 4: 15, 8: 38, 12: 61, 16: 81, 20: 100}),
    "jumping_reach": (79, {1: 0, 4: 5, 8: 17, 12: 41, 16: 67, 20: 100}), "anticipation": (46, {1: 0, 4: 14, 8: 46, 12: 59, 16: 86, 20: 100}),
    "stamina": (43, {1: 0, 4: 21, 8: 41, 12: 56, 16: 89, 20: 100}), "finishing": (37, {1: 0, 4: 10, 8: 17, 12: 42, 16: 76, 20: 100}),
    "balance": (32, {1: 0, 4: 0, 8: 34, 12: 54, 16: 73, 20: 100}), "strength": (30, {1: 0, 4: 6, 8: 46, 12: 61, 16: 100, 20: 100}),
    "concentration": (23, {1: 0, 4: 9, 8: 30, 12: 53, 16: 75, 20: 100}), "dribbling": (20, {1: 0, 4: 24, 8: 45, 12: 56, 16: 98, 20: 100}),
    "pressure": (16, {1: 0, 4: 54, 8: 66, 12: 78, 16: 99, 20: 100}), "consistency": (14, {1: 0, 4: 8, 8: 43, 12: 53, 16: 79, 20: 100}),
    "agility": (10, {1: 0, 4: 15, 8: 71, 12: 84, 16: 98, 20: 100}), "work_rate": (10, {1: 0, 2: 27, 3: 54, 4: 81, 6: 91, 8: 98, 9: 100, 20: 100}),
    "weak": (7, {1: 0, 4: 5, 6: 26, 8: 48, 10: 74, 11: 87, 12: 100, 20: 100})}.items()}


def forum_scores(q):
    """{formula: raw score}; scales differ, so they are compared through a fitted line."""
    pl31 = (rw.ROOT / "results" / "af_strikers" / "ranking-check" / "analysis" / "pl31-match-only.txt").read_text(encoding="utf-8").strip()
    z = {**q, "weak": min(q["left_foot"], q["right_foot"])}
    fm27 = sum(w * c(z[k]) for k, (w, c) in FM27.items()) + 13.5 * FM27["pace"][1](z["pace"]) * FM27["acceleration"][1](z["acceleration"])
    return {"pl31": eval(pl31.replace("^", "**"), {}, dict(q)), "fm27": fm27}


def earlier27(before):
    """[(gain over Pearce, forum inputs)] for the 27 earlier results, as in the comparison with the forum formulas."""
    base = cell(before, "morale", BASELINE, "run", outcome, OPPONENTS)[0]
    ranking_dir = RESULTS / "ranking-check"
    sets = [(STRIKERS, before, "run", RESULTS),
            (FRESH, rows_of(RESULTS / "fresh.csv"), "18", RESULTS),
            ({**FAST, **AERIAL}, rows_of(ranking_dir / "ranking.csv"), "18", ranking_dir)]
    return [(cell(rows, "morale", uid, version, outcome, OPPONENTS)[0] - base,
             forum_inputs(load(folder / "players" / f"{uid}.json")["fields"]))
            for uids, rows, version, folder in sets for uid in uids if uid != BASELINE]


def fair(args):
    global RESULTS
    if args.batches:
        replay_baseline()
    before = [{**r, "morale": "run"} for r in rows_of(RESULTS / "batches.csv")]
    old = earlier27(before)
    assert len(old) == 27, len(old)
    fixture = load(rw.RESULTS / OPPONENTS[0] / "fixture.json")
    pearce = forum_scores(forum_inputs(fixture["fields"], f"home.player[{SLOT}]."))
    source = RESULTS / "ranking-check" / "analysis" / "new"
    RESULTS = RESULTS / "fair"
    path = RESULTS / "predictions.csv"
    if not path.is_file():
        (RESULTS / "players").mkdir(parents=True, exist_ok=True)
        weights = AF_V3
        base = player_score.score(rw.ratings_of(fixture, SLOT), weights)[0]
        ours = max(rw.ratings_of(fixture, i)["penalty_taking"] for i in range(11) if i != SLOT)
        for uid in FAIR:
            target = RESULTS / "players" / f"{uid}.json"
            if not target.is_file():
                target.write_bytes((source / f"{uid}.json").read_bytes())
            ratings = player_score.load_ratings(str(target))[0]
            taker = ratings["penalty_taking"] > ours
            scores = forum_scores(forum_inputs(load(target)["fields"]))
            append(path, {"uid": uid, "player": FAIR[uid], "v3": round(player_score.score(ratings, weights)[0] - base, 4),
                          "own_goals": round(player_score.own_goals(ratings, "AF", taker), 4), "taker": int(taker),
                          **{f: round(scores[f] - pearce[f], 4) for f in scores}})

    def morale(fixture):
        next(x for x in fixture["fields"] if x.get("name") == f"home.player[{SLOT}].morale")["u8"] = 18

    table = RESULTS / "fair.csv"
    play_versions(table, "morale", FAIR, {"18": morale}, 2001, args.batches)
    rows = rows_of(table)
    if not rows:
        return
    predicted = {int(r["uid"]): r for r in rows_of(path)}
    base, base_se = cell(before, "morale", BASELINE, "run", outcome, OPPONENTS)
    lines = {f: statistics.linear_regression([forum_scores(q)[f] - pearce[f] for _, q in old], [g for g, _ in old]) for f in pearce}
    v3_line = statistics.linear_regression([player_score.score({k: v * 5 for k, v in q.items()}, AF_V3)[0]
                                            - player_score.score(rw.ratings_of(fixture, SLOT), AF_V3)[0] for _, q in old],
                                           [g for g, _ in old])
    models = {"v3": lambda p: float(p["v3"]),
              "v3 line": lambda p: v3_line.intercept + v3_line.slope * float(p["v3"]),
              **{f"{f} line": (lambda f: lambda p: lines[f].intercept + lines[f].slope * float(p[f]))(f) for f in lines}}
    batches = len({r["batch"] for r in rows})
    print(f"\n{batches} rounds; gain over Pearce per match ±95%, then each prediction and its miss ({', '.join(models)}); own goals and v3's")
    gains, goals = {}, {}
    for uid in FAIR:
        mean, se = cell(rows, "morale", uid, "18", outcome, OPPONENTS)
        gains[uid] = mean - base
        goals[uid] = cell(rows, "morale", uid, "18", VALUES["own goals"], OPPONENTS)[0]
        p = predicted[uid]
        print(f"  {FAIR[uid]:<18} {gains[uid]:+.3f} ± {1.96 * math.hypot(se, base_se):.3f}  "
              + "  ".join(f"{m(p):+.3f} ({gains[uid] - m(p):+.3f})" for m in models.values())
              + f"   {goals[uid]:.3f} {float(p['own_goals']):.3f}")
    print("summary: mean miss, RMS miss, correlation with the measured gains")
    for name, m in models.items():
        misses = [gains[u] - m(predicted[u]) for u in FAIR]
        print(f"  {name:<10} {statistics.mean(misses):+.3f}  {math.sqrt(statistics.mean(x * x for x in misses)):.3f}  "
              f"{statistics.correlation([m(predicted[u]) for u in FAIR], [gains[u] for u in FAIR]):.3f}")
    misses = [goals[u] - float(predicted[u]["own_goals"]) for u in FAIR]
    print(f"  own goals  {statistics.mean(misses):+.3f}  {math.sqrt(statistics.mean(x * x for x in misses)):.3f}")


def elite():
    """{name: (uid, player file, his own matches)}"""
    return {
        "Mbappé": (85139014, RESULTS / "ranking-check" / "players" / "85139014.json", RESULTS / "ranking-check" / "ranking.csv"),
        "Osimhen": (13158205, RESULTS / "players" / "13158205.json", RESULTS / "fresh.csv"),
        "Haaland": (29179241, RESULTS / "players" / "29179241.json", RESULTS / "batches.csv"),
    }


COPIED = [a for a in rw.VARIED if a != "weak_foot"] + ["left_foot", "right_foot"]


def transplant(args):
    donors = elite()
    ratings = {name: player_score.load_ratings(str(path))[0] for name, (_, path, _) in donors.items()}
    real = {name: [{**r, "donor": "real"} for r in rows_of(path) if int(r["uid"]) == uid and r.get("morale", "18") == "18"]
            for name, (uid, _, path) in donors.items()}
    pearce = [{**r, "donor": "real"} for r in rows_of(RESULTS / "batches.csv")]
    base, base_se = cell(pearce, "donor", BASELINE, "real", outcome, OPPONENTS)
    predictions = RESULTS / "transplant-predictions.csv"
    if not predictions.is_file():
        weights = AF_V3
        own = player_score.score(rw.ratings_of(load(rw.RESULTS / OPPONENTS[0] / "fixture.json"), SLOT), weights)[0]
        for name, (uid, _, _) in donors.items():
            append(predictions, {"donor": name, "enough": round(cell(real[name], "donor", uid, "real", outcome, OPPONENTS)[0] - base, 4),
                                 "v3": round(player_score.score(ratings[name], weights)[0] - own, 4)})
    if args.batches:
        replay_baseline()
    versions = {name: lambda fixture, name=name: rw.ratings_of(fixture, SLOT).update({a: ratings[name][a] for a in COPIED})
                for name in donors}
    table = RESULTS / "transplant.csv"
    play_versions(table, "donor", (BASELINE,), versions, 2001, args.batches)
    rows = rows_of(table)
    print("gain over Pearce per match ±95%; minus the real striker's; minus v3's prediction")
    for r in rows_of(predictions):
        name = r["donor"]
        mean, se = cell(rows, "donor", BASELINE, name, outcome, OPPONENTS)
        real_se = cell(real[name], "donor", donors[name][0], "real", outcome, OPPONENTS)[1]
        gain, gain_se = mean - base, math.hypot(se, base_se)
        print(f"  {name:<8} {gain:+.3f} ± {1.96 * gain_se:.3f}   {gain - float(r['enough']):+.3f} ± {1.96 * math.hypot(se, real_se):.3f}"
              f"   {gain - float(r['v3']):+.3f} ± {1.96 * gain_se:.3f}")
    print("per match, Pearce with his attributes minus the real striker ±95%")
    for metric, value in VALUES.items():
        line = f"  {metric:<16}"
        for name, (uid, _, _) in donors.items():
            (mean, se), (his, his_se) = cell(rows, "donor", BASELINE, name, value, OPPONENTS), cell(real[name], "donor", uid, "real", value, OPPONENTS)
            line += f"   {name} {mean - his:+.3f} ± {1.96 * math.hypot(se, his_se):.3f}"
        print(line)


HIDDEN = ("important_matches", "leadership", "versatility", "injury_proneness")
GROUPS = {  # name: (fields, ratings); traits, morale and Penalty Taking were ruled out before
    "hidden": (["personality." + p for p in ("ambition", "pressure", "professionalism", "loyalty", "sportsmanship",
                                             "temperament", "adaptability")], lambda a: a in HIDDEN),
    "body": (["height", "weight", "age"], lambda a: False),
    "status": (["current_ability", "home_reputation", "current_reputation", "world_reputation", "last_transfer_fee",
                "nationality"], lambda a: False),
    "positions": (["preferred_position"], lambda a: a not in (*COPIED, *HIDDEN, "penalty_taking")),  # and set pieces, goalkeeping
}


SPLITS = {  # the "hidden" group in four
    "big matches": (["personality.pressure"], lambda a: a == "important_matches"),
    "leadership": ([], lambda a: a == "leadership"),
    "personality": (["personality." + p for p in ("ambition", "professionalism", "loyalty", "sportsmanship", "temperament",
                                                  "adaptability")], lambda a: False),
    "versatility": ([], lambda a: a in ("versatility", "injury_proneness")),
}


def add_group(fixture, player, group):
    names, wanted = group
    source = {x["name"]: x for x in player["fields"] if "name" in x}
    target = {x["name"]: x for x in fixture["fields"] if "name" in x}
    for name in names:
        target[f"home.player[{SLOT}].{name}"].update({k: v for k, v in source[name].items() if k != "name"})
    rw.ratings_of(fixture, SLOT).update({a: v for a, v in source["ratings"]["u8map"].items() if wanted(a)})


FULL = {"all": ([n for names, _ in GROUPS.values() for n in names], lambda a: any(w(a) for _, w in GROUPS.values()))}


def groups(args, parts=GROUPS, name="groups"):
    donors = {name: elite()[name] for name in ("Mbappé", "Osimhen")}
    players = {name: load(path) for name, (_, path, _) in donors.items()}

    def edit(name, group):
        def apply(fixture):
            ratings = next(x["u8map"] for x in players[name]["fields"] if x.get("name") == "ratings")
            rw.ratings_of(fixture, SLOT).update({a: ratings[a] for a in COPIED})
            add_group(fixture, players[name], parts[group])
        return apply

    if args.batches:
        replay_baseline()
    table = RESULTS / f"{name}.csv"
    play_versions(table, "version", (BASELINE,), {f"{n} {g}": edit(n, g) for n in donors for g in parts}, 2001, args.batches)
    rows, without = rows_of(table), rows_of(RESULTS / "transplant.csv")
    for metric, value in {"outcome": outcome, **VALUES}.items():
        before = {n: cell(without, "donor", BASELINE, n, value, OPPONENTS) for n in donors}
        result = {}
        for g in parts:
            changes = [(m - before[n][0], math.hypot(se, before[n][1]))
                       for n in donors for m, se in [cell(rows, "version", BASELINE, f"{n} {g}", value, OPPONENTS)]]
            result[g] = [*changes, (statistics.mean(c for c, _ in changes), math.hypot(*(se for _, se in changes)) / len(changes))]
        adjusted = holm([p_value(r[-1][0] / r[-1][1]) for r in result.values()])
        print(f"{metric}: change from adding each part, per match ±95% ({', '.join(donors)}, mean; Holm p of the mean)")
        for (g, r), p in zip(result.items(), adjusted):
            print(f"  {g:<10}" + "".join(f"   {c:+.3f} ± {1.96 * se:.3f}" for c, se in r) + f"   p = {p:.4f}")


def bigmatch(args):
    extremes(argparse.Namespace(batches=args.batches, attributes=("important_matches", "pressure"), donor=None, table="bigmatch"))


def extremes(args):
    donor = load(elite()[args.donor][1]) if args.donor else None
    donor_ratings = donor and next(x["u8map"] for x in donor["fields"] if x.get("name") == "ratings")

    def set_to(attribute, value):
        def edit(fixture):
            if donor:
                rw.ratings_of(fixture, SLOT).update({a: donor_ratings[a] for a in COPIED})
            if attribute == "pressure":
                next(x for x in fixture["fields"] if x.get("name") == f"home.player[{SLOT}].personality.pressure")["u8"] = value
            else:  # position ratings are stored 1-20, the others 5-100
                rw.ratings_of(fixture, SLOT)[attribute] = value if attribute.startswith("pos_") else value * 5
        return edit

    attributes = args.attributes
    if args.batches:
        replay_baseline()
    table = RESULTS / f"{args.table}.csv"
    play_versions(table, "version", (BASELINE,), {f"{a} {v}": set_to(a, v) for a in attributes for v in args.values}, 2001, args.batches)
    rows = rows_of(table)
    low_v, high_v = args.values
    for label, opponents in scopes():
        print(f"\n{label}: per match, Pearce{' with ' + args.donor + chr(39) + 's 34' if args.donor else ''} with each at {low_v} and {high_v}, effect ±95% (per point: / {high_v - low_v})")
        for metric, value in {"outcome": outcome, **VALUES}.items():
            line = f"  {metric:<16}"
            for a in attributes:
                (low, low_se), (high, high_se) = (cell(rows, "version", BASELINE, f"{a} {v}", value, opponents) for v in args.values)
                se = math.hypot(low_se, high_se)
                line += f"   {a} {low:+.3f} {high:+.3f} {high - low:+.3f} ± {1.96 * se:.3f} (p = {p_value((high - low) / se):.4f})"
            print(line)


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
    fitted["all three"] = AF_V3, {r["attribute"]: float(r["se"]) for r in table}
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


# Man City's best natural player for each Warrington slot (home.player index), Haaland and Álvarez left out
# because they are tested as the AF. Slots: the user's 2026-12-16 line-up; [3] is Duerden in these fixtures.
CITY = {
    0: (55057659, "Ederson"),         # GK, Mee
    8: (24060473, "Gvardiol"),        # DL, Coulton
    1: (55070299, "Dias"),            # DC, Okedina
    3: (98031331, "Akanji"),          # DC, Duerden
    4: (2000098727, "Rico Lewis"),    # DR, Muwana
    2: (67217524, "Rodri"),           # DM, Tinubu
    7: (24016925, "Kovačić"),         # DM, Trueman
    5: (28108494, "Foden"),           # AML, Dawes
    10: (55041632, "Bernardo Silva"),  # AMR, Ashia
    6: (18106083, "Doku"),            # PF, Luamba
}
SLOT_POSITION = {0: "pos_gk", 8: "pos_dl", 1: "pos_dc", 3: "pos_dc", 4: "pos_dr", 2: "pos_dm", 7: "pos_dm", 5: "pos_aml", 10: "pos_amr", 6: "pos_st"}
MATES = {BASELINE: "Pearce", 29179241: "Haaland", 85139014: "Mbappé", 13158205: "Osimhen", 48043873: "Kolo Muani",
         719601: "Lewandowski", 93070286: "Isak", 29123128: "Calvert-Lewin", 28100266: "Rashford", 43010773: "Immobile",
         29125191: "Solanke", 2000207486: "Andrés González"}


def striker_file(uid):
    """The player file each striker was played from before, so the values are the same."""
    for group, folder in ((FAIR, RESULTS / "fair"), ({**FAST, **AERIAL}, RESULTS / "ranking-check"), ({**STRIKERS, **FRESH}, RESULTS)):
        if uid in group:
            return folder / "players" / f"{uid}.json"
    raise KeyError(uid)


def earlier_gain(uid, opponents):
    """The striker's gain over Pearce with Warrington team-mates, from the table he was first played in."""
    before = [{**r, "morale": "run"} for r in rows_of(RESULTS / "batches.csv")]
    base = cell(before, "morale", BASELINE, "run", outcome, opponents)[0]
    # the same order as striker_file: Mbappé and Lewandowski were played twice, the later time at morale 18
    for group, rows, version in ((FAIR, rows_of(RESULTS / "fair" / "fair.csv"), "18"),
                                 ({**FAST, **AERIAL}, rows_of(RESULTS / "ranking-check" / "ranking.csv"), "18"),
                                 (FRESH, rows_of(RESULTS / "fresh.csv"), "18"), (STRIKERS, before, "run")):
        if uid in group:
            return cell(rows, "morale", uid, version, outcome, opponents)[0] - base
    raise KeyError(uid)


def teammates(args):
    """Each MATES striker as the AF with CITY team-mates, against Arsenal only (replace-away needs the current fixture)."""
    folder = RESULTS / "teammates"
    (folder / "players").mkdir(parents=True, exist_ok=True)
    fm24ctl = rw.find_fm24ctl()
    base = folder / "Arsenal-city.json"
    if not base.is_file():
        fixture = load(rw.RESULTS / "Arsenal" / "fixture.json")
        fields = {x["name"]: x for x in fixture["fields"] if "name" in x}
        current = rw.RESULTS / "Arsenal" / "fixture.json"
        for index, (uid, name) in CITY.items():
            source = folder / "players" / f"{uid}.json"
            if not source.is_file():
                rw.fm24ctl_run(fm24ctl, "get-player", uid, source)
            player = load(source)
            own = {x["name"]: x for x in player["fields"] if "name" in x}
            rating = own["ratings"]["u8map"][SLOT_POSITION[index]]
            assert rating >= 15, f"{name} is rated {rating} at {SLOT_POSITION[index]}"
            for n in (*LEVELS, "morale"):  # as fit and as happy as the man he replaces
                key = next(k for k in own[n] if k != "name")
                own[n][key] = fields[f"home.player[{index}].{n}"][key]
            levelled = folder / "levelled.json"
            save(player, levelled)
            step = folder / f"step-{index}.json"
            rw.fm24ctl_run(fm24ctl, "inject-player", current, f"home.player[{index}]", levelled, step, "--allow-duplicate")
            if current.parent == folder:
                current.unlink()
            current = step
            print(f"slot {index}: {name} (rated {rating} at {SLOT_POSITION[index][4:].upper()})", flush=True)
        levelled.unlink()
        current.replace(base)
    if args.batches:
        replay_baseline()
    table = folder / "teammates.csv"
    done = {(int(r["uid"]), int(r["batch"])) for r in rows_of(table)}
    levels = {x["name"]: x["u16"] for x in load(base)["fields"] if x.get("name") in {f"home.player[{SLOT}].{n}" for n in LEVELS}}
    variant = folder / "variant.json"
    for batch, uid in itertools.product(range(args.batches), MATES):
        if (uid, batch) in done:
            continue
        if uid == BASELINE:
            variant.write_bytes(base.read_bytes())
        else:
            player = load(striker_file(uid))
            for x in player["fields"]:
                if x.get("name") in LEVELS:
                    x["u16"] = levels[f"home.player[{SLOT}].{x['name']}"]
            levelled = folder / "levelled.json"
            save(player, levelled)
            rw.fm24ctl_run(fm24ctl, "inject-player", base, f"home.player[{SLOT}]", levelled, variant, "--allow-duplicate")
            levelled.unlink()
        fixture = load(variant)
        next(x for x in fixture["fields"] if x.get("name") == f"home.player[{SLOT}].morale")["u8"] = 18
        save(fixture, variant)
        first = 2001 + batch * BATCH
        row = rw.play(fm24ctl, variant, f"{first}-{first + BATCH - 1}", BATCH, uid, "--keep-build", stats=STATS)
        append(table, {"opponent": "Arsenal", "uid": uid, "morale": "18", "batch": batch, **row})
        print(f"batch {batch} Arsenal {MATES[uid]} with City: {row['goals']} goals, {row['xg']} xG, outcome {outcome(row):+.3f}", flush=True)
    variant.unlink(missing_ok=True)
    rows = rows_of(table)
    if not rows:
        return
    weights, bend = AF_V3, player_score.BENDS["AF"]
    pearce_v4 = player_score.score(rw.ratings_of(load(base), SLOT), weights, bend)[0]
    base_gain, base_se = cell(rows, "morale", BASELINE, "18", outcome, ("Arsenal",))
    print(f"\n{len({r['batch'] for r in rows})} rounds against Arsenal; gain over Pearce per match ±95%: with City team-mates, "
          "with Warrington's (earlier, Arsenal only), and v4's prediction")
    city, warrington, v4 = {}, {}, {}
    for uid, name in MATES.items():
        if uid == BASELINE:
            continue
        mean, se = cell(rows, "morale", uid, "18", outcome, ("Arsenal",))
        city[uid] = mean - base_gain
        warrington[uid] = earlier_gain(uid, ("Arsenal",))
        ratings = next(x["u8map"] for x in load(striker_file(uid))["fields"] if x.get("name") == "ratings")
        v4[uid] = player_score.score(ratings, weights, bend)[0] - pearce_v4
        print(f"  {name:<16} {city[uid]:+.3f} ± {1.96 * math.hypot(se, base_se):.3f}   {warrington[uid]:+.3f}   {v4[uid]:+.3f}")
    print(f"  Pearce's own outcome per match: {base_gain:+.3f} with City team-mates")

    def ranks(x):
        order = sorted(x, key=x.get)
        return [order.index(u) for u in x]

    def agree(a, b, gap):
        pairs = [(u, w) for u, w in itertools.combinations(a, 2) if abs(a[u] - a[w]) > gap]
        return sum((a[u] - a[w]) * (b[u] - b[w]) > 0 for u, w in pairs), len(pairs)

    print("order: rank correlation, pairs > 0.10 apart (with City) in the same order")
    for label, other in (("v4", v4), ("Warrington team-mates", warrington)):
        ok, n = agree(city, other, 0.10)
        print(f"  City vs {label:<22} rho {statistics.correlation(ranks(city), ranks({u: other[u] for u in city})):.3f}, {ok} of {n}")
    line = statistics.linear_regression([warrington[u] for u in city], [city[u] for u in city])
    print(f"  scale: City gain = {line.intercept:+.3f} + {line.slope:.2f} x Warrington gain")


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
    sub.add_parser("transplant").add_argument("--batches", type=int, default=20, help="per donor and opponent, 100 matches each")
    sub.add_parser("groups").add_argument("--batches", type=int, default=20, help="per version and opponent, 100 matches each")
    sub.add_parser("split").add_argument("--batches", type=int, default=20, help="per version and opponent, 100 matches each")
    sub.add_parser("bigmatch").add_argument("--batches", type=int, default=20, help="per version and opponent, 100 matches each")
    sub.add_parser("fullcopy").add_argument("--batches", type=int, default=20, help="per version and opponent, 100 matches each")
    sub.add_parser("fair").add_argument("--batches", type=int, default=12, help="per player and opponent, 100 matches each")
    sub.add_parser("teammates").add_argument("--batches", type=int, default=36, help="per player, 100 matches each, against Arsenal")
    e = sub.add_parser("extremes")
    e.add_argument("--batches", type=int, default=20, help="per version and opponent, 100 matches each")
    e.add_argument("--attributes", nargs="+", required=True, help="ratings keys, or pressure")
    e.add_argument("--donor", choices=("Mbappé", "Osimhen", "Haaland"), help="start from Pearce with this striker's 34 attributes")
    e.add_argument("--table", required=True, help="results/af_strikers/<table>.csv")
    e.add_argument("--values", type=int, nargs=2, default=(5, 20), metavar=("LOW", "HIGH"), help="shown values (position ratings: 1-20 as stored)")
    args = parser.parse_args()
    {"run": run, "check": check, "report": report, "finishing": finishing, "swap": swap, "penalties": penalties, "fresh": fresh, "ranking": ranking, "transplant": transplant, "groups": groups, "split": lambda args: groups(args, SPLITS, "split"), "bigmatch": bigmatch, "extremes": extremes, "fair": fair, "teammates": teammates, "fullcopy": lambda args: groups(args, FULL, "fullcopy")}[args.mode](args)


if __name__ == "__main__":
    sys.exit(main())
