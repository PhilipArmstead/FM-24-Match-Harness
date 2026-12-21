"""Compare the 4-2-4's two Inside Forwards by duty, or by preferred foot.

Run from anywhere with the harness built and FM24 idle:

    python -I tools/experiments/inside_forward_roles.py results/if_roles/leverkusen.json check
    python -I tools/experiments/inside_forward_roles.py results/if_roles/leverkusen.json 1-4000
    python -I tools/experiments/inside_forward_roles.py results/if_roles/leverkusen.json 1-4000 --report
    python -I tools/experiments/inside_forward_roles.py results/if_roles/leverkusen.json 1-4000 --feet

The fixture has the human's 4-2-4 at home (AML = slot 5, AMR = slot 10), exported
with get-next-fixture and given an away side with replace-away. Every condition
gets the same preparation: home players at full condition, sharpness and tactical
familiarity (position/role/duty included, for the role they play in that
condition), away players levelled as in the role-weight runs, and no home
substitutions. The conditions, named AML then AMR:

    SA  support, attack (the tactic as it is)     AS  swapped
    SS  support twice                             AA  attack twice

With --feet both play on attack, the AML's player is copied to the AMR (each keeps
his own unique ID, for the statistics) and the conditions are their better feet,
AML then AMR; the other foot gets the player's own weaker rating:

    LR  both natural (each on his better foot's wing)    RL  both opposite
    RR  both right-footed                                LL  both left-footed

Support carries "get further forward" and attack doesn't, on either side, as in
the user's tactic. "check" plays 20 seeds of SA twice and of three one-field
edits, to show that results repeat and which edits the engine reads. Finished
blocks are kept and not played again.
"""

import argparse
import csv
import json
import math
import re
import subprocess
from pathlib import Path

FM24CTL = Path(__file__).resolve().parents[2] / "bin" / "fm24ctl.exe"
BLOCK = 500  # seeds per file, the conditions taking turns
DUTIES = ("SA", "AS", "SS", "AA")
FEET = ("LR", "RL", "RR", "LL")
CONTRASTS = {
    DUTIES: [("different - same", {"SA": .5, "AS": .5, "SS": -.5, "AA": -.5}),
             ("AML attack - support", {"AS": .5, "AA": .5, "SA": -.5, "SS": -.5}),
             ("AMR attack - support", {"SA": .5, "AA": .5, "AS": -.5, "SS": -.5})],
    FEET: [("AML opposite - natural", {"RL": .5, "RR": .5, "LR": -.5, "LL": -.5}),
           ("AMR opposite - natural", {"RL": .5, "LL": .5, "LR": -.5, "RR": -.5})],
}
# What makes a player who he is, besides his ratings: the fields inject-player copies, less his ID.
COPIED = re.compile(r"(\w+_reputation|current_ability|morale|last_transfer_fee|traits|preferred_position"
                    r"|nationality|age|height|weight|personality\.\w+)")
WIDE = {5: 4096, 10: 2048}  # slot: AML and AMR position bits
ROLE = {"S": 138412032, "A": 142606336}  # Inside Forward (Support), (Attack)
FURTHER_FORWARD = 4194304
MANAGER_FLAGS = 0x21206  # human side with a Match Plan: no substitutions with --human-control
# The tactic's settings on the game's 1-20 scale, as the viewer's "Max familiarity" works them out.
SETTINGS = {"mentality": 16, "passing_style": 5, "creative_freedom": 10, "trigger_press": 20,
            "marking": 10, "tempo": 15, "width": 5}
# Familiarity key codes (KB "Training — Attribute Growth", section 16), read from the game's tables.
POSITION_CODES = {1: -15, 4: -13, 2097168: -12, 1048592: -10, 8: -9, 2097280: -7, 1048704: -5,
                  2048: 2, 4096: 6, 2113536: 8, 1064960: 10}
ROLE_CODES = {4096: -20, 16777216: -11, 16: -27, 4: -29, 134217728: -10, 2147483648: -6, 2048: -21}
DUTY_CODES = {2097152: -3, 4194304: -2, 8388608: -1}


def familiarity_key(position, role):
    duty = next(bit for bit in DUTY_CODES if role & bit)
    return (POSITION_CODES[position] & 63) | (ROLE_CODES[role - duty] & 127) << 6 | (DUTY_CODES[duty] & 7) << 13


