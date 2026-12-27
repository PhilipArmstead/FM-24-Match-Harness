"""Score a player for a tactical role from his attributes, with weights measured in the match engine.

Run with FM24 running and idle (any directory):

    python -I tools/player_score.py 29243422 AF
    python -I tools/player_score.py pearce.json AF      # a `fm24ctl get-player` file, offline
    python -I tools/player_score.py 67217524 DM
    python -I tools/player_score.py 98040383 GK
    python -I tools/player_score.py 48037822 DC
    python -I tools/player_score.py 28108035 FB
    python -I tools/player_score.py 43125343 IF
    python -I tools/player_score.py 91187679 AM
    python -I tools/player_score.py 28049320 PEN

Prints:
- goals/match: expected change in his team's goal difference per match against the
  same player with every weighted attribute at 10.
- rating 0-100: 0 is the worst possible profile, 100 the best.
- own goals/match (AF only): how many he scores himself, without and with the team's penalties.
- the attributes adding and costing the most.

DM: Defensive Midfielder (support), linear, from results/role_weights/dm-support/ (KB "FM24
Defensive Midfielder (support) — Attribute Weights").

GK: Sweeper Keeper (defend), linear, from results/role_weights/gk-sk/weights-v4.csv (KB "FM24 Sweeper Keeper
(defend) — Attribute Weights"). Its outcome is the team's xG minus the goals conceded.

DC: Ball Playing Defender (defend) who goes up for corners, from results/role_weights/bpd-defend/weights-side-right.csv
(KB "FM24 Ball Playing Defender (defend) — Attribute Weights").

FB: Full-Back (attack), left or right, from results/role_weights/fb-attack/weights-positive.csv (KB "FM24 Full-Back
(Attack) — Attribute Weights").

IF: Inside Forward (attack), left or right: the FM27 WM / W weights on straight lines, which beat our own fit on 12 real
players (KB "FM24 Inside Forward (Attack) — Attribute Weights"), in goals/match by the random profiles' scale. Jumping
Reach above 10 is our own measurement, about twice FM27's.

AM: Attacking Midfielder (attack): the FM27 AM weights on straight lines, which put all 72 clear pairs of 24 real players
in order (KB "FM24 Attacking Midfielder (Attack) — Attribute Weights"), in goals/match by the random profiles' scale.

PEN: penalty taker, for match penalties and shootouts. Not goals/match but a weighted average on the 1-20 scale, from
results/penalties/ (KB "FM24 Penalties — Experiment Design"); it put all 55 clear pairs of 14 real takers in order.

AF: Advanced Forward (attack) or Pressing Forward (support), formula v5. The weights come from results/role_weights/
(KB "FM24 Advanced Forward — Attribute Weights" and "FM24 Pressing Forward (Support) — Handover and Plan"): per shown
point, fitted on team xG difference plus the player's own goals - xG (xG can't see how well he strikes the ball), plus
BENDS (pace and height pay more in a good player). Position and
role familiarity, set pieces and hidden attributes not in the table are ignored.
"""

import argparse
import itertools
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

