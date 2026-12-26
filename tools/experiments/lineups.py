"""Do the seven role formulas hold away from the tactic they were measured in? Line-ups of real players, all roles at once.

Run from bin/ with the main save loaded and FM24 idle:

    python -X utf8 -I ../tools/experiments/lineups.py prepare
    python ../tools/experiments/awake.py -X utf8 -I ../tools/experiments/lineups.py play
    python -X utf8 -I ../tools/experiments/lineups.py report

--scenario NAME (before the mode, default baseline) names the folder under results/role_weights/lineups/ with the
scenario's <opponent>/fixture.json. prepare makes the baseline's from the Attacking Midfielder's (4-2-3-1, Warrington
away); any other scenario's fixtures must be put there first. The players and predictions are the same in every scenario.
A tactic without an attacking midfielder in slot 6 tests the other six roles.

prepare (offline): picks 12 already exported players per role (all of them where only 12 were ever measured, otherwise
the 12 on whom the adopted formula and its rivals disagree most), and saves every formula's raw score to
lineups/predictions.csv, never rewritten. The copies that play have the Attacking Midfielder slot's condition,
sharpness and fatigue, morale 18 and position rating 20.

play: each line-up has one of the 12 in each slot of ROLES, the other four slots unchanged, for SEEDS. In a block of 12
line-ups against one opponent every player of every role plays once; the blocks take the opponents in turn, so a stopped
run stays balanced, and it resumes where it stopped. Replays an Attacking Midfielder design profile first and stops on
any difference.

report: least squares on all 84 players at once gives each player's worth against the others in his role, judged on
team xG difference + his goals - his xG (the goalkeeper: xG for - goals against). Formulas are judged on order: pairs
measured more than 0.10 apart in the right order, against what a perfect formula would get at this noise; and on the
scatter about a fitted line, with the chance that a rival's is really smaller than the adopted formula's.
"""

import argparse
import itertools
import math
import random
import statistics as st
import sys
import time
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import af_strikers as af
import am_players as amp
import bpd_players as bpd
import dm_players as dm
import fb_players as fbp
import gk_players as gkp
import if_players as ifp
import player_score as ps
import role_weights as rw

FOLDER = rw.RESULTS / "lineups"
OPPONENTS = ("Arsenal", "Leverkusen", "Woking")
SEEDS = "1-22"  # two rounds of the harness's 11 threads: as long as 20
BLOCKS = 30  # per opponent, 12 line-ups each
LEVELS = ("condition", "sharpness[0]", "sharpness[1]", "fatigue")
AF_PL31M = (rw.ROOT / "results/af_strikers/ranking-check/analysis/pl31-match-only.txt").read_text(encoding="utf-8").strip()

# role: (slot, position rating, folders of measured players, FM27 weights, FM27 synergy, PL 3.1 match-only, our own fit if
# it wasn't adopted). Slot 1 is the centre-back who goes up for set pieces; slot 7 takes no corners, unlike slot 2.
ROLES = {
    "GK": (0, "pos_gk", ("gk-sk/real", "gk-sk/new"), gkp.FM27_GK, 0, gkp.PL31M, None),
    "DC": (1, "pos_dc", ("bpd-defend/real/right", "bpd-defend/new/right"), bpd.FM27, bpd.FM27_SYNERGY, bpd.PL31M, None),
    "DM": (7, "pos_dm", ("dm-support/real",), dm.FM27_DM, dm.FM27_SYNERGY, dm.PL31M, None),
    "FB": (4, "pos_dr", ("fb-attack/real/right",), fbp.FM27, 12.5, fbp.PL31M, None),
    "IF": (10, "pos_amr", ("if-attack/real/right",), ifp.FM27, 12.5, ifp.PL31M, "if-attack/weights-fit.csv"),
    "AM": (6, "pos_amc", ("am-attack/real", "am-attack/new"), amp.FM27, amp.FM27_SYNERGY, None, "am-attack/weights.csv"),
    "AF": (9, "pos_st", ("../af_strikers", "../af_strikers/fair", "../af_strikers/ranking-check"),
           {k: w for k, (w, _) in af.FM27.items()}, 13.5, AF_PL31M, None),
}
NO_PLAN = 0x100  # manager flag: no Match Plan chosen, which lets the assistant make substitutions; the earlier roles had it clear
CAPTAINS = (111302, 96096)  # Trueman (slot 7, tested) and Jones (slot 3, fixed) in the captains list, by database index