def prepare(fixture, condition, extra=""):
    """A copy of the fixture's fields, prepared and set to the condition; `extra` is one check edit."""
    fields = [dict(f) for f in fixture["fields"]]
    named = {}
    for f in fields:
        if f.get("name"):
            named.setdefault(f["name"], f)  # the first of a name: later ones are other structures

    def put(name, value):
        f = named[name]
        width = [k for k in f if re.fullmatch(r"[ui]\d+", k)]
        if len(width) != 1:
            raise ValueError(f"{name}: not a number")
        f[width[0]] = value

    put("home.manager", MANAGER_FLAGS)
    for name in list(named):
        m = re.fullmatch(r"(home|away)\.player\[\d+\]\.(condition|sharpness\[\d\]|fatigue|morale)", name)
        if m and m[1] == "home" and m[2] != "morale":
            put(name, 0 if m[2] == "fatigue" else 10000)
        elif m and m[1] == "away" and m[2] != "fatigue":
            put(name, {"condition": 9769, "morale": 17}.get(m[2], 9505))
        m = re.fullmatch(r"(home\.player\[\d+\]\.tactical_familiarity\.(\w+)\[0\])\.setting", name)
        if m:
            put(name, SETTINGS[m[2]])
            put(m[1] + ".amount", 10000)
        if re.fullmatch(r"home\.manager\.tactic\.set_pieces\.\w+\[\d+\]\.familiarity", name):
            put(name, 100)

    if condition in FEET:
        for name in [n for n in named if n.startswith("home.player[5].") and COPIED.fullmatch(n[15:])]:
            value = next(v for k, v in named[name].items() if re.fullmatch(r"[ui]\d+", k))
            put("home.player[10]." + name[15:], value)
        ratings = named["home.player[5].ratings"]["u8map"]
        better, weaker = max(ratings["left_foot"], ratings["right_foot"]), min(ratings["left_foot"], ratings["right_foot"])
        for slot, foot in zip(WIDE, condition):
            named[f"home.player[{slot}].ratings"]["u8map"] = {
                **ratings, "pos_aml": 20, "pos_amr": 20,
                "left_foot": better if foot == "L" else weaker, "right_foot": better if foot == "R" else weaker}

    plan = "home.manager.tactic.plan[0]"
    for (slot, position), duty in zip(WIDE.items(), "AA" if condition in FEET else condition):
        if named[f"{plan}.slot[{slot}].position"]["u32"] != position:
            raise ValueError(f"slot {slot} isn't the expected wide forward")
        put(f"{plan}.slot[{slot}].role", ROLE[duty])
        bits = named[f"{plan}.slot[{slot}].player_instructions[inside_forward].bits[0]"]
        bits["u32"] = bits["u32"] & ~FURTHER_FORWARD | (FURTHER_FORWARD if duty == "S" else 0)
        if extra == "instruction" and slot == 10:
            bits["u32"] ^= FURTHER_FORWARD
    for i in range(11):
        key = familiarity_key(named[f"{plan}.slot[{i}].position"]["u32"], named[f"{plan}.slot[{i}].role"]["u64"])
        entries = f"home.player[{i}].tactical_familiarity.position_role_duty"
        count = named[entries + ".count"]["u32"]
        n = next((n for n in range(count) if named[f"{entries}[{n}].key"]["u16"] == key), 0)
        put(f"{entries}[{n}].key", key)
        put(f"{entries}[{n}].amount", 0 if extra == "role-familiarity" else 10000)
        if extra == "setting-familiarity":
            for category in SETTINGS:
                put(f"home.player[{i}].tactical_familiarity.{category}[0].amount", 0)
    return fields


def play(fixture, directory, condition, seeds, extra=""):
    name = "-".join(filter(None, (condition, extra, seeds)))
    output = directory / (name + ".csv")
    # fm24ctl writes -teams.csv only after every seed has succeeded
    if not output.with_name(name + "-teams.csv").is_file():
        variant = directory / (name + ".json")
        variant.write_text(json.dumps({**fixture, "fields": prepare(fixture, condition, extra.split("_")[0])},
                                      ensure_ascii=False), encoding="utf-8")
        subprocess.run([str(FM24CTL), "run", str(variant), seeds, str(output), "--per-match", "--keep-build",
                        "--human-control"], cwd=FM24CTL.parent, check=True, stdout=subprocess.DEVNULL)
        variant.unlink()
    return output


def read_matches(output, wide):
    """{seed: measures} from Warrington's point of view; `wide` maps a unique ID to "aml" or "amr"."""
    with output.open(encoding="utf-8", newline="") as f:
        rows = list(csv.DictReader(f))
    if any(r["finished"] != "1" for r in rows):
        raise ValueError(f"{output}: unfinished matches")
    matches = {}
    for r in rows:
        gf, ga = int(r["home_goals"]), int(r["away_goals"])
        matches[int(r["seed"])] = {"gf": gf, "ga": ga, "gd": gf - ga, "rng": r["rng_final"],
                                   "pts": 3 if gf > ga else int(gf == ga)}
    with output.with_name(output.stem + "-teams-per-match.csv").open(encoding="utf-8", newline="") as f:
        for r in csv.DictReader(f):
            matches[int(r["seed"])]["xgf" if r["side"] == "home" else "xga"] = float(r["xg"])
    with output.with_name(output.stem + "-players-per-match.csv").open(encoding="utf-8", newline="") as f:
        for r in csv.DictReader(f):
            if r["side"] == "home" and r["person_uid"] in wide:
                m, who = matches[int(r["seed"])], wide[r["person_uid"]]
                for k in ("goals", "assists", "xg", "xa", "minutes"):
                    m[f"{who}_{k}"] = float(r[k])
    for m in matches.values():
        m["xgd"] = m["xgf"] - m["xga"]
    return matches


