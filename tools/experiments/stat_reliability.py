"""Could a player be judged by his statistics alone? Works from matches already played; needs no game.

    python -I tools/experiments/stat_reliability.py [--matches 38]

For each role, the real players' long-run statistics come from the role experiments' tables (a row is the mean of
100 matches, so the variance between rows x 100 is the variance of one match). Per statistic it prints:
- r_season: correlation expected between two seasons of --matches by the same players, all else unchanged;
- r_value: correlation of the long-run statistic (no noise) with the player's measured effect on the team;
- right_1, right_inf: share of pairs, at least GAP apart in effect, that the statistic puts in the right order after
  one season, and with no noise at all; close_1: right_1 for pairs GAP/2 to 1.5 GAP apart;
- pick: signing the best season out of 10 random players, the share of the possible gain (best - average) obtained.
Then: how far opponents and team-mates move a striker's statistics, and one season's swing for the statistics only
the captain runs kept.
"""

import argparse
import csv
import itertools
import math
import random
import statistics as st
from collections import defaultdict
from pathlib import Path

RESULTS = Path(__file__).resolve().parents[2] / "results"
BATCH, GAP = 100, 0.10
AF, RW = RESULTS / "af_strikers", RESULTS / "role_weights"
ROLES = {
    "AF": (AF / "fresh.csv", AF / "fair/fair.csv", AF / "ranking-check/ranking.csv"),
    "DM": (RW / "dm-support/real/matches.csv",),
    "BPD": (RW / "bpd-defend/new/right/matches.csv", RW / "bpd-defend/real/right/matches.csv"),
    "FB": (RW / "fb-attack/real/right/matches.csv",),
    "SK": (RW / "gk-sk/real/matches.csv", RW / "gk-sk/new/matches.csv"),
}
LOWER_IS_BETTER = {"goals_conceded", "possession_lost", "offsides"}
NOT_STATS = {"opponent", "uid", "batch", "morale", "minutes", "xg_for", "xg_against", "goals_for", "goals_against"}


def load(path):
    with path.open(encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))


def players_of(paths):
    """{(file, uid): {opponent: rows}}, each person once and at the usual morale."""
    players, seen = {}, set()
    for path in paths:
        groups = defaultdict(lambda: defaultdict(list))
        for r in load(path):
            if r.get("morale", "18") == "18":
                groups[r["uid"]][r["opponent"]].append(r)
        players |= {(path, uid): g for uid, g in groups.items() if uid not in seen}
        seen |= set(groups)
    return players


def summary(groups, value):
    """(long-run mean, variance of one match), the opponents weighing the same."""
    values = [[value(r) for r in rows] for rows in groups.values()]
    return st.mean(map(st.mean, values)), BATCH * st.mean(map(st.variance, values)), sum(map(len, values)) * BATCH


def order_right(effects, means, noise, low=GAP, high=math.inf):
    """Mean chance that a statistic with this noise variance orders a pair as their effects do."""
    pairs = [(i, j) for i, j in itertools.permutations(range(len(means)), 2) if low <= effects[i] - effects[j] <= high]
    if not noise:
        return st.mean(means[i] > means[j] for i, j in pairs), len(pairs)
    return st.mean(st.NormalDist().cdf((means[i] - means[j]) / math.sqrt(2 * noise)) for i, j in pairs), len(pairs)


def pick(effects, means, noise, size=10, trials=5000):
    rng, sd, got, possible = random.Random(1), math.sqrt(noise), 0.0, 0.0
    for _ in range(trials):
        group = rng.sample(range(len(means)), size)
        average = st.fmean(effects[i] for i in group)
        got += effects[max(group, key=lambda i: means[i] + rng.gauss(0, sd))] - average
        possible += max(effects[i] for i in group) - average
    return got / possible


