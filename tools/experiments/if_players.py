"""Inside Forward (attack), both wings: fixtures, checks, formulas and the real-player check.

Run from bin/ with the main save loaded and FM24 idle:

    python -I ../tools/experiments/if_players.py fixtures
    python -I ../tools/experiments/if_players.py check

fixtures: copies the Full-Back fixtures (Arsenal, Leverkusen, Woking; Warrington, 2026 day 325) to
if-attack/<opponent>/fixture.json with the AML (home.player[5]) switched from Inside Forward (Support) to
(Attack): the slot's role, "get further forward" cleared as on the AMR, and his Support familiarity entry rewritten
as Attack at 10000. Nothing else changes (inside_forward_roles.py's prepare() also levels condition and set pieces,
which the other roles' runs didn't).

check: replays Full-Back profile 0 against Arsenal (stops on any difference), plays 20 seeds of each new fixture
against its old one (the duty edit must change the matches), and prints what each winger does per match.

After role_weights.py `design --slot 5 10 --role if ... --label if-attack/<opponent>` and `fit --label if-attack`,
weights, candidates, predict, play and report are bpd_players.py's (as fb_players.py uses them), with the formulas
`fit`, `blend` and `positive`, Corners as a 35th attribute, and the real player in the AMR slot (home.player[10]),
who takes no corners and has no traits. The players are in if-attack/real/players.json ({uid: name}) and their files
in if-attack/real/candidates. play first replays design profile 0 (slots 5 and 10) and stops on any difference.

swap [--batches 24]: is what the formulas miss in Zaccagni inside the 34 varied attributes or outside them? Plays the
incumbent with each PARTS group of his (34, traits, personality, age, hidden ratings, status), and Zaccagni with the incumbent's, in the AMR slot (real/right/swap.csv), on the
seeds of `play`, whose matches of the two unmodified players are reused. Then prints each part's effect. Resumes.

swap-im [--batches 24]: does status act through the off-day roll (high reputation: Consistency alone; low: blended with
Important Matches)? Plays Zaccagni with Important Matches set to his Consistency, so the blend can't move, with the
incumbent's status (IM_CHECK; with his own it repeats his matches), and prints that status gap beside the one in `swap`.

swap-follow [--parts reputation,ca_fee_nation] [--batches 24]: Zaccagni with one FOLLOW_PARTS group of the incumbent's
at a time (the parts played batch by batch, in the order given); prints what each costs him against his own matches.

swap-patch --patch sel|talk [--batches 24]: which world-reputation reader carries the rep_world gap? Patches fm.exe so
that reader reads current reputation in place of world (PATCHES: one displacement byte per read, 0x2DA -> 0x2D8; the two
versions share Zaccagni's current reputation, so the reader sees no difference), plays Zaccagni and "+rep_world" with it,
and restores the bytes after. If the gap goes, that reader carries it. The profile 0 replay runs before patching.
"""

import contextlib
import csv
import ctypes
import subprocess
import itertools
import json
import math
import statistics
import sys
from pathlib import Path

sys.path[:0] = [str(Path(__file__).resolve().parent), str(Path(__file__).resolve().parents[1])]
import af_strikers as af
import bpd_players as bpd
import dm_players as dm
import inside_forward_roles as ifr
import role_weights as rw

FOLDER = rw.RESULTS / "if-attack"
SOURCE = rw.RESULTS / "fb-attack"
OPPONENTS = ("Arsenal", "Leverkusen", "Woking")
SLOTS = (5, 10)  # AML, AMR
PLAN = "home.manager.tactic.plan[0]"
CHECK_STATS = ("crosses_attempted", "crosses_completed", "dribbles", "corners", "attacking_free_kicks", "key_passes")


def named(fields):
    out = {}
    for f in fields:
        if f.get("name"):
            out.setdefault(f["name"], f)  # the first of a name: later ones are other structures
    return out