def raw_scores(role, path):
    """{formula: score}; only the adopted formula and our own fit are in goals per match."""
    _, _, _, fm27, synergy, pl31m, own = ROLES[role]
    fields = af.load(path)["fields"]
    q = dm.inputs(fields)
    curves = {k: af.FM27[k][1] if k in af.FM27 else dm.LINE for k in {*fm27, "pace", "acceleration"}}
    out = {"adopted": ps.score(ps.load_ratings(path)[0], ps.ROLES[role], ps.BENDS.get(role))[0]}
    for name, c in (("fm27", curves), ("fm27_line", dict.fromkeys(curves, dm.LINE))):
        out[name] = sum(w * c[k](q[k]) for k, w in fm27.items()) + synergy * c["pace"](q["pace"]) * c["acceleration"](q["acceleration"])
    if pl31m:
        out["pl31m"] = eval(pl31m.replace("^", "**"), {}, dict(q))
    if own:
        shown = {**{a: q[a] for a in rw.VARIED if a != "weak_foot"}, "corners": q["corners"], "weak_foot": q["weak"]}
        out["own_fit"] = sum(float(r["weight"]) * rw.term(shown, r["attribute"]) for r in af.rows_of(rw.RESULTS / own))
    out["ca"] = next(x["u16"] for x in fields if x.get("name") == "current_ability")
    return out


def line_rms(x, y):
    """RMS of y about a line fitted on x."""
    line = st.linear_regression(x, y)
    return math.sqrt(st.fmean((b - line.intercept - line.slope * a) ** 2 for a, b in zip(x, y)))


def pick(scores):
    """The 12 of {uid: scores} on whom the adopted formula and its closest rival disagree most, its own spread kept wide."""
    if len(scores) == 12:
        return sorted(scores)
    rivals = [f for f in next(iter(scores.values())) if f not in ("adopted", "ca", "fm27_line" if "own_fit" in next(iter(scores.values())) else "")]
    scale = {f: st.pstdev(s[f] for s in scores.values()) for f in ("adopted", *rivals)}
    rng, best = random.Random("lineups"), None
    for _ in range(5000):
        chosen = rng.sample(sorted(scores), 12)
        x = [scores[u]["adopted"] for u in chosen]
        worth = min(line_rms(x, [scores[u][f] for u in chosen]) / scale[f] for f in rivals) * min(1, st.pstdev(x) / scale["adopted"])
        if best is None or worth > best[0]:
            best = worth, chosen
    return sorted(best[1])


def prepare(_args):
    predictions = FOLDER / "predictions.csv"
    if predictions.is_file():
        raise SystemExit(f"{predictions} exists; predictions are never rewritten")
    fixtures = {o: af.load(rw.RESULTS / "am-attack" / o / "fixture.json") for o in OPPONENTS}
    playing = {x["u32"] for f in fixtures.values() for x in f["fields"] if x.get("name", "").endswith(".person_uid")}
    for o, fixture in fixtures.items():
        fields = fixture["fields"]
        start = next(i for i, x in enumerate(fields) if x.get("name") == "away.manager.tactic.takers")
        assert fields[start + 1]["u32"] == 5, "the captains list has moved"
        first, second = (next(x for x in fields[start + 2:start + 12] if x.get("u32") == c) for c in CAPTAINS)
        first["u32"], second["u32"] = second["u32"], first["u32"]
        next(x for x in fields if x.get("name") == "away.manager")["u32"] &= ~NO_PLAN
        (FOLDER / "baseline" / o).mkdir(parents=True, exist_ok=True)
        af.save(fixture, FOLDER / "baseline" / o / "fixture.json")
    am = f"away.player[{ROLES['AM'][0]}]."
    levels = {n: next(x["u16"] for x in fixtures["Arsenal"]["fields"] if x.get("name") == am + n) for n in LEVELS}
    rows = []
    for role, (_, position, folders, *_) in ROLES.items():
        files = {int(p.stem): p for d in folders for p in sorted((rw.RESULTS / d / "players").glob("*.json"))}
        scores = {u: raw_scores(role, p) for u, p in files.items() if u not in playing}
        for uid in pick(scores):
            player = af.load(files[uid])
            for x in player["fields"]:
                if x["name"] in levels:
                    x["u16"] = levels[x["name"]]
                elif x["name"] == "morale":
                    x["u8"] = 18
                elif x["name"] == "ratings":
                    x["u8map"][position] = 20
            target = player_file(role, uid)
            target.parent.mkdir(parents=True, exist_ok=True)
            af.save(player, target)
            rows += [{"role": role, "uid": uid, "player": player["source"], "formula": f, "score": round(s, 6)} for f, s in scores[uid].items()]
    for r in rows:
        af.append(predictions, r)
    pools = pools_of(rows)
    assert all(len(p) == 12 for p in pools.values()) and len({u for p in pools.values() for u in p}) == 84
    for role, pool in pools.items():
        print(f"{role}: " + ", ".join(sorted(pool.values())))