ROLES = {
    # Advanced Forward (attack), and as well a Pressing Forward (support), who needs the same attributes. The weights of
    # 1,800 profiles in Warrington's "424 attacking" (af_strikers.AF_V3), refitted on 3,600 pairs of profiles in the new 4-2-4
    # away and sized on 37 real strikers (results/role_weights/pf-support/adopt.py). "a*b" is a product of (shown - 10):
    # Heading pays more with the leap. "leap" is Jumping Reach counted as at least 10.
    "AF": {
        "acceleration": 0.02415, "pace": 0.02120, "leap": 0.01708, "balance": 0.00671, "work_rate": 0.00656,
        "strength": 0.00580, "dribbling": 0.00552, "finishing": 0.00551, "concentration": 0.00436,
        "agility": 0.00412, "anticipation": 0.00385, "consistency": 0.00348, "stamina": 0.00321,
        "weak_foot": 0.00253, "tackling": 0.00221, "first_touch": 0.00206, "composure": 0.00196, "heading": 0.00172,
        "technique": 0.00146, "teamwork": 0.00140, "crossing": 0.00137, "long_shots": 0.00131, "vision": 0.00122,
        "determination": 0.00114, "natural_fitness": 0.00112, "heading*leap": 0.00110, "bravery": 0.00050,
        "passing": 0.00037, "off_the_ball": 0.00015, "positioning": -0.00017, "flair": -0.00024,
        "decisions": -0.00031, "dirtiness": -0.00040, "marking": -0.00042, "aggression": -0.00049,
    },
    # Defensive Midfielder (support), Warrington "424 attacking", both DM slots (2 and 7) with one set of
    # weights; 2,300 profile pairs x 20 seeds (role_weights.py fit --label dm-support). Heading and Finishing
    # are fitted here, not measured apart: a defender's heading can change the opponent's xG.
    # Heading x leap (-0.00000) is left out. Checked on 12 real DMs (dm_players.py): all 47 clear pairs in order.
    "DM": {
        "pace": 0.01733, "acceleration": 0.01655, "leap": 0.00787, "dribbling": 0.00461, "agility": 0.00412,
        "stamina": 0.00401, "long_shots": 0.00352, "anticipation": 0.00298, "balance": 0.00289, "passing": 0.00272,
        "consistency": 0.00267, "composure": 0.00262, "work_rate": 0.00259, "concentration": 0.00256,
        "strength": 0.00142, "decisions": 0.00137, "determination": 0.00117, "first_touch": 0.00095,
        "weak_foot": 0.00088, "natural_fitness": 0.00076, "teamwork": 0.00049, "positioning": 0.00046,
        "crossing": 0.00043, "tackling": 0.00041, "marking": 0.00029, "technique": 0.00018, "finishing": -0.00009,
        "flair": -0.00022, "bravery": -0.00025, "off_the_ball": -0.00035, "vision": -0.00059, "heading": -0.00089,
        "aggression": -0.00139, "dirtiness": -0.00156,
    },
    # Sweeper Keeper (defend), Warrington "424 attacking", slot 0; 3,600 profiles x 20 seeds against Arsenal, Bayern and
    # Leverkusen, then pulled towards PL 3.1 and FM27 by cross-validation (v3, results/role_weights/blend_roles.py).
    # v4: v3 without its 10 negative weights, which were noise and cost the best keepers up to 0.046 goals/match.
    # Checked on 24 real keepers (gk_players.py): all 194 clear pairs in order.
    "GK": {
        "agility": 0.03746, "reflexes": 0.03426, "acceleration": 0.01233, "aerial_reach": 0.01075,
        "concentration": 0.00440, "determination": 0.00394, "pace": 0.00346, "handling": 0.00305,
        "consistency": 0.00251, "command_of_area": 0.00231, "first_touch": 0.00118, "anticipation": 0.00092,
        "decisions": 0.00083, "one_on_ones": 0.00081, "bravery": 0.00077, "aggression": 0.00066,
        "work_rate": 0.00066, "teamwork": 0.00061, "technique": 0.00051, "throwing": 0.00039,
        "passing": 0.00030, "weak_foot": 0.00021, "composure": 0.00016, "kicking": 0.00014,
        "communication": 0.00014, "vision": 0.00005,
    },
    # Ball Playing Defender (defend), Warrington "424 attacking", both centre-back slots (1 and 3); 1,350 profile pairs x 20
    # seeds (role_weights.py fit --label bpd-defend), pulled towards PL 3.1 and FM27 by cross-validation (bpd_players.py
    # weights, weights-side-right.csv). Jumping Reach and Heading are those of the one who goes up for set pieces (the
    # right one here); for the other they are worth less than half. Checked on 24 real centre-backs: all 189 clear pairs.
    # For a centre-back who stays back at corners, only three differ: leap 0.01182, heading 0.00149, heading*leap -0.00045
    # (weights-side-left.csv). FM-Player-Rater scores that one and shows the difference as its "Corner target" column.
    "DC": {
        "leap": 0.02688, "pace": 0.01414, "acceleration": 0.01286, "dribbling": 0.00530, "balance": 0.00425,
        "concentration": 0.00327, "anticipation": 0.00317, "strength": 0.00313, "work_rate": 0.00253,
        "agility": 0.00232, "consistency": 0.00205, "tackling": 0.00180, "determination": 0.00169,
        "heading*leap": 0.00165, "heading": 0.00159, "passing": 0.00132, "positioning": 0.00131,
        "composure": 0.00129, "stamina": 0.00124, "aggression": 0.00113, "first_touch": 0.00090,
        "bravery": 0.00073, "vision": 0.00068, "decisions": 0.00047, "technique": 0.00023,
        "marking": 0.00019, "crossing": 0.00004, "long_shots": -0.00008, "finishing": -0.00013,
        "teamwork": -0.00015, "flair": -0.00024, "dirtiness": -0.00032, "weak_foot": -0.00033,
        "off_the_ball": -0.00040,
    },
    # Full-Back (attack), slots 4 and 8 (the same weights for both sides); `positive` in results/role_weights/fb-attack/
    # (blend without its small negative weights, which made the real right-backs come out about 0.07 too low).
    "FB": {
        "pace": 0.03107, "acceleration": 0.02468, "leap": 0.01185, "stamina": 0.00753, "dribbling": 0.00685,
        "agility": 0.00596, "determination": 0.00461, "work_rate": 0.00399, "anticipation": 0.00371,
        "concentration": 0.00342, "balance": 0.00303, "consistency": 0.00283, "strength": 0.00252,
        "long_shots": 0.00217, "finishing": 0.00215, "heading": 0.00192, "decisions": 0.00182, "crossing": 0.00154,
        "marking": 0.00140, "first_touch": 0.00122, "positioning": 0.00117, "aggression": 0.00067,
        "long_throws": 0.00049, "passing": 0.00033, "tackling": 0.00012, "teamwork": 0.00009,
    },
    # Inside Forward (attack), AML or AMR: FM27's WM / W weights on straight lines, (shown - 1) / 19, with its
    # 12.5 x pace x acceleration synergy, times 0.003576 goals/match per point (the random profiles' scale, slots 5 and 10).
    # Written per point from 10: weight x 0.003576 / 19; the synergy gives the product term and 9 x it on pace and
    # acceleration. Repeats results/role_weights/if-attack/real/right/predictions.csv `fm27_line` (all 48 clear pairs in order)
    # but for "leap" (2026-12-25): above 10, Jumping Reach is worth 0.0184 in all, the mean of our two sets of random profiles
    # (0.0166 and 0.0202), confirmed on 12 new real players (if-attack/unseen/). 0.0097890 is that less FM27's 0.0086110.
    "IF": {
        "pace": 0.0199364, "acceleration": 0.0163132, "leap": 0.0097890, "stamina": 0.0092227, "jumping_reach": 0.0086110,
        "dribbling": 0.0068700, "anticipation": 0.0066818, "strength": 0.0055525, "concentration": 0.0052231,
        "finishing": 0.0048937, "balance": 0.0035762, "long_shots": 0.0035762, "pressure": 0.0033409,
        "consistency": 0.0025410, "agility": 0.0022586, "work_rate": 0.0019292, "professionalism": 0.0015058,
        "weak_foot": 0.0014587, "vision": 0.0009882, "sportsmanship": 0.0007999, "pace*acceleration": 0.000123828,
    },
    # Attacking Midfielder (attack), AMC: FM27's AM weights on straight lines, (shown - 1) / 19, with its 12.25 x pace x
    # acceleration synergy, times 0.0026831 goals/match per point (the random profiles' scale: 1,135 profiles, Warrington
    # away, slot 6). Written per point from 10 as the IF. Checked on 24 real AMs (am_players.py, real/ and new/): all 72
    # clear pairs in order, line RMS 0.027 and 0.023 (their predictions.csv `fm27_line` used the pilot's scale, 0.0028077).
    "AM": {
        "pace": 0.0136702, "acceleration": 0.0128229, "jumping_reach": 0.0066372, "stamina": 0.0064960,
        "anticipation": 0.0046602, "dribbling": 0.0044130, "strength": 0.0043424, "concentration": 0.0035657,
        "finishing": 0.0034951, "balance": 0.0026478, "long_shots": 0.0025419, "pressure": 0.0025066,
        "agility": 0.0021183, "consistency": 0.0019064, "work_rate": 0.0014828, "professionalism": 0.0011297,
        "weak_foot": 0.0010591, "vision": 0.0009885, "sportsmanship": 0.0006002, "pace*acceleration": 0.000091048,
    },
}

