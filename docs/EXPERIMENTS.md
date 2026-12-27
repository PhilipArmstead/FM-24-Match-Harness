# Running experiments

How to set up and run your own experiments on a player's training and development: compare schedules, foci, intensity, match time and so on. The commands are documented in full in the [CLI reference](CLI.md); this guide is the workflow around them. Match-engine experiments (one fixture, many seeds) are covered briefly at the end.

## 1. Before you start

- FM24 must be running, with a save loaded and the game **idle** (not processing). The harness must be built (`bash scripts/build.sh`, [development guide](DEVELOPMENT.md)); `fm24ctl.exe` is in `bin/`.
- **Save first.** `develop` works on the game's real player. Afterwards, **reload without saving**: see "Simulate a player's development" in the [CLI reference](CLI.md).
- Run **one `develop` at a time**, and don't advance the game while one runs.
- If a command misbehaves, check `%LOCALAPPDATA%\fm24-harness\harness.log`. Every job is logged there.

## 2. Pick the player and export them

Find the player's unique ID with `fm24ctl list-players`, or `fm24ctl get-next-fixture` for your own squad. Then export everything the development routine reads:

```powershell
cd bin
.\fm24ctl.exe get-development 2000334661 george.json
```

This file is your **baseline**. Copy it into the experiment's folder (§6) and keep it unchanged: every variant is built from it. Starting every variant from one file is what makes them comparable, even if the save changes later.

## 3. Make a variant

Edit a copy of the baseline. The fields you will normally change (all described in the CLI reference, under `get-development`):

| Field | Use |
|---|---|
| `schedule.week1` … `schedule.weekN` | the week(s) trained: 21 sessions, `day1.slot1` … `day7.slot3`; weeks rotate 1, 2, … N, 1. Remove them all to train on the club's own schedules |
| `training_intensity` | 1 normal, 2 double, 254 half, 255 the team's workload |
| `training_focus`, or `training_focus.month1` … | the additional focus (IDs in the CLI reference; 255 none) |
| `training_role` | position/role/duty training |
| `match_points.month1` … | match points per simulated month (later months repeat the last). Without them the player plays no matches, which strongly reduces growth (KB "FM24 Training — Attribute Growth" §20). `matches.monthN.count`/`.minutes` add match sharpness |
| `injury.windowN.start`/`.days` | a planned injury |
| `coaching`, `coach_workload`, `training_facilities` | staff and facilities |
| `ratings`, `current_ability`, `potential_ability`, `personality.*` | "what if" changes to the player |

Leave the fields under `// here be dragons` alone. Session names are the game's (`"Team Physical"`, `"Match Prep Match Practice"`, `"Team Bonding"`…); an unknown name is an error. `develop` doesn't enforce the game's per-week session limits, so it's up to you whether a variant respects them. The viewer's **Training** tab can edit these files too.

## 4. Run it

```powershell
.\fm24ctl.exe develop variant.json 60 1-100 variant.csv                        # mean over seeds, one row a month
.\fm24ctl.exe develop variant.json 60 1-100 variant-seeds.csv --per-seed-breakdown   # one row per seed and month
```

- **Months:** month 1 ends on the player's next development day, with only the weekly training before it, so it may train nothing. Compare from month 2 on.
- **Seeds:** use the **same seed range for every variant**. Then each seed is a paired comparison and the differences are less noisy. 100 seeds is a good default.
- **Output:** CA, PA, height, weight, sharpness, the 11 training progress values and the 69 ratings on the internal 1–100 scale. Divide by 5 for the 1–20 scale the game shows. Then the 8 personality values and, for each role, its rating that month averaged over the seeds and the change since month 0 (blank below 15 familiarity; see the [CLI reference](CLI.md)).
- A 60-month × 100-seed run takes from about a second to half a minute.

For a quick look at one week's training without developing (loads, targets, which categories are capped), use `fm24ctl preview-training variant.json week.csv`.

## 5. Compare fairly

- **CA stops at PA.** If every variant reaches PA, CA can't separate them; only where the ability went can. Use a shorter horizon (e.g. 12–24 months), a player with more headroom, or a score over attributes (§6).
- **Know the noise.** Run the baseline twice with different seed ranges (e.g. `1-100` and `101-200`). A difference smaller than the gap between those two runs isn't real. With `--per-seed-breakdown` you can compute a per-seed spread.
- **Change one thing at a time**, or the comparison can't say which change mattered.
- **What `develop` doesn't simulate** (KB "Attribute Growth", Start here table): the game's own focus changes, injuries happening, rest periods, coaching recomputed, the match accumulators, morale/happiness drift. A variant that depends on these won't show its effect.
- **Calendar matters.** Weeks are dated from the game's date, so the club's rest days, the off-season and training camps (×1.15 load, KB "FM24 Training — Schedule Combinations and Timing") fall on their real dates. A file schedule replaces the club's sessions but not the rest-day mask.
- To check `develop` against the game itself, use `fm24ctl seed-development` (CLI reference).

## 6. Automate a set of variants

For more than a handful of runs, use a small script that builds each variant from the baseline, runs it, scores it and caches the result. The training optimisation for Jonathan George is the template: `results/training_optimisation/2026-12-10/`.

