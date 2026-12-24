"""Attacking Midfielder (attack): check the formulas on real players, unmodified, in Ashia's slot (away.player[6]).

Run from bin/ with the main save loaded and FM24 idle, after role_weights.py `design --slot 6 --side away ...
--label am-attack/<opponent>` and `fit --label am-attack`:

    fm24ctl list-players ../results/role_weights/am-attack/real/list-players.txt
    python -X utf8 -I ../tools/experiments/am_players.py pick      (read-only memory scan; writes real/players.json)
    python -X utf8 -I ../tools/experiments/am_players.py fetch     (get-player files of the picked players)
    python -I ../tools/experiments/am_players.py predict
    python -I ../tools/experiments/am_players.py play --batches 12
    python -I ../tools/experiments/am_players.py report

predict, play and report are dm_players.py's, pointed at this role (one slot, the away side). Formulas:
- fit: the pilot's weights (am-attack/weights.csv, copied to real/weights-used.csv); positive: fit without its
  negative weights;
- key: FM24's Attacking Midfielder (attack) lists, key 1 and preferable 1/2 (role_attr_class_attacking_midfielder);
- fm27: the FM27 AM weights (the user, 2026-12-23) on the FM27 ST curves where one exists, fm27_line on straight lines;
- ca: Current Ability (order and line only).
No PL 3.1 AM formula exists.

--set new (before the mode): the same in am-attack/new/ for a second, unseen 12 (none of real/players.json), picked
where fit and fm27_line disagree most; predict copies Ashia's matches from real/ (same seeds) so only the 12 are played.

pick: scans every natural AMC (rating 20) in the save, no newgens, nobody at Warrington or an opponent, and picks
8 of CA 115-155, 2 of CA 165+ and 2 of CA 75-100 on whom the formulas disagree most after a line.
"""

import itertools
import json
import random
import re
import statistics as st
import struct
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import af_strikers as af
import dm_players as dm
import role_weights as rw

FOLDER = rw.RESULTS / "am-attack"
REAL = FOLDER / "real"  # main() switches it to FOLDER / "new" for --set new
SLOT = 6

# role_attr_class_attacking_midfielder (sub_1419D0CD0), attack duty
KEY = ("dribbling", "long_shots", "off_the_ball", "passing", "anticipation", "decisions", "first_touch", "technique", "flair")
PREFERABLE = ("finishing", "vision", "agility", "composure")

# as the user gave it (2026-12-23); "weak" is the weaker foot
FM27 = {"pace": 91, "acceleration": 85, "jumping_reach": 47, "stamina": 46, "anticipation": 33, "dribbling": 31.25, "strength": 30.75,
        "concentration": 25.25, "finishing": 24.75, "balance": 18.75, "long_shots": 18, "pressure": 17.75, "agility": 15,
        "consistency": 13.5, "work_rate": 10.5, "professionalism": 8, "weak": 7.5, "vision": 7, "sportsmanship": 4.25}
FM27_SYNERGY = 12.25
CURVES = {k: af.FM27[k][1] if k in af.FM27 else dm.LINE for k in FM27}


def read_weights():
    fit = {r["attribute"]: float(r["weight"]) for r in af.rows_of(FOLDER / "weights.csv")}
    return {"fit": fit, "positive": {t: w for t, w in fit.items() if w > 0}}


WEIGHTS = read_weights()


def raw_scores(q):
    """{formula: raw score}; fit and positive are in goals per match against an all-10 player."""
    shown = {**{a: q[a] for a in rw.VARIED if a != "weak_foot"}, "weak_foot": q["weak"]}
    return {
        **{f: sum(w * rw.term(shown, t) for t, w in WEIGHTS[f].items()) for f in WEIGHTS},
        "key": sum(q[a] for a in KEY) + 0.5 * sum(q[a] for a in PREFERABLE),
        "fm27": sum(w * CURVES[k](q[k]) for k, w in FM27.items()) + FM27_SYNERGY * CURVES["pace"](q["pace"]) * CURVES["acceleration"](q["acceleration"]),
        "fm27_line": sum(w * dm.LINE(q[k]) for k, w in FM27.items()) + FM27_SYNERGY * dm.LINE(q["pace"]) * dm.LINE(q["acceleration"]),
    }


def describe(q, fields):
    ca = next(x["u16"] for x in fields if x.get("name", "").endswith("current_ability"))
    return {"ca": ca, "pos_amc": round(q["pos_amc"] * 5),  # stored 1-20, not five per point
            "pace": q["pace"], "acceleration": q["acceleration"], "dribbling": q["dribbling"], "finishing": q["finishing"],
            "key_mean": round(st.mean(q[a] for a in KEY), 1)}