def player_file(role, uid):
    return FOLDER / "players" / role / f"{uid}.json"


def pools_of(rows):
    pools = {role: {} for role in ROLES}
    for r in rows:
        pools[r["role"]][int(r["uid"])] = r["player"]
    return pools


def pools_in(folder, pools):
    """The pools of the roles that the scenario's tactic has."""
    slot = f"away.manager.tactic.plan[0].slot[{ROLES['AM'][0]}].position"
    position = next(x for x in af.load(folder / OPPONENTS[0] / "fixture.json")["fields"] if x.get("name") == slot)
    return pools if position["flags"] == ["AMC"] else {role: pool for role, pool in pools.items() if role != "AM"}


def block_of(pools, opponent, block):
    """12 line-ups {role: uid} in which every player of every role plays once."""
    rng = random.Random(f"lineups-{opponent}-{block}")
    columns = {role: rng.sample(sorted(pool), 12) for role, pool in pools.items()}
    return [{role: column[i] for role, column in columns.items()} for i in range(12)]


def build(fm24ctl, folder, opponent, lineup):
    """Injects the seven players into the scenario's fixture, one after another."""
    source = folder / opponent / "fixture.json"
    for i, (role, uid) in enumerate(lineup.items()):
        target = folder / f"variant-{i % 2}.json"  # reads one, writes the other
        rw.fm24ctl_run(fm24ctl, "inject-player", source, f"away.player[{ROLES[role][0]}]", player_file(role, uid), target)
        source = target
    return source


def check_build(path, lineup):
    """Stops unless every injected value is in its slot."""
    values = {x["name"]: x for x in af.load(path)["fields"] if x.get("name", "").startswith("away.player[")}
    for role, uid in lineup.items():
        for x in af.load(player_file(role, uid))["fields"]:
            there = values[f"away.player[{ROLES[role][0]}].{x['name']}"]
            wrong = [k for k in x if k in ("u8", "u16", "u32", "u64", "u8map") and there[k] != x[k]]
            if wrong:
                raise SystemExit(f"{path}: {role} {uid} {x['name']} wasn't injected")


def play(args):
    folder = FOLDER / args.scenario
    pools = pools_in(folder, pools_of(af.rows_of(FOLDER / "predictions.csv")))
    # the unprefixed columns are slot 6's: the attacking midfielder, or whoever the tactic has there
    slot6 = rw.uid_of(af.load(folder / OPPONENTS[0] / "fixture.json"), ROLES["AM"][0], "away")
    amp.configure()
    dm.replay_profile()
    fm24ctl = rw.find_fm24ctl()
    table = folder / "matches.csv"
    done = {(r["opponent"], int(r["block"]), int(r["lineup"])) for r in af.rows_of(table)}
    todo = [(b, o, i) for b, o, i in itertools.product(range(args.blocks), OPPONENTS, range(12)) if (o, b, i) not in done]
    started, checked = time.perf_counter(), set()
    for n, (b, o, i) in enumerate(todo, 1):
        lineup = block_of(pools, o, b)[i]
        path = build(fm24ctl, folder, o, lineup)
        if o not in checked:
            check_build(path, lineup)
            checked.add(o)
        row = rw.play(fm24ctl, path, SEEDS, rw.seed_count(SEEDS), lineup.get("AM", slot6), "--keep-build",
                      others={r: u for r, u in lineup.items() if r != "AM"}, side="away")
        af.append(table, {"opponent": o, "block": b, "lineup": i, **{f"uid_{r}": u for r, u in lineup.items()}, **row})
        print(f"block {b} {o} {i}: xGD {float(row['xg_for']) - float(row['xg_against']):+.2f} ({n}/{len(todo)}, {(time.perf_counter() - started) / n:.1f} s each)", flush=True)
    for path in folder.glob("variant-*.json"):
        path.unlink()