def switch_to_attack(fixture):
    n = named(fixture["fields"])
    position, role = n[f"{PLAN}.slot[5].position"]["u32"], n[f"{PLAN}.slot[5].role"]
    assert position == ifr.WIDE[5] and role["u64"] == ifr.ROLE["S"], "slot 5 isn't the AML on Inside Forward (Support)"
    old, new = ifr.familiarity_key(position, ifr.ROLE["S"]), ifr.familiarity_key(position, ifr.ROLE["A"])
    role["u64"] = ifr.ROLE["A"]
    bits = n[f"{PLAN}.slot[5].player_instructions[inside_forward].bits[0]"]
    bits["u32"] &= ~ifr.FURTHER_FORWARD
    entries = "home.player[5].tactical_familiarity.position_role_duty"
    keys = [n[f"{entries}[{i}].key"] for i in range(n[entries + ".count"]["u32"])]
    assert [k["u16"] for k in keys].count(old) == 1 and new not in [k["u16"] for k in keys], [k["u16"] for k in keys]
    i = next(i for i, k in enumerate(keys) if k["u16"] == old)
    keys[i]["u16"] = new
    n[f"{entries}[{i}].amount"]["u32"] = 10000


def fixtures(_args):
    for o in OPPONENTS:
        target = FOLDER / o / "fixture.json"
        if target.is_file():
            continue
        fixture = json.loads((SOURCE / o / "fixture.json").read_text(encoding="utf-8"))
        switch_to_attack(fixture)
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(json.dumps(fixture, ensure_ascii=False), encoding="utf-8")
        print(f"{target} written")


def check(_args):
    fm24ctl = rw.find_fm24ctl()
    # 1. the harness repeats a stored Full-Back profile exactly
    stored = next(r for r in rw_rows(SOURCE / "Arsenal" / "profiles.csv") if r["profile"] == "0")
    fixture = json.loads((SOURCE / "Arsenal" / "fixture.json").read_text(encoding="utf-8"))
    for k, slot in enumerate((4, 8)):
        rw.apply_profile(rw.ratings_of(fixture, slot), rw.profile(k, role="fb"))
    variant = FOLDER / "replay.json"
    variant.write_text(json.dumps(fixture, ensure_ascii=False), encoding="utf-8")
    row = rw.play(fm24ctl, variant, stored["seeds"], 20, rw.uid_of(fixture, 4), "--keep-build", stats=rw.FB_STATS,
                  others={"8": rw.uid_of(fixture, 8)})
    changed = {k: (stored[k], str(v)) for k, v in row.items() if stored[k] != str(v)}
    if changed:
        raise SystemExit(f"Full-Back profile 0: the replay differs (stored, now): {changed}")
    print("Full-Back profile 0 against Arsenal: replay identical", flush=True)
    # 2. the duty edit is read, and 3. what each winger does
    for o in OPPONENTS:
        rows = {}
        for name, path in (("support", SOURCE / o / "fixture.json"), ("attack", FOLDER / o / "fixture.json")):
            fixture = json.loads(path.read_text(encoding="utf-8"))
            variant.write_text(json.dumps(fixture, ensure_ascii=False), encoding="utf-8")
            rows[name] = rw.play(fm24ctl, variant, "1-20", 20, rw.uid_of(fixture, 5), "--keep-build", stats=CHECK_STATS,
                                 others={"10": rw.uid_of(fixture, 10)})
        a, s = rows["attack"], rows["support"]
        print(f"{o}: support xG {s['xg_for']}-{s['xg_against']}, attack {a['xg_for']}-{a['xg_against']}; "
              f"{'changed' if a != s else 'IDENTICAL (duty edit not read?)'}")
        for side, p in (("AML", ""), ("AMR", "10_")):
            print(f"  {side} (attack fixture): " + ", ".join(f"{k} {a[p + k]}" for k in (*rw.PLAYER_OUTCOMES, *CHECK_STATS)), flush=True)
    variant.unlink(missing_ok=True)


def rw_rows(path):
    with path.open(encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))


# FM24's Inside Forward lists (role_attr_class_inside_forward, sub_1419D0FB0), Attack duty
KEY = ("dribbling", "finishing", "off_the_ball", "first_touch", "technique", "anticipation", "acceleration", "agility")
PREFERABLE = ("long_shots", "passing", "flair", "work_rate", "stamina", "pace", "balance", "composure")