# v4 (2026-12-16): pace and height pay more in a good player. goals += c * p * max(0, goals), where
# goals is the linear score above and p is its part from these terms (role_weights.py design
# --range 13 20; fitted on 3,600 profiles in results/role_weights/top-13/v4.py, z = 6.4).
# The experiment scripts call score() without it, as v3, to keep their recorded predictions.
BENDS = {
    "AF": (0.191, ("acceleration", "pace", "leap")),
}

# His own goals per match: base x exp(sum of weight x (shown - 10)), plus `penalties` if he takes
# them (role_weights.py fit; af_strikers.py penalties). Finishing: its dedicated test, the mean
# of ln(goals at 20 / goals at 5) / 15 for Haaland (0.0055) and Pearce (0.0091).
OWN_GOALS = {
    "AF": {
        "base": 0.434, "penalties": 0.175,
        "weights": {
            "jumping_reach": 0.0331, "acceleration": 0.0227, "pace": 0.0214, "heading": 0.0098,
            "balance": 0.0093, "anticipation": 0.0078, "weak_foot": 0.0074, "finishing": 0.0073,
            "strength": 0.0059, "consistency": 0.0043, "dribbling": 0.0037, "agility": 0.0036,
            "concentration": 0.0034, "stamina": 0.0033, "heading*jumping_reach": 0.0009,
        },
    },
}

