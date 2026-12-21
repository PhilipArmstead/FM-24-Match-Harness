"""Build the Full-Back (attack) formulas and check them on real right-backs.

Run from bin/ with the main save loaded and FM24 idle, after role_weights.py `design --slot 4 8 --role fb
... --label fb-attack/<opponent>` and `fit --label fb-attack`:

    python -I ../tools/experiments/fb_players.py weights
    python -I ../tools/experiments/fb_players.py predict
    python -I ../tools/experiments/fb_players.py play --batches 12
    python -I ../tools/experiments/fb_players.py report

The same as bpd_players.py, which does the work, with the formulas `fit`, `blend` and `positive`, Long Throws as a
35th attribute, and the player in the right-back slot (home.player[4]) only: the left-back is probably captain.
The players are in fb-attack/real/players.json ({uid: name}) and their files in fb-attack/real/candidates.
"""

import statistics
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import af_strikers as af
import bpd_players as bpd
import dm_players as dm
import role_weights as rw

# FM24's Full-Back (attack) lists (sub_1419D0360)
KEY = ("crossing", "teamwork", "marking", "tackling", "anticipation", "positioning")
PREFERABLE = ("dribbling", "off_the_ball", "first_touch", "technique", "agility", "concentration", "passing", "decisions",
              "work_rate", "stamina", "pace")

# as the user gave it (2026-12-20)
PL31 = ("((((pace ^ 0.9) * 1.3) * 74.28) + (((acceleration ^ 0.89) * 1.3) * 59.83) + ((pace * acceleration) * 0.511) + "
        "(((jumping_reach ^ 1.4) / 2.7) * 18.85) + ((pace * jumping_reach) * 0.1552) + (((work_rate ^ 0.84) * 1.3) * 36.36) + "
        "(((finishing ^ 1.9) / 10) * 3.00) + (((balance ^ 0.9) * 1.3) * 17.76) + (((anticipation ^ 0.9) * 1.3) * 30.41) + "
        "(((professionalism ^ 0.9) * 1.3) * 22.28) + (((dribbling ^ 0.9) * 1.3) * 46.83) + (((agility ^ 0.9) * 1.3) * 19.99) + "
        "((consistency - (pace / 4)) * 19.82) + concentration * 51.14 + (((determination ^ 0.9) * 1.3) * 17.72) + "
        "(((composure ^ 0.9) * 1.3) * 16.30) + (((stamina ^ 0.87) * 1.3) * 18.88) + (((ambition ^ 0.9) * 1.3) * 11.08) + "
        "((((heading * jumping_reach) / heading) * 1.2) * 10.03) + ((important_matches + (pace / 4)) * 10.00) + "
        "(((passing ^ 1.9) / 10) * 4.00) + (((leadership ^ 2) / 10) * 5.00) + (((temperament ^ 0.87) * 1.3) * 6.99) + "
        "((vision * 3.00) / passing) + (((first_touch ^ 0.9) * 1.3) * 6.74) + (((pressure ^ 0.87) * 1.3) * 6.4) + "
        "((strength + (jumping_reach / 10)) * 3.52) + (((long_shots ^ 1.9) / 10) * 6.00) + (((aggression ^ 0.84) * 1.3) * 4.23) + "
        "(((crossing ^ 1.9) / 10) * 10.58) + (((adaptability ^ 0.9) * 1.3) * 4.67) + left_foot * 4.17 + "
        "(((sportsmanship ^ 0.87) * 1.3) * 3.79) + (((positioning ^ 0.9) * 1.3) * 3.62) + teamwork * 2.92 + right_foot * 2.81 + "
        "loyalty * 2.72 + (((free_kicks ^ 1.9) / 10) * 2.32) + (((technique ^ 1.9) / 10) * 1.82) + (((tackling ^ 1.9) / 10) * 0.75) + "
        "bravery * 0.58 + versatility * 0.55 + (((corners ^ 1.9) / 10) * 0.49) - marking * 1.82 - off_the_ball * 2.88 - "
        "(dirtiness * 6.65 * ((aggression - sportsmanship)/20)) - ((decisions - (passing / 4)) * 7.63) - "
        "(((long_throws ^ 0.86) * 1.3) * 9.18) - (((injury_proneness ^ 1.4) / 2.7) * (60 - natural_fitness))) / 85")
PL31M = PL31.replace("(aggression - sportsmanship)", "(aggression - 10)")
for term_ in (t.replace("12.65", "5.00") for t in dm.DROPPED):  # the match-only edit; only Leadership's number differs from the DM's
    assert PL31M.count(term_) == 1, term_
    PL31M = PL31M.replace(term_, "")

FM27 = {"pace": 100, "acceleration": 83, "stamina": 61, "dribbling": 41, "anticipation": 34, "jumping_reach": 33, "concentration": 30,
        "strength": 28, "balance": 19, "agility": 12, "consistency": 12, "pressure": 11, "work_rate": 11, "long_shots": 10,
        "professionalism": 8, "weak": 7, "sportsmanship": 5}


def describe(q, fields):
    ca = next(x["u16"] for x in fields if x.get("name", "").endswith("current_ability"))
    return {"ca": ca, "pos_dr": round(q["pos_dr"] * 5),  # stored 1-20, not five per point
            "pace": q["pace"], "acceleration": q["acceleration"], "dribbling": q["dribbling"], "crossing": q["crossing"],
            "defending": round(statistics.mean(q[a] for a in ("marking", "tackling", "positioning")), 1)}


def setup():
    """Points bpd_players at this role. Its code reads VARIED and TERMS from role_weights, so Long Throws goes in there
    (in this process only), after drawing the profiles that replay_profile() repeats."""
    drawn = [rw.profile(k, role="fb") for k in range(2)]
    rw.profile = lambda k: drawn[k]
    rw.VARIED, rw.TERMS = [*rw.VARIED, *rw.FB_EXTRA], (*rw.TERMS, *rw.FB_EXTRA)
    for name, value in {
        "FOLDER": rw.RESULTS / "fb-attack", "SIDES": {"right": (4, 8)}, "NAME": "back", "FITTED": ("fit", "blend", "positive"), "SIDED": (),
        "KEY": KEY, "PREFERABLE": PREFERABLE, "PL31M": PL31M, "FM27": FM27, "FM27_SYNERGY": 12.5, "describe": describe, "__doc__": __doc__,
        "CURVES": {k: af.FM27[k][1] if k in af.FM27 else dm.LINE for k in FM27},
        "CODES": {name: compile(text.replace("^", "**"), name, "eval") for name, text in (("pl31", PL31), ("pl31m", PL31M))},
    }.items():
        assert hasattr(bpd, name), name
        setattr(bpd, name, value)


if __name__ == "__main__":
    setup()
    sys.exit(bpd.main())