def outcome(row, role):
    if role == "GK":
        return float(row["xg_for"]) - float(row["goals_against"])
    p = "" if role == "AM" else f"{role}_"
    return float(row["xg_for"]) - float(row["xg_against"]) + float(row[p + "goals"]) - float(row[p + "xg"])


def estimate(rows, pools, role):
    """({uid: worth against the mean of the role's 12}, standard error of one player's), the other six roles held equal."""
    opponents = sorted({r["opponent"] for r in rows})
    columns = [(r, u) for r in pools for u in sorted(pools[r])[1:]]  # the first of each role is the reference
    index = {c: len(opponents) + i for i, c in enumerate(columns)}
    x = []
    for r in rows:
        line = [float(r["opponent"] == o) for o in opponents] + [0.0] * len(columns)
        for c in ((s, int(r[f"uid_{s}"])) for s in pools):
            if c in index:
                line[index[c]] = 1.0
        x.append(line)
    b, se, _ = rw.solve_ols(x, [outcome(r, role) for r in rows])
    first, *rest = sorted(pools[role])
    worth = {first: 0.0, **{u: b[index[role, u]] for u in rest}}
    mean = st.fmean(worth.values())
    # shortcut: a contrast's variance is split evenly between the two players, true while every player plays equally often
    return {u: w - mean for u, w in worth.items()}, st.fmean(se[index[role, u]] for u in rest) / math.sqrt(2)