# Penalty taker (penalties.py fit --label full): a weighted average of the shown values. Pressure is worth 0.57 of
# Penalty Taking in shootouts and in match penalties alike; no other attribute was clear of zero.
PENALTY_TAKER = {"penalty_taking": 100, "pressure": 57}


def load_ratings(player):
    """Ratings u8map and name, from a get-player JSON file or a unique ID (via fm24ctl)."""
    path = Path(player)
    if not path.is_file():
        if not player.isdigit():
            raise SystemExit(f"{player}: not a file or a unique ID")
        fm24ctl = ROOT / "bin" / "fm24ctl.exe"
        if not fm24ctl.is_file():
            raise SystemExit(f"{fm24ctl} not found: build the harness first")
        path = Path(tempfile.gettempdir()) / f"player_score_{player}.json"
        subprocess.run([str(fm24ctl), "get-player", player, str(path)], cwd=fm24ctl.parent,
                       check=True, stdout=subprocess.DEVNULL)
    try:
        with path.open(encoding="utf-8") as f:
            data = json.load(f)
    finally:
        if path.name.startswith("player_score_"):
            path.unlink(missing_ok=True)
    ratings = dict(next(x["u8map"] for x in data["fields"] if x.get("name") == "ratings"))
    # personality is stored as shown 1-20; five per point here, like the ratings
    ratings.update({x["name"][12:]: 5 * x["u8"] for x in data["fields"] if x.get("name", "").startswith("personality.")})
    return ratings, data.get("source", player)


def shown(ratings, attribute):
    """Shown 1-20 value, unrounded (the game stores 1-100, five per shown point)."""
    if attribute == "weak_foot":
        return min(ratings["left_foot"], ratings["right_foot"]) / 5
    if attribute == "leap":
        return max(ratings["jumping_reach"] / 5, 10)
    return ratings[attribute] / 5