# as the user gave it (2026-12-21), PL 3.1 AML/R
PL31 = ("((((pace ^ 0.9) * 1.3) * 55.70) + (((acceleration ^ 0.89) * 1.3) * 49.51) + ((pace * acceleration) * 0.401) + "
        "(((jumping_reach ^ 1.4) / 2.7) * 35.98) + ((pace * jumping_reach) * 0.153) + (((work_rate ^ 0.84) * 1.3) * 36.36) + "
        "(((finishing ^ 1.9) / 10) * 19.79) + (((balance ^ 0.9) * 1.3) * 8.29) + (((anticipation ^ 0.9) * 1.3) * 23.90) + "
        "(((professionalism ^ 0.9) * 1.3) * 22.28) + (((dribbling ^ 0.9) * 1.3) * 22.01) + (((agility ^ 0.9) * 1.3) * 19.99) + "
        "((consistency - (pace / 4)) * 19.82) + concentration * 16.15 + (((determination ^ 0.9) * 1.3) * 17.72) + "
        "(((composure ^ 0.9) * 1.3) * 16.30) + (((stamina ^ 0.87) * 1.3) * 12.58) + (((ambition ^ 0.9) * 1.3) * 11.08) + "
        "((((heading * jumping_reach) / heading) * 1.2) * 10.03) + ((important_matches + (pace / 4)) * 10.00) + "
        "(((passing ^ 1.9) / 10) * 8.28) + (((leadership ^ 2) / 10) * 12.65) + (((temperament ^ 0.87) * 1.3) * 6.99) + "
        "((vision * 3.48) / passing) + (((first_touch ^ 0.9) * 1.3) * 6.74) + (((pressure ^ 0.87) * 1.3) * 6.4) + "
        "((strength + (jumping_reach / 10)) * 6.25) + (((long_shots ^ 1.9) / 10) * 6.00) + (((aggression ^ 0.84) * 1.3) * 4.23) + "
        "(((crossing ^ 1.9) / 10) * 5.29) + (((adaptability ^ 0.9) * 1.3) * 4.67) + left_foot * 4.17 + "
        "(((sportsmanship ^ 0.87) * 1.3) * 3.79) + (((positioning ^ 0.9) * 1.3) * 3.62) + teamwork * 2.92 + right_foot * 2.81 + "
        "loyalty * 2.72 + (((free_kicks ^ 1.9) / 10) * 2.32) + (((technique ^ 1.9) / 10) * 1.82) + (((tackling ^ 1.9) / 10) * 0.75) + "
        "bravery * 0.58 + versatility * 0.55 + (((corners ^ 1.9) / 10) * 0.49) - marking * 1.82 - off_the_ball * 2.88 - "
        "(dirtiness * 6.65 * ((aggression - sportsmanship)/20)) - ((decisions - (passing / 4)) * 7.63) - "
        "(((long_throws ^ 0.86) * 1.3) * 9.18) - (((injury_proneness ^ 1.4) / 2.7) * (60 - natural_fitness))) / 82")
PL31M = PL31.replace("(aggression - sportsmanship)", "(aggression - 10)")
for term_ in dm.DROPPED:  # the match-only edit; every dropped term has the DM's number here
    assert PL31M.count(term_) == 1, term_
    PL31M = PL31M.replace(term_, "")

FM27 = {"pace": 100, "acceleration": 80.75, "stamina": 49, "jumping_reach": 45.75, "dribbling": 36.5, "anticipation": 35.5,
        "strength": 29.5, "concentration": 27.75, "finishing": 26, "balance": 19, "long_shots": 19, "pressure": 17.75,
        "consistency": 13.5, "agility": 12, "work_rate": 10.25, "professionalism": 8, "weak": 7.75, "vision": 5.25,
        "sportsmanship": 4.25}


def describe(q, fields):
    ca = next(x["u16"] for x in fields if x.get("name", "").endswith("current_ability"))
    return {"ca": ca, "pos_amr": round(q["pos_amr"] * 5),  # stored 1-20, not five per point
            "pace": q["pace"], "acceleration": q["acceleration"], "dribbling": q["dribbling"], "finishing": q["finishing"],
            "key": round(statistics.mean(q[a] for a in KEY), 1)}