def expected_order(predicted, measured, noise, predicted_noise=0.0, draws=2100):
    """(median, floor) share of clear pairs a perfect formula would order right at this noise. The floor is the 5%/7
    percentile, so that seven perfect formulas together fail in about one run in twenty."""
    line = st.linear_regression(predicted, measured)
    rng, shares = random.Random(1), []
    for _ in range(draws):
        truth = {i: line.slope * p for i, p in enumerate(predicted)}
        right, total = dm.ordered({i: t + rng.gauss(0, noise) for i, t in truth.items()},
                                  {i: t + rng.gauss(0, predicted_noise) if predicted_noise else t for i, t in truth.items()})
        shares.append(right / total if total else 1.0)
    shares.sort()
    return shares[draws // 2], shares[draws // (20 * len(ROLES))]


def earlier_am(uids):
    """{uid: gain over Ashia} measured one player at a time, and the mean standard error."""
    dm.OPPONENTS = OPPONENTS
    gains, errors = {}, []
    for folder in ("real", "new"):
        rows = af.rows_of(rw.RESULTS / "am-attack" / folder / "matches.csv")
        for uid in {r["uid"] for r in rows} & {str(u) for u in uids}:
            mean, se = dm.mean_se(rows, uid)
            gains[int(uid)] = mean - dm.mean_se(rows, "0")[0]
            errors.append(se)
    assert gains.keys() == set(uids)
    return gains, st.fmean(errors)


def report(args):
    rows = af.rows_of(FOLDER / args.scenario / "matches.csv")
    table = af.rows_of(FOLDER / "predictions.csv")
    pools = pools_in(FOLDER / args.scenario, pools_of(table))
    print(f"{args.scenario}: {len(rows)} line-ups of {rw.seed_count(SEEDS)} matches ({', '.join(f'{o} {sum(r['opponent'] == o for r in rows)}' for o in OPPONENTS)})")
    for role, pool in pools.items():
        worth, noise = estimate(rows, pools, role)
        uids = sorted(worth, key=lambda u: -worth[u])
        y = [worth[u] for u in uids]
        formulas = {}
        for r in table:
            if r["role"] == role:
                formulas.setdefault(r["formula"], {})[int(r["uid"])] = float(r["score"])
        slope = st.linear_regression([formulas["adopted"][u] for u in uids], y).slope
        print(f"== {role} == each ±{1.96 * noise:.3f}; the adopted formula's size holds at slope 1, measured {slope:.2f}")
        centre = st.fmean(formulas["adopted"].values())
        print("  " + ", ".join(f"{pool[u]} {worth[u]:+.3f} ({formulas['adopted'][u] - centre:+.3f})" for u in uids))
        rng = random.Random(1)
        draws = [[v + rng.gauss(0, noise) for v in y] for _ in range(1000)]
        adopted = [line_rms([formulas["adopted"][u] for u in uids], d) for d in draws]
        median, floor = expected_order([formulas["adopted"][u] for u in uids], y, noise)
        for f, s in formulas.items():
            x = [s[u] for u in uids]
            if f != "adopted" and line_rms(x, [formulas["adopted"][u] for u in uids]) < 1e-4:
                continue  # the adopted formula itself, on another scale
            right, total = dm.ordered(worth, s)
            better = "" if f == "adopted" else f"  smaller scatter than adopted in {sum(line_rms(x, d) < a for d, a in zip(draws, adopted)) / 10:.0f}% of redraws"
            print(f"  {f:<10} pairs {right}/{total}  rank r {st.correlation(x, y, method='ranked'):+.2f}  line RMS {line_rms(x, y):.3f}{better}")
        right, total = dm.ordered(worth, formulas["adopted"])
        print(f"  a perfect formula: {median:.0%} of clear pairs, floor {floor:.0%} -> adopted {'PASS' if total and right / total >= floor else 'FAIL'} on order")
        if role == "AM":
            before, before_noise = earlier_am(uids)
            x = [before[u] for u in uids]
            right, total = dm.ordered(worth, before)
            _, floor = expected_order(x, y, noise, before_noise)
            gap = [a - st.fmean(x) - b for a, b in zip(x, y)]
            print(f"  METHOD CHECK against the gains measured one at a time: pairs {right}/{total} (floor {floor:.0%}), "
                  f"slope {st.linear_regression(x, y).slope:.2f}, chi2 {sum(g * g for g in gap) / (noise ** 2 + before_noise ** 2):.1f} on 11 df (95% limit 19.7) "
                  f"-> {'PASS' if total and right / total >= floor else 'FAIL'} on order")


def self_test():
    pools = {role: {100 * k + i: "" for i in range(12)} for k, role in enumerate(ROLES)}
    block = block_of(pools, "Woking", 0)
    assert all(sorted(line[role] for line in block) == sorted(pools[role]) for role in pools)
    rng, rows = random.Random(1), []
    truth = {u: rng.gauss(0, 0.15) for pool in pools.values() for u in pool}
    for o, b in itertools.product(OPPONENTS, range(4)):
        for line in block_of(pools, o, b):
            total = sum(truth[u] for u in line.values()) + rng.gauss(0, 0.1) + (o == "Woking")
            rows.append({"opponent": o, **{f"uid_{r}": u for r, u in line.items()}, "xg_for": total, "xg_against": 0, "goals_against": 0,
                         **{f"{p}{k}": 0 for p in ("", *(f"{r}_" for r in ROLES if r != "AM")) for k in ("goals", "xg")}})
    for role in ("GK", "AF"):
        worth, noise = estimate(rows, pools, role)
        mean = st.fmean(truth[u] for u in pools[role])
        assert all(abs(worth[u] - truth[u] + mean) < 4 * noise for u in worth), role


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--scenario", default="baseline")
    sub = parser.add_subparsers(dest="mode", required=True)
    sub.add_parser("prepare")
    sub.add_parser("play").add_argument("--blocks", type=int, default=BLOCKS, help="per opponent, 12 line-ups each")
    sub.add_parser("report")
    args = parser.parse_args()
    self_test()
    {"prepare": prepare, "play": play, "report": report}[args.mode](args)


if __name__ == "__main__":
    sys.exit(main())