def role_table(role, paths, matches):
    players = players_of(paths)
    if role == "SK":
        effect = lambda r: float(r["xg_for"]) - float(r["goals_against"])
    else:
        effect = lambda r: float(r["xg_for"]) - float(r["xg_against"]) + float(r["goals"]) - float(r["xg"])
    effects = [summary(g, effect)[0] for g in players.values()]
    first = next(iter(next(iter(players.values())).values()))[0]
    stats = {s: (lambda r, s=s: float(r[s]) * 90 / float(r["minutes"]) if s != "rating" else float(r[s]))
             for s in first if s not in NOT_STATS}
    if role != "SK":
        stats["xg+xa"] = lambda r: (float(r["xg"]) + float(r["xa"])) * 90 / float(r["minutes"])
        stats["goals-xg"] = lambda r: (float(r["goals"]) - float(r["xg"])) * 90 / float(r["minutes"])
    stats["TEAM goal difference"] = lambda r: float(r["goals_for"]) - float(r["goals_against"])
    print(f"\n{role}: {len(players)} players, effect SD {st.stdev(effects):.3f}, "
          f"{order_right(effects, effects, 0)[1]} pairs at least {GAP} apart")
    print(f"{'statistic':<22}{'mean':>8}{'spread':>8}{'noise':>8}{'r_season':>9}{'r_value':>8}{'right_1':>8}{'right_inf':>10}{'close_1':>8}{'pick':>6}")
    for name, value in stats.items():
        cells = [summary(g, value) for g in players.values()]
        sign = -1 if name in LOWER_IS_BETTER else 1
        means, match_var = [sign * c[0] for c in cells], st.mean(c[1] for c in cells)
        if st.pvariance(means) == 0:
            continue
        true = max(0.0, st.variance(means) - st.mean(c[1] / c[2] for c in cells))
        noise = match_var / matches
        print(f"{name:<22}{sign * st.mean(means):8.2f}{math.sqrt(true):8.3f}{math.sqrt(noise):8.3f}{true / (true + noise):9.2f}"
              f"{st.correlation(means, effects):8.2f}{order_right(effects, means, noise)[0]:8.0%}{order_right(effects, means, 0)[0]:10.0%}"
              f"{order_right(effects, means, noise, GAP / 2, 1.5 * GAP)[0]:8.0%}{pick(effects, means, noise):6.0%}")


def context():
    stats = ("rating", "goals", "xg", "xa", "shots", "dribbles", "key_passes", "headers_won", "possession_lost", "distance_km")
    per90 = lambda rows, s: st.mean(float(r[s]) * (1 if s == "rating" else 90 / float(r["minutes"])) for r in rows)
    usual, elite = players_of(ROLES["AF"] + (AF / "batches.csv",)), players_of((AF / "teammates/teammates.csv",))
    by_uid = {uid: g for (_, uid), g in usual.items()}
    both = [(by_uid[uid], g) for (_, uid), g in elite.items() if uid in by_uid]
    print(f"\nAF, the same players: v Woking and v Arsenal ({len(by_uid)}); v Arsenal with Warrington and with elite team-mates ({len(both)}); r = order kept")
    for s in stats:
        a, b = ([per90(g[o], s) for g in by_uid.values()] for o in ("Woking", "Arsenal"))
        c, d = ([per90(g["Arsenal"], s) for g in side] for side in zip(*both))
        print(f"{s:<18}{st.mean(a):7.2f} {st.mean(b):7.2f}  r {st.correlation(a, b):.2f}   {st.mean(c):7.2f} {st.mean(d):7.2f}  r {st.correlation(c, d):.2f}")


def swing(matches):
    stats = ("tackles_attempted", "tackles_won", "key_tackles", "interceptions", "clearances", "blocks", "pressures_completed",
             "headers_won", "key_headers", "passes_completed", "progressive_passes", "key_passes", "crosses_completed",
             "dribbles", "possession_won", "possession_lost", "distance_km")
    groups = defaultdict(list)
    for r in load(RESULTS / "captain/base-players-per-match.csv"):
        if float(r["minutes"]) >= 60:
            groups[r["side"], r["person_uid"]].append(r)
    groups = [g for g in groups.values() if len(g) >= 300]
    print(f"\n95% range of one season's average, as ± % of the player's true average (median of {len(groups)} regulars, who average at least 0.3)")
    for s in stats:
        swings = []
        for g in groups:
            values = [float(r[s]) for r in g]
            if st.mean(values) >= 0.3:
                swings.append(196 * st.stdev(values) / math.sqrt(matches) / st.mean(values))
        print(f"{s:<22}{st.median(swings):5.0f}%  ({len(swings)} players)")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--matches", type=int, default=38)
    matches = parser.parse_args().matches
    # self-check: noise-free statistics that equal the effect order every pair; pure noise orders half
    assert order_right([0, 1, 2], [0, 1, 2], 0)[0] == 1 and abs(order_right([0, 1, 2], [5, 5, 5], 1)[0] - 0.5) < 1e-9
    for role, paths in ROLES.items():
        role_table(role, paths, matches)
    context()
    swing(matches)


if __name__ == "__main__":
    main()