def configure():
    players = REAL / "players.json"
    for name, value in {
        "FOLDER": FOLDER, "REAL": REAL, "SLOT": SLOT, "OTHER": None, "SIDE": "away", "BASELINE_NAME": "Ashia",
        "OPPONENTS": tuple(sorted(p.parent.name for p in FOLDER.glob("*/profiles.csv"))),
        "PLAYERS": {int(u): n for u, n in json.loads(players.read_text(encoding="utf-8")).items()} if players.is_file() else {},
        "KEY": KEY, "PREFERABLE": PREFERABLE, "FITTED": tuple(WEIGHTS), "SCALED": ("key", "fm27", "fm27_line"), "POSTHOC": (),
        "raw_scores": raw_scores, "describe": describe,
    }.items():
        assert hasattr(dm, name), name
        setattr(dm, name, value)


def pick(_args):
    import memscan
    root = rw.ROOT
    c = {k: int(v, 0) for k, v in re.findall(r"\b([A-Z][A-Z0-9_]+) = (0x[0-9A-Fa-f]+|\d+)", (root / "src/dll/game.h").read_text(encoding="utf-8"))}
    names = ["pos_gk", *re.findall(r'"(\w+)"', (root / "src/common/development_format.c").read_text(encoding="utf-8").split('"pos_gk"')[1])[:68]]
    personality = ("adaptability", "ambition", "loyalty", "pressure", "professionalism", "sportsmanship", "temperament")
    base_addr, amc = 0x140000000, names.index("pos_amc")
    p = memscan.Proc()
    q8 = lambda a: struct.unpack("<Q", p.read(a, 8))[0]
    assert p.read(base_addr, 2) == b"MZ"
    people = q8(q8(base_addr + c["RVA_PEOPLE_LIST"]) + c["PEOPLE_LIST_HOLDER"])
    start, end = q8(people), q8(people + 8)
    offsets = {}

    def player_offset(vtable):
        if vtable not in offsets:
            h = struct.unpack("<4I", p.read(q8(vtable - 8), 16))
            name = p.read(base_addr + h[3] + 16, 48).split(b"\0")[0]
            offsets[vtable] = h[1] if name in (b".?AVACTUAL_PLAYER@db@@", b".?AVACTUAL_PLAYER_AND_NON_PLAYER@db@@") else None
        return offsets[vtable]

    used = set() if REAL.name == "real" else {int(u) for u in json.loads((FOLDER / "real" / "players.json").read_text(encoding="utf-8"))}
    clubs = {}
    for line in (FOLDER / "real" / "list-players.txt").open(encoding="utf-8"):
        uid, first, last, common, club = line.rstrip("\n").split("\t")
        clubs[int(uid)] = (common or f"{first} {last}", club)
    scales = dm.profile_scales()
    base, info = dm.baseline_scores()
    formulas = (*WEIGHTS, *dm.SCALED)
    found = []
    for x in struct.unpack(f"<{(end - start) // 8}Q", p.read(start, end - start)):
        v = p.read(x, 8)
        o = player_offset(struct.unpack("<Q", v)[0]) if v else None
        if o is None:
            continue
        r = p.read(x - o + c["PLAYER_RATINGS"], 69)
        if not r or r[amc] != 20:
            continue
        uid = struct.unpack("<I", p.read(x + c["PERSON_UNIQUE_ID"], 4))[0]
        name, club = clubs.get(uid, ("?", ""))
        if uid in used or uid >= 2_000_000_000 or not club or club.startswith(("Warrington", "Arsenal", "Leverkusen", "Bayer 04", "Woking")):
            continue
        ca = struct.unpack("<H", p.read(x - o + c["PLAYER_CURRENT_ABILITY"], 2))[0]
        q = dm.inputs([{"name": "ratings", "u8map": dict(zip(names, r))},
                       *({"name": f"personality.{n}", "u8": k} for n, k in zip(personality, p.read(x + c["PERSON_PERSONALITY"], 7)))])
        if min(q["passing"], q["pace"]) == 0:
            continue
        s = raw_scores(q)
        found.append({"uid": uid, "name": name, "club": club, "ca": ca, "q": q,
                      **{f: (scales[f][0] if f in scales else 1) * (s[f] - base[f]) for f in formulas}})
    pools = [[o for o in found if low <= o["ca"] <= high] for low, high in ((115, 155), (165, 200), (75, 100))]
    kind = [0] * 8 + [1] * 2 + [2] * 2
    print(f"{len(found)} natural AMC; pools {[len(x) for x in pools]}; Ashia: {info}")
    print("scale per raw point: " + ", ".join(f"{f} {s:.6f} ± {1.96 * e:.6f}" for f, (s, e) in scales.items()))
    # the second set only has to separate the finalists
    pairs = dict.fromkeys(itertools.combinations(("fit", "key", "fm27_line"), 2) if REAL.name == "real" else [("fit", "fm27_line"), ("positive", "fm27_line")], 1)

    def rss(players, a, b):
        """What b's predictions leave over after a line on a's."""
        x, y = [o[a] for o in players], [o[b] for o in players]
        mx, my = st.fmean(x), st.fmean(y)
        sxx, sxy = sum((u - mx) ** 2 for u in x), sum((u - mx) * (v - my) for u, v in zip(x, y))
        return sum((v - my) ** 2 for v in y) - sxy * sxy / sxx

    def worth(players):
        band = players[:8]  # in the CA band, keep the spread wide and CA itself out of it
        spread = st.pstdev(o["fit"] for o in band)
        ca = abs(st.correlation([o["ca"] for o in band], [o["fit"] for o in band]))
        return min(w * rss(players, *pair) for pair, w in pairs.items()) / 0.025 ** 2 - 200 * max(0, 0.08 - spread) - 20 * max(0, ca - 0.6)

    rng, best = random.Random(1), None
    for _ in range(5):
        chosen = [*rng.sample(pools[0], 8), *rng.sample(pools[1], 2), *rng.sample(pools[2], 2)]
        score = worth(chosen)
        for _ in range(4000):
            i = rng.randrange(12)
            new = rng.choice(pools[kind[i]])
            if new in chosen:
                continue
            trial = [*chosen[:i], new, *chosen[i + 1:]]
            if (s := worth(trial)) > score:
                chosen, score = trial, s
        print(f"search: {score:.1f}", flush=True)
        if best is None or score > best[0]:
            best = score, chosen
    print(f"{'uid':>11} {'name':<24} {'club':<18} {'CA':>3} " + " ".join(f"{f:>9}" for f in formulas) + "   pac acc dri fin fla")
    for o in sorted(best[1], key=lambda o: -o["fit"]):
        print(f"{o['uid']:>11} {o['name'][:24]:<24} {o['club'][:18]:<18} {o['ca']:>3} " + " ".join(f"{o[f]:+9.3f}" for f in formulas) + "   "
              + " ".join(f"{o['q'][a]:3.0f}" for a in ("pace", "acceleration", "dribbling", "finishing", "flair")))
    (REAL / "players.json").write_text(json.dumps({str(o["uid"]): o["name"] for o in best[1]}, ensure_ascii=False, indent=1), encoding="utf-8")