def displayed(ratings, attribute):
    """The value the game shows: (stored + 2) / 5, rounded down, at least 1."""
    return max(1, (round(shown(ratings, attribute) * 5) + 2) // 5)


def limits(attribute):
    return (10, 20) if attribute == "leap" else (1, 20)


def score(ratings, weights, bend=None):
    """(goals/match vs an all-10 player, rating 0-100, part per term); `bend` is a BENDS entry, None for v3."""
    parts = {t: w * math.prod(shown(ratings, a) - 10 for a in t.split("*")) for t, w in weights.items()}
    goals = sum(parts.values())
    worst = best = 0
    paired = {a for t in weights if "*" in t for a in t.split("*")}
    for a in weights:
        if "*" not in a and a not in paired:
            ends = [weights[a] * (v - 10) for v in limits(a)]
            worst, best = worst + min(ends), best + max(ends)
    # linear in each attribute alone, so the extremes are at corners
    corners = [sum(w * math.prod(v[a] - 10 for a in t.split("*")) for t, w in weights.items() if paired.issuperset(t.split("*")))
               for v in (dict(zip(paired, c)) for c in itertools.product(*map(limits, paired)))]
    worst, best = worst + min(corners), best + max(corners)
    if bend:
        # c * p * goals is c * goals * part for each speed term, so it is shared out that way; it only grows
        # with each attribute, so the best profile has the largest bend and the worst (goals < 0) none
        c, terms = bend
        if goals > 0:
            for t in terms:
                parts[t] *= 1 + c * goals
            goals += c * goals * sum(parts[t] for t in terms) / (1 + c * goals)
        best += c * best * sum(weights[t] * (limits(t)[1] - 10) for t in terms)
    return goals, 100 * (goals - worst) / (best - worst), parts


def own_goals(ratings, role, penalties=False):
    model = OWN_GOALS[role]
    total = sum(w * math.prod(shown(ratings, a) - 10 for a in t.split("*")) for t, w in model["weights"].items())
    return model["base"] * math.exp(total) + penalties * model["penalties"]


def penalty_taker(ratings):
    """Penalty taker score, 1-20."""
    return sum(w * shown(ratings, a) for a, w in PENALTY_TAKER.items()) / sum(PENALTY_TAKER.values())


def self_test():
    w = ROLES["AF"]
    top = {a: (100 if v > 0 else 5) for a, v in w.items() if a not in ("weak_foot", "leap") and "*" not in a}
    top.update(jumping_reach=100, left_foot=100, right_foot=100 if w["weak_foot"] > 0 else 5)
    assert abs(score(top, w)[1] - 100) < 1e-9
    ten = {a: 50 for a in (*w, *ROLES["DM"], *ROLES["FB"]) if a not in ("weak_foot", "leap") and "*" not in a}
    ten.update(jumping_reach=50, left_foot=50, right_foot=100)
    assert abs(score(ten, w)[0]) < 1e-9
    assert abs(own_goals(ten, "AF", True) - 0.609) < 1e-9
    header = {**ten, "heading": 100, "jumping_reach": 100}
    assert abs(score(header, w)[0] - 10 * (w["heading"] + w["leap"]) - 100 * w["heading*leap"]) < 1e-9
    assert score({**ten, "jumping_reach": 5}, w)[0] == score(ten, w)[0]
    bend = BENDS["AF"]
    assert abs(score(top, w, bend)[1] - 100) < 1e-9
    assert score(ten, w, bend)[0] == 0
    fast = {**ten, "pace": 100}
    assert abs(score(fast, w, bend)[0] - (10 * w["pace"] + bend[0] * (10 * w["pace"]) ** 2)) < 1e-12
    goals, _, parts = score(fast, w, bend)
    assert abs(sum(parts.values()) - goals) < 1e-12
    slow = {**ten, "pace": 5}
    assert score(slow, w, bend)[0] == score(slow, w)[0]
    dm = ROLES["DM"]
    assert abs(score(ten, dm)[0]) < 1e-12
    assert abs(score({**ten, "pace": 100}, dm)[0] - 10 * dm["pace"]) < 1e-12
    dc = ROLES["DC"]
    assert abs(score(ten, dc)[0]) < 1e-12
    assert abs(score(header, dc)[0] - 10 * (dc["heading"] + dc["leap"]) - 100 * dc["heading*leap"]) < 1e-9
    assert score({**ten, "jumping_reach": 5}, dc)[0] == score(ten, dc)[0]
    fbw = ROLES["FB"]
    assert abs(score(ten, fbw)[0]) < 1e-12 and min(fbw.values()) >= 0
    assert abs(score({**ten, "long_throws": 100}, fbw)[0] - 10 * fbw["long_throws"]) < 1e-12
    assert score({**ten, "jumping_reach": 5}, fbw)[0] == score(ten, fbw)[0]
    iw = ROLES["IF"]
    ten_if = {**ten, "pressure": 50, "professionalism": 50, "sportsmanship": 50}
    assert abs(score(ten_if, iw)[0]) < 1e-12 and min(iw.values()) >= 0
    fast = {**ten_if, "pace": 100, "acceleration": 100}  # (10 + 9) x (10 + 9) x 12.5 / 361 x scale - 81 x the product
    assert abs(score(fast, iw)[0] - 10 * (iw["pace"] + iw["acceleration"]) - 100 * iw["pace*acceleration"]) < 1e-12
    assert abs(score({**ten_if, "jumping_reach": 100}, iw)[0] - 10 * 0.0184) < 1e-12
    assert abs(score({**ten_if, "jumping_reach": 25}, iw)[0] + 5 * 0.0086110) < 1e-12
    aw = ROLES["AM"]
    assert abs(score(ten_if, aw)[0]) < 1e-12 and min(aw.values()) >= 0
    fast = {**ten_if, "pace": 100, "acceleration": 100}
    assert abs(score(fast, aw)[0] - 10 * (aw["pace"] + aw["acceleration"]) - 100 * aw["pace*acceleration"]) < 1e-12
    assert abs(aw["pace"] - 91 * 0.0026831 / 19 - 9 * aw["pace*acceleration"]) < 1e-6  # FM27's 91 plus 9 x the synergy
    assert abs(penalty_taker({"penalty_taking": 80, "pressure": 35}) - 1999 / 157) < 1e-12
    assert abs(penalty_taker({"penalty_taking": 65, "pressure": 80}) - 2212 / 157) < 1e-12
    gk = ROLES["GK"]
    ten_gk = {**{a: 50 for a in gk}, "left_foot": 50, "right_foot": 100}
    assert abs(score(ten_gk, gk)[0]) < 1e-12
    assert abs(score({**ten_gk, "agility": 100}, gk)[0] - 10 * gk["agility"]) < 1e-12


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("player", help="person unique ID, or a `fm24ctl get-player` JSON file")
    parser.add_argument("role", type=str.upper, choices=sorted([*ROLES, "PEN"]))
    args = parser.parse_args()
    self_test()
    ratings, name = load_ratings(args.player)
    if args.role == "PEN":
        print(f"{name} as a penalty taker: {penalty_taker(ratings):.1f}/20 ("
              + ", ".join(f"{a.replace('_', ' ')} {displayed(ratings, a)}" for a in PENALTY_TAKER) + ")")
        return
    weights = ROLES[args.role]
    goals, rating, parts = score(ratings, weights, BENDS.get(args.role))
    # a product has no single value to show, so its part goes to its first attribute
    for t in [t for t in parts if "*" in t]:
        parts[t.split("*")[0]] += parts.pop(t)
    if "leap" in parts and "jumping_reach" in parts:  # the Inside Forward's two slopes
        parts["jumping_reach"] += parts.pop("leap")
    order = sorted(parts, key=parts.get, reverse=True)
    print(f"{name} as {args.role}: {goals:+.3f} goals/match vs an all-10 player, rating {rating:.0f}/100")
    if args.role in OWN_GOALS:
        print(f"  own goals/match: {own_goals(ratings, args.role):.2f}, or {own_goals(ratings, args.role, True):.2f} as the penalty taker")
    print("  adds most:  " + ", ".join(f"{a.replace('_', ' ')} {displayed(ratings, a)} ({parts[a]:+.3f})" for a in order[:4]))
    print("  costs most: " + ", ".join(f"{a.replace('_', ' ')} {displayed(ratings, a)} ({parts[a]:+.3f})" for a in order[::-1][:4]))


if __name__ == "__main__":
    sys.exit(main())