| File | What it does | What to change for a new experiment |
|---|---|---|
| `exp.py` | `build()` edits the baseline (intensity, focus, `schedule.week1`, `match_points.month1`) by text substitution; `evaluate()` runs `develop … --per-seed-breakdown`, scores, caches in `cache.json` and appends to `log.txt`; modes `eval` (one setup), `search` (focus sweep + steepest-ascent climb over the free slots) and `order` (slot-order check) | `BASE_FILE`, `MONTHS`, `SEEDS`, `FIXED` (slots you fix), `FREE`, `LIMIT` (per-week limits; `eval` ignores them), `build()` for any other fields |
| `score.py` | `score_csv(path, month)` → (mean score, mean CA, seeds): the user's overall-ability formula from the ratings ÷5 at one month, averaged over seeds | the formula, and `PERSONALITY`, which is hard-coded for George (personality doesn't change in `develop`) |
| `HANDOVER.md` | setup, results and open items | write one for each experiment |

To start a new one:

```powershell
mkdir results\training_optimisation\<date>
copy results\training_optimisation\2026-12-10\exp.py, results\training_optimisation\2026-12-10\score.py results\training_optimisation\<date>\
copy bin\george.json results\training_optimisation\<date>\base.json
# edit BASE_FILE, FIXED/FREE/LIMIT, MONTHS/SEEDS in exp.py, and the formula in score.py
python exp.py eval 9 "Team Physical*2" "Team Rest*12"    # focus, then the free slots; "Name*N" repeats
python exp.py search
```

`exp.py` deletes each per-seed CSV after scoring it. Keep it (remove the `os.remove(out)` line) if you want to look at the spread between seeds. The cache key is the focus plus the sorted free sessions, so a cached setup returns at once. Delete its entry from `cache.json` to run it again.

## 7. Match-engine experiments

These run one exported fixture with many seeds through the match engine (`fm24ctl run`), not development:

1. Advance the game to the match, click "Simulate Match" and stop there (idle, before "Continue").
2. Export the fixture with `fm24ctl get-next-fixture`.
3. Edit it ([fixture guide](FIXTURE.md)).
4. Run it with `fm24ctl run fixture.json 1-300 out.csv`.

`tools/experiments/` holds ready-made sweeps. Each has its usage in its docstring and is run from `bin/` with `python -I ../tools/experiments/<script>.py`:

| Script | Sweep |
|---|---|
| `age.py`, `current_ability.py`, `player_height.py` | home players at two extremes |
| `goalkeeper.py` | the home keeper's attributes one at a time (goals conceded) |
| `manager_attributes.py`, `staff_attributes.py` | each manager/staff attribute at max or 1 |
| `match_focus.py` | every match focus combination |
| `role_weights.py` | random attribute profiles for one home slot (or two of the same role, `--slot A B`; or the keeper, `--role gk`, fitted on xG for − goals against), regression of team xG difference → attribute weights (`design`, `fit`, `score`) |
| `dm_players.py` | real Defensive Midfielders, unmodified, in the left DM slot (`role_weights.py design --slot 2 7` fixtures): candidates scored offline (`candidates`), every formula's prediction saved first (`predict`), a replay check then interleaved batches against Tinubu as baseline (`play`), order and size of the misses (`report`) |
| `gk_players.py` | the same for real goalkeepers in the Sweeper Keeper (defend) slot (`role_weights.py design --slot 0 --role gk` fixtures), outcome xG for − goals against, against the incumbent keeper |
| `af_strikers.py` | real strikers, unmodified, in the Advanced Forward slot, against the `role_weights.py` prediction (`run`, `check`, `report`); Finishing 5 vs 20 for a high- and a low-volume striker (`finishing`); two strikers with one attribute or their traits swapped (`swap`); Penalty Taking swapped (`penalties`); 12 new strikers against predictions saved beforehand, at equal morale (`fresh`); 8 strikers of a newer save, fast dribblers against target men (`ranking`); one striker with the varied attributes of the three best (`transplant`), then with their other values added by group (`groups`) and the hidden group split in four (`split`); Important Matches and Pressure 5 vs 20 (`bigmatch`, any attribute: `extremes`); everything but traits, morale, penalties and ID (`fullcopy`); 10 unseen strikers against v3 and two forum formulas, predictions saved first (`fair`); 11 strikers with Man City team-mates against Arsenal (`teammates`) |
| `stat_reliability.py` | offline, no game: how well one season's statistics repeat and track a player's effect, from the real-player tables of the role experiments |
| `inside_forward_roles.py` | the 4-2-4's two Inside Forwards: Support and Attack duties in all four pairings, or with `--feet` one player copied to both wings with natural and opposite better feet (`check`, a seed range, `--report`) |
| `set_piece_familiarity.py` | the hidden set-piece familiarity of a human or AI side at several values, goals, xG and corners compared over the same seeds |
| `team_instructions.py` | team instruction bits, `make` then `rank` |

## 8. Record what you found

- Results go in `results/<topic>/<date>/`. It's git-ignored, because it holds FM database content. Add a `HANDOVER.md` saying what was asked, the setup, the results table and the open items, so the experiment can be resumed.
- Anything learned about the game goes in the knowledge base (`knowledge-base/`), per `AGENTS.md`.