def in_profile_order(function):
    """Runs a dm/bpd function that pairs slots with profile columns with the AML (the profiles' first slot) first."""
    def wrapped(*args):
        saved = dm.SLOT, dm.OTHER, dict(bpd.SIDES)
        dm.SLOT, dm.OTHER = SLOTS
        bpd.SIDES.clear()
        bpd.SIDES["right"] = SLOTS
        try:
            return function(*args)
        finally:
            dm.SLOT, dm.OTHER = saved[:2]
            bpd.SIDES.clear()
            bpd.SIDES.update(saved[2])
    return wrapped


def without_corners(weights):
    """Corners stays in the fit but out of every formula: the AML, who takes every corner, measured +0.0025 ± 0.0035,
    and the AMR takes none, so his can't matter (KB note, full run)."""
    def wrapped(*args):
        weights(*args)
        for f in bpd.FITTED:
            path = bpd.FOLDER / f"weights-{f}.csv"
            rows = rw_rows(path)
            with path.open("w", encoding="utf-8", newline="") as out:
                csv.writer(out).writerows([("attribute", "weight"), *((r["attribute"], r["weight"]) for r in rows if r["attribute"] != "corners")])
    return wrapped


def replay_design_profile():
    """Replays design profile 0 against the first opponent (slots 5 and 10) and stops unless it repeats exactly."""
    fm24ctl = rw.find_fm24ctl()
    stored = next(r for r in rw_rows(FOLDER / OPPONENTS[0] / "profiles.csv") if r["profile"] == "0")
    fixture = json.loads((FOLDER / OPPONENTS[0] / "fixture.json").read_text(encoding="utf-8"))
    for k, slot in enumerate(SLOTS):
        rw.apply_profile(rw.ratings_of(fixture, slot), DRAWN[k])
    variant = FOLDER / "replay.json"
    variant.write_text(json.dumps(fixture, ensure_ascii=False), encoding="utf-8")
    row = rw.play(fm24ctl, variant, stored["seeds"], rw.seed_count(stored["seeds"]), rw.uid_of(fixture, 5), "--keep-build",
                  stats=rw.IF_STATS, others={"10": rw.uid_of(fixture, 10)})
    variant.unlink()
    changed = {k: (stored[k], str(v)) for k, v in row.items() if stored[k] != str(v)}
    if changed:
        raise SystemExit(f"{OPPONENTS[0]} profile 0: the replay differs from `design` (before, now): {changed}")
    print(f"{OPPONENTS[0]} profile 0: replay identical", flush=True)


DRAWN = [rw.profile(k, role="if") for k in range(2)]