def interval(values):
    mean = sum(values) / len(values)
    return mean, 1.96 * math.sqrt(sum((v - mean) ** 2 for v in values) / (len(values) - 1) / len(values))


def report(played, conditions):
    seeds = sorted(played[conditions[0]])
    keys = ("gf", "ga", "gd", "pts", "xgf", "xga", "xgd")
    legend = "S support, A attack" if conditions == DUTIES else "better foot: L left, R right"
    print(f"{len(seeds)} matches per condition (AML then AMR; {legend}), mean ± 95%")
    print(f"{'':<22}" + "".join(f"{k:>15}" for k in keys))
    pairs = [(b, a) for i, a in enumerate(conditions) for b in conditions[i + 1:]]
    contrasts = [(c, {c: 1}) for c in conditions] + [(f"{b} - {a}", {b: 1, a: -1}) for b, a in pairs] \
        + CONTRASTS[conditions]
    for label, weights in contrasts:
        cells = (interval([sum(w * played[c][s][k] for c, w in weights.items()) for s in seeds]) for k in keys)
        print(f"{label:<22}" + "".join(f"{m:>+9.3f}±{h:.3f}" for m, h in cells))
    print("\nwide players per match")
    wide_keys = [f"{who}_{k}" for who in ("aml", "amr") for k in ("goals", "assists", "xg", "xa", "minutes")]
    print(f"{'':<4}" + "".join(f"{k:>13}" for k in wide_keys))
    for c in conditions:
        print(f"{c:<4}" + "".join(f"{sum(m[k] for m in played[c].values()) / len(seeds):>13.3f}" for k in wide_keys))
    print(flush=True)


def check(fixture, directory, wide, conditions):
    # keys of roles whose stored familiarity is known (Dawes, Ashia, Luamba, a right-back in the KB)
    assert [familiarity_key(4096, ROLE["S"]), familiarity_key(2048, ROLE["A"]), familiarity_key(2113536, 2151677952),
            familiarity_key(4, 2097156), familiarity_key(2097168, 18874368)] == [56710, 64898, 56968, 0xB8F3, 48500]
    base = read_matches(play(fixture, directory, conditions[0], "1-20"), wide)
    extras = ("instruction", "role-familiarity", "setting-familiarity") if conditions == DUTIES else ()
    for extra in ("none_repeat", *extras):
        other = read_matches(play(fixture, directory, conditions[0], "1-20", extra), wide)
        print(f"{extra:<20} {sum(other[s]['rng'] != base[s]['rng'] for s in base)}/20 matches changed")
    for c in conditions[1:]:
        other = read_matches(play(fixture, directory, c, "1-20"), wide)
        print(f"{c:<20} {sum(other[s]['rng'] != base[s]['rng'] for s in base)}/20 matches changed")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("fixture", type=Path)
    parser.add_argument("seeds", help='"check", or one range, e.g. 1-4000')
    parser.add_argument("--report", action="store_true", help="only print the finished blocks' results")
    parser.add_argument("--feet", action="store_true", help="compare preferred feet instead of duties")
    args = parser.parse_args()
    conditions = FEET if args.feet else DUTIES
    fixture = json.loads(args.fixture.read_text(encoding="utf-8"))
    directory = args.fixture.resolve().parent
    uids = {f["name"]: str(f["u32"]) for f in fixture["fields"] if f.get("name", "").endswith(".person_uid")}
    wide = {uids["home.player[5].person_uid"]: "aml", uids["home.player[10].person_uid"]: "amr"}
    if args.seeds == "check":
        check(fixture, directory, wide, conditions)
        return
    first, last = map(int, args.seeds.split("-"))
    played = {c: {} for c in conditions}
    for start in range(first, last + 1, BLOCK):
        seeds = f"{start}-{min(start + BLOCK - 1, last)}"
        if args.report and not all((directory / f"{c}-{seeds}-teams.csv").is_file() for c in conditions):
            break
        for c in conditions:
            played[c].update(read_matches(play(fixture, directory, c, seeds), wide))
        if not args.report:
            report(played, conditions)
    if args.report:
        report(played, conditions)


if __name__ == "__main__":
    main()