def fetch(_args):
    fm24ctl = rw.find_fm24ctl()
    (REAL / "candidates").mkdir(parents=True, exist_ok=True)
    for uid, name in dm.PLAYERS.items():
        target = REAL / "candidates" / f"{uid}.json"
        if not target.is_file():
            rw.fm24ctl_run(fm24ctl, "get-player", uid, target)
            print(f"{name}: {target.name}", flush=True)


def predict(args):
    dm.predict(args)
    if REAL.name != "real":
        for r in af.rows_of(FOLDER / "real" / "matches.csv"):
            if r["uid"] == "0":
                af.append(REAL / "matches.csv", r)


def self_test():
    ten = dict.fromkeys((*rw.VARIED, *FM27, "pos_amc"), 10.0)
    s = raw_scores(ten)
    assert all(abs(s[f]) < 1e-12 for f in WEIGHTS)
    assert s["key"] == 10 * (len(KEY) + 0.5 * len(PREFERABLE))
    assert all(w > 0 for w in WEIGHTS["positive"].values())


def main():
    import argparse
    global REAL
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--set", choices=("real", "new"), default="real", help="the first 12 players, or a second, unseen 12")
    sub = parser.add_subparsers(dest="mode", required=True)
    for mode in ("pick", "fetch", "predict", "report"):
        sub.add_parser(mode)
    sub.add_parser("play").add_argument("--batches", type=int, default=12, help="per player and opponent, 100 matches each")
    args = parser.parse_args()
    REAL = FOLDER / args.set
    configure()
    self_test()
    dm.self_test = lambda: None  # dm's checks are for the DM's own formulas
    {"pick": pick, "fetch": fetch, "predict": predict, "play": dm.play, "report": dm.report}[args.mode](args)


if __name__ == "__main__":
    sys.exit(main())