# Swap test: is what the formulas miss in Zaccagni inside the 34 varied attributes or outside them (traits first)?
ZACCAGNI = 43125343
PARTS = {  # name: (ratings, other fields) a version takes from the other player
    "34": ([a for a in rw.VARIED if a != "weak_foot"] + ["left_foot", "right_foot"], []),  # rw.VARIED before setup(): no Corners
    "traits": ([], ["traits"]),
    "personality": ([], [f"personality.{v}" for v in ("pressure", "professionalism", "loyalty", "ambition", "adaptability",
                                                      "sportsmanship", "temperament")]),
    "age": ([], ["age"]),
    # the derived leadership_value and ability stay the incumbent's in every version, as in every injected fixture
    "hidden": (["important_matches", "leadership", "injury_proneness", "versatility"], []),
    "status": ([], ["current_ability", "home_reputation", "current_reputation", "world_reputation", "last_transfer_fee",
                    "nationality"]),  # the Advanced Forward's and Sweeper Keeper's status group
}
SWAPS = {f"{uid or 0}{part and '+' + part}": (uid, part) for part in ("", *PARTS) for uid in (None, ZACCAGNI)}
# "~im": Important Matches := Consistency. Only "+status" is played: Zaccagni's own "~im" matches repeat his own exactly
IM_CHECK = {f"{ZACCAGNI}~im+status": (ZACCAGNI, "status")}
# Follow-ups, Zaccagni's direction only (where status showed): which part of status, and of the leftover +0.022?
FOLLOW_PARTS = {
    "reputation": ([], ["home_reputation", "current_reputation", "world_reputation"]),
    "rep_current": ([], ["current_reputation"]),
    "rep_world": ([], ["world_reputation"]),
    "ca_fee_nation": ([], ["current_ability", "last_transfer_fee", "nationality"]),
    "positions": ([a for a in ("pos_gk", "pos_sw", "pos_dl", "pos_dc", "pos_dr", "pos_dm", "pos_ml", "pos_mc", "pos_mr", "pos_aml",
                                "pos_amc", "pos_amr", "pos_st", "pos_wbl", "pos_wbr")], ["preferred_position"]),
    "set_pieces": (["penalty_taking", "free_kicks", "corners", "long_throws"], []),
}
FOLLOW = {f"{ZACCAGNI}+{part}": (ZACCAGNI, part) for part in FOLLOW_PARTS}
# fm.exe RVAs of the low displacement byte (0xDA) of every in-match read of world reputation (MATCH_PLAYER+0x2DA), by reader
PATCHES = {
    "sel": [0x1B69A28, 0x1B683DA],  # MatchPlayer_SelectionScore, MatchPlayer_SelectionScoreOld
    "talk": [0x1AECCF6, 0x1AED2C5, 0x1AF1AD0, 0x1AF1E04, 0x1AF355A, 0x1AF3FBB, 0x1AF772D, 0x1AF8429, 0x1AFB792],  # MatchManager_TeamTalkReactions
}
PATCHES["both"] = PATCHES["sel"] + PATCHES["talk"]
# every read of +0x2DA in the match code (0x141A00000-0x141D00000, 0x144300000-0x144600000), found 2026-12-23: the above
# plus the team-talk helpers, the motivation update, captain/jobs, the off-day threshold, match bigness, event checks
PATCHES["all"] = [0x1ADBCC7, 0x1ADBE86, 0x1AECCF6, 0x1AED2C5, 0x1AF1AD0, 0x1AF1E04, 0x1AF355A, 0x1AF3FBB, 0x1AF772D, 0x1AF8429,
                  0x1AFB792, 0x1B00889, 0x1B033D2, 0x1B0415A, 0x1B04757, 0x1B04C00, 0x1B1D75A, 0x1B3605B, 0x1B3A7BC, 0x1B3A838,
                  0x1B540BE, 0x1B543C5, 0x1B54AC7, 0x1B54D16, 0x1B54FC9, 0x1B5535E, 0x1B55A7C, 0x1B55D4D, 0x1B55EDE, 0x1B56114,
                  0x1B683DA, 0x1B69A28, 0x1B6E3C0, 0x44834DD, 0x448406A, 0x44841EB]
# all but one candidate reader blinded: that reader alone then carries whatever gap is left
LIVE = {
    "strength": [0x1ADBCC7, 0x1ADBE86],  # MatchManager_UpdatePerceivedStrength
    "offday": [0x1B540BE, 0x1B543C5],  # sub_141B52610, the team-talk / full-time off-day weight update
    "talk": [*PATCHES["talk"], 0x1B00889, 0x1B033D2, 0x1B0415A, 0x1B04757, 0x1B04C00],  # team-talk reactions and helpers
}
assert all(set(v) <= set(PATCHES["all"]) for v in LIVE.values())
PATCHES.update({f"all_but_{k}": [x for x in PATCHES["all"] if x not in v] for k, v in LIVE.items()})


@contextlib.contextmanager
def patched(name, old=0xDA, new=0xD8):
    """Rewrites PATCHES[name] in the running fm.exe from old to new (checking every byte first) and restores them after."""
    k32, psapi = ctypes.WinDLL("kernel32", use_last_error=True), ctypes.WinDLL("psapi", use_last_error=True)
    k32.OpenProcess.restype = ctypes.c_void_p
    for f in (k32.ReadProcessMemory, k32.WriteProcessMemory):
        f.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p]
    k32.VirtualProtectEx.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.c_ulong, ctypes.c_void_p]
    k32.FlushInstructionCache.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t]
    psapi.EnumProcessModulesEx.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_ulong, ctypes.c_void_p, ctypes.c_ulong]
    out = subprocess.run(["tasklist", "/fi", "imagename eq fm.exe", "/fo", "csv", "/nh"], capture_output=True, text=True).stdout
    pids = [int(line.split('","')[1]) for line in out.splitlines() if line.startswith('"fm.exe"')]
    if len(pids) != 1:
        raise SystemExit(f"need exactly one fm.exe, found {len(pids)}")
    process = k32.OpenProcess(0x0438, False, pids[0])  # VM_OPERATION | VM_READ | VM_WRITE | QUERY_INFORMATION
    if not process:
        raise OSError(ctypes.get_last_error(), "OpenProcess")
    base, size = ctypes.c_void_p(), ctypes.c_ulong()
    if not psapi.EnumProcessModulesEx(process, ctypes.byref(base), ctypes.sizeof(base), ctypes.byref(size), 3):
        raise OSError(ctypes.get_last_error(), "EnumProcessModulesEx")

    def poke(want, value):
        for rva in PATCHES[name]:
            at, byte, protect = base.value + rva, ctypes.c_ubyte(), ctypes.c_ulong()
            if not k32.ReadProcessMemory(process, at, ctypes.byref(byte), 1, None) or byte.value != want:
                raise SystemExit(f"fm.exe+{rva:#x}: expected {want:#x}, found {byte.value:#x}; nothing more written")
            ok = (k32.VirtualProtectEx(process, at, 1, 0x40, ctypes.byref(protect))
                  and k32.WriteProcessMemory(process, at, ctypes.byref(ctypes.c_ubyte(value)), 1, None)
                  and k32.VirtualProtectEx(process, at, 1, protect.value, ctypes.byref(ctypes.c_ulong())))
            if not ok:
                raise OSError(ctypes.get_last_error(), f"patching fm.exe+{rva:#x}")
            k32.FlushInstructionCache(process, at, 1)

    poke(old, new)
    print(f"patched {name}: {len(PATCHES[name])} reads of world reputation now read current", flush=True)
    try:
        yield
    finally:
        poke(new, old)  # shortcut: a failed write mid-list leaves earlier bytes patched; restart the game if it says so
        print(f"restored {name}", flush=True)
        k32.CloseHandle(ctypes.c_void_p(process))


def swapped(fm24ctl, opponent, version):
    uid, part = {**SWAPS, **IM_CHECK, **FOLLOW, f"{ZACCAGNI}~im": (ZACCAGNI, "")}[version.split("@")[0]]
    fixture = af.load(dm.make_fixture(fm24ctl, opponent, uid))
    if part:
        other = af.load(dm.make_fixture(fm24ctl, opponent, ZACCAGNI if uid is None else None))
        ratings, names = {**PARTS, **FOLLOW_PARTS}[part]
        theirs = rw.ratings_of(other, dm.SLOT)
        rw.ratings_of(fixture, dm.SLOT).update({a: theirs[a] for a in ratings})
        source, target = ({x["name"]: x for x in f["fields"] if "name" in x} for f in (other, fixture))
        for name in names:
            name = f"home.player[{dm.SLOT}].{name}"
            width = next(key for key in source[name] if key in ("u8", "u16", "u32", "u64"))
            target[name][width] = source[name][width]  # the loader reads the number; a "flags" list is only a note
    if "~im" in version:
        ratings = rw.ratings_of(fixture, dm.SLOT)
        ratings["important_matches"] = ratings["consistency"]
    return fixture


def effects(cells):
    """{part: (effect, se)} from {version: (mean, se)}: a part's effect is the mean of adding it to the incumbent and
    taking it from Zaccagni; "all but the 34" likewise, and "together" what the 34 and the rest gain only combined."""
    i, k = "0", str(ZACCAGNI)

    def contrast(scale, *signs):
        return scale * sum(s * cells[v][0] for s, v in signs), scale * math.hypot(*(cells[v][1] for _, v in signs))

    return {**{p: contrast(0.5, (1, f"{i}+{p}"), (-1, i), (1, k), (-1, f"{k}+{p}")) for p in PARTS},
            "all but the 34": contrast(0.5, (1, k + "+34"), (-1, i), (1, k), (-1, i + "+34")),
            "together": contrast(1, (1, k), (1, i), (-1, i + "+34"), (-1, k + "+34"))}


def swap(batches, versions=SWAPS, patch=None):
    real = bpd.FOLDER / "real" / "right"
    table = real / "swap.csv"
    earlier = [r for r in rw_rows(real / "matches.csv") if r["uid"] in SWAPS]
    if batches:
        replay_design_profile()
        stack = contextlib.ExitStack()
        if patch:
            stack.enter_context(patched(patch))
        fm24ctl = rw.find_fm24ctl()
        done = {(r["opponent"], r["uid"], int(r["batch"])) for r in (*earlier, *(rw_rows(table) if table.is_file() else []))}
        variant = real / "swap-variant.json"
        for batch, opponent, version in itertools.product(range(batches), dm.OPPONENTS, versions):
            if (opponent, version, batch) in done:
                continue
            fixture = swapped(fm24ctl, opponent, version)
            af.save(fixture, variant)
            first = 2001 + batch * dm.BATCH
            row = rw.play(fm24ctl, variant, f"{first}-{first + dm.BATCH - 1}", dm.BATCH, rw.uid_of(fixture, dm.SLOT), "--keep-build")
            af.append(table, {"opponent": opponent, "uid": version, "batch": batch, **row})
            print(f"batch {batch} {opponent} {version}: {af.outcome(row):+.3f}", flush=True)
        variant.unlink(missing_ok=True)
        stack.close()
    rows = earlier + (rw_rows(table) if table.is_file() else [])
    if versions is IM_CHECK:
        return im_check_report(rows)
    if versions is not SWAPS:
        return follow_report(rows, [v for v in versions if "+" in v], f"{ZACCAGNI}@{patch}" if patch else str(ZACCAGNI))
    cells = {v: dm.mean_se(rows, v) for v in SWAPS}
    print(f"{min(len([r for r in rows if r['uid'] == v and r['opponent'] == o]) for v in SWAPS for o in dm.OPPONENTS)} batches of "
          f"{dm.BATCH} per version and opponent; gain over the incumbent per match ±95% (0: incumbent; +part: with the other's)")
    for v, (mean, se) in cells.items():
        if v != "0":
            print(f"  {v:<16} {mean - cells['0'][0]:+.3f} ± {1.96 * math.hypot(se, cells['0'][1]):.3f}")
    predicted = next(r for r in rw_rows(real / "predictions.csv") if r["uid"] == str(ZACCAGNI))
    print(f"effect of each part ±95% (for the 34: positive predicts {float(predicted['positive']):+.3f}, fm27_line {float(predicted['fm27_line']):+.3f})")
    for name, (effect, se) in effects(cells).items():
        print(f"  {name:<16} {effect:+.3f} ± {1.96 * se:.3f}")


def im_check_report(rows):
    """The status gap (own status − the incumbent's) for Zaccagni as he is and with Important Matches = Consistency, paired
    by batch and opponent. At his reputation Important Matches isn't read (his "~im" matches repeat his own exactly, checked
    here), so his own matches stand in for "~im"."""
    k = str(ZACCAGNI)
    by = {v: {(r["opponent"], r["batch"]): r for r in rows if r["uid"] == v} for v in (k, k + "~im", k + "+status", k + "~im+status")}
    same = by[k].keys() & by[k + "~im"].keys()
    print(f"Zaccagni with Important Matches = Consistency repeats his own matches in "
          f"{sum(by[k][x] == {**by[k + '~im'][x], 'uid': k} for x in same)} of {len(same)} batches")
    print("Zaccagni's status gap (with his own − with the incumbent's), per match ±95%, paired by batch and opponent")
    for label, other in (("as he is", k + "+status"), ("IM = Consistency", k + "~im+status")):
        keys = sorted(by[k].keys() & by[other].keys())
        gaps = [af.outcome(by[k][x]) - af.outcome(by[other][x]) for x in keys]
        print(f"  {label:<17} {statistics.mean(gaps):+.3f} ± {1.96 * statistics.stdev(gaps) / math.sqrt(len(gaps)):.3f} ({len(keys)} batches)")


def follow_report(rows, versions, k=str(ZACCAGNI)):
    """What each follow-up version costs Zaccagni (his own, k − the version), paired by batch and opponent."""
    own = {(r["opponent"], r["batch"]): af.outcome(r) for r in rows if r["uid"] == k}
    print("What Zaccagni loses with the incumbent's values (his own − the version), per match ±95%, paired by batch and opponent")
    for v in versions:
        his = {(r["opponent"], r["batch"]): af.outcome(r) for r in rows if r["uid"] == v}
        gaps = [own[x] - his[x] for x in sorted(own.keys() & his.keys())]
        if len(gaps) > 1:
            print(f"  {v:<28} {statistics.mean(gaps):+.3f} ± {1.96 * statistics.stdev(gaps) / math.sqrt(len(gaps)):.3f} ({len(gaps)} batches)")


def swap_self_test():
    k = str(ZACCAGNI)  # 34 worth 0.3, the rest 0.1: traits 0.06, age 0.04, personality nothing
    e = effects({v: (m, 0.1) for v, m in {"0": 0.0, k: 0.4, "0+34": 0.3, k + "+34": 0.1, "0+traits": 0.06, k + "+traits": 0.34,
                                           "0+personality": 0.0, k + "+personality": 0.4, "0+age": 0.04, k + "+age": 0.36,
                                           "0+hidden": 0.0, k + "+hidden": 0.4, "0+status": 0.0, k + "+status": 0.4}.items()})
    assert [round(v, 9) for v, _ in e.values()] == [0.3, 0.06, 0.0, 0.04, 0.0, 0.0, 0.1, 0.0] and abs(e["together"][1] - 0.2) < 1e-9
    assert len(PARTS["34"][0]) == 35 and "corners" not in PARTS["34"][0]


def setup():
    """Points bpd_players at this role. Its code reads VARIED and TERMS from role_weights, so Corners goes in there
    (in this process only)."""
    rw.VARIED, rw.TERMS = [*rw.VARIED, *rw.IF_EXTRA], (*rw.TERMS, *rw.IF_EXTRA)
    for name, value in {
        "FOLDER": FOLDER, "SIDES": {"right": (10, 5)}, "NAME": "inside forward", "FITTED": ("fit", "blend", "positive"), "SIDED": (),
        "KEY": KEY, "PREFERABLE": PREFERABLE, "PL31M": PL31M, "FM27": FM27, "FM27_SYNERGY": 12.5, "describe": describe, "__doc__": __doc__,
        "CURVES": {k: af.FM27[k][1] if k in af.FM27 else dm.LINE for k in FM27},
        "CODES": {name: compile(text.replace("^", "**"), name, "eval") for name, text in (("pl31", PL31), ("pl31m", PL31M))},
    }.items():
        assert hasattr(bpd, name), name
        setattr(bpd, name, value)
    dm.profile_scales = in_profile_order(dm.profile_scales)
    bpd.weights = without_corners(in_profile_order(bpd.weights))
    dm.replay_profile = replay_design_profile


if __name__ == "__main__":
    if sys.argv[1:2] in (["fixtures"], ["check"]):
        {"fixtures": fixtures, "check": check}[sys.argv[1]](None)
    elif sys.argv[1:2] in (["swap"], ["swap-im"], ["swap-follow"], ["swap-patch"]):
        import argparse
        parser = argparse.ArgumentParser(description="swap test; see the module docstring")
        parser.add_argument("mode")
        parser.add_argument("--parts", default="reputation,ca_fee_nation", help="swap-follow: FOLLOW_PARTS names, in order")
        parser.add_argument("--patch", choices=PATCHES, help="swap-patch: the world-reputation reader to blind")
        parser.add_argument("--batches", type=int, default=24, help="per version and opponent, 100 matches each; 0 only prints")
        swap_self_test()
        setup()
        bpd.configure()
        args = parser.parse_args()
        follow = {f"{ZACCAGNI}+{p}": FOLLOW[f"{ZACCAGNI}+{p}"] for p in args.parts.split(",")}
        blind = {f"{ZACCAGNI}@{args.patch}": (ZACCAGNI, ""), f"{ZACCAGNI}+rep_world@{args.patch}": (ZACCAGNI, "rep_world")}
        if args.mode == "swap-patch" and not args.patch:
            parser.error("swap-patch needs --patch")
        swap(args.batches, {"swap": SWAPS, "swap-im": IM_CHECK, "swap-follow": follow, "swap-patch": blind}[args.mode],
             args.patch if args.mode == "swap-patch" else None)
    else:
        setup()
        sys.exit(bpd.main())
