# Brief: harness improvements for match-engine experiments

Written 2026-12-16 for an agent working in parallel with the Advanced Forward experiments. It lists what got in the way of those experiments, in priority order, with what "done" looks like for each. Read [AGENTS.md](../AGENTS.md), [FIXTURE.md](FIXTURE.md) (especially "The rules" and "Changing teams") and [TECHNICAL.md](TECHNICAL.md) first.

## Status (2026-12-16, branch `harness-improvements`, protocol 1.1.59)

Items 1–4 were checked in the game on 2026-12-16 after the branch was built, and Pearce's baseline still replays identically against all three opponents. Items 5–7 were investigated in the game once it was free.

| Item | State | Still to do with the game |
|---|---|---|
| 1 slot labels | done: `"slot"` note on each player block's first field (`labels.c`) checked: every player of both sides labelled, and stripping the notes re-encodes byte-identically |
| 2 per-match rows | done: `run --per-match` checked: 50 matches, every average reproduced from the per-match rows |
| 3 determinism check | done: `run --verify <expected.csv>` (runner only) checked: passes on a replay (5 files); fails on a hand-edited value and on a run without `--human-control` |
| 4 any fixture | done: `replace-home/-away --any-fixture` (`seedBuilder_transplant`) checked: see FIXTURE.md, "Into any fixture"; the copied side brings its players' condition and morale from the day of the build |
| 5 league position | answered: the game never sets it (−100 in its own matches too), so harness bigness matches the game's; the field is now labelled `<side>.team.league_position` and editing it works (FIXTURE.md, "Teams") | |
| 6 substitutions | answered, no code change: `run`'s default already gives the human side the assistant's substitutions without changing its instructions; `--human-control` with a Match Plan substitutes only when down to 10 (FIXTURE.md, "Substitutions and the manager's flags") | decide whether a new flag is wanted |
| 7 throughput | measured: 97% of a 100-match batch is the engine on all 11 workers; nothing worth cutting (TECHNICAL.md, "Known limits") | |

## Ground rules

- **The game may be busy.** Long experiments run through `bin/fm24ctl.exe` for hours (check with the user what is running). The harness runs one job at a time, so any game-connected command you run delays them, and anything that changes game state can spoil them. Until the user says the game is free, work offline: source, unit tests (`fm24_tests`), and fixtures already on disk.
- **Don't touch** `tools/experiments/af_strikers.py`, `tools/experiments/role_weights.py`, `tools/player_score.py` or anything under `results/`. They belong to the running work.
- **Don't run `scripts/build.sh` while an experiment runs.** It builds into `build/` and installs into `bin/`, and both are in use:
  - the harness DLL (`build/fm24-harness-<protocol>.dll`) is loaded in `fm.exe`, so relinking it fails with the file in use;
  - `bin/fm24ctl.exe` is started afresh for every batch, so an install that slipped in between two batches would change the binary partway through a test, without any error.

  Until the user says the game is free, configure your own build directory with the same CMake options as `scripts/build.sh` (e.g. `-B build-agent`), build and run `fm24_tests` from there, and never install into `bin/`. Keep `fm24_tests` passing and add tests for new behaviour (`tests/`, e.g. `player_inject_test.c`, `fixture_load_test.c`). See [DEVELOPMENT.md](DEVELOPMENT.md).
- **Every change to how matches are built must keep old results reproducible.** `af_strikers.py` replays Pearce's baseline (`replay_baseline()`) and refuses to continue if a single statistic differs. Default behaviour must stay byte-identical; new behaviour goes behind a flag or a new command.
- Update [CLI.md](CLI.md) / [FIXTURE.md](FIXTURE.md) / [TECHNICAL.md](TECHNICAL.md) with each change, and the knowledge base with anything learned about the game. Ask the user before committing.

## 1. Label each player block with its tactic slot (small)

**Problem.** A fixture lists a side's players in squad order, not by slot. In the Warrington fixtures `home.player[9]` happens to be the AF, but the DL is `[8]`, the AMR `[10]` and the PF `[6]`. Mapping a line-up to blocks took a name lookup by hand. `preferred_position` is 0 for most players.

**Wanted.** In the export, each `home/away.player[N]` block carries a note (like the existing `player` note, ignored on encode) giving its formation slot: position (GK, DL, …, ST), role and duty. The tactic slot index is at `MATCH_PLAYER+1724`. The names are in `Player_SlotSuitability` and the slot-flag table in the knowledge base note "FM24 Positioning and Off The Ball", section "Tactic-slot flags".

**Done when** `get-next-fixture` shows the slot on every starter and bench player, the encoder ignores it, and a re-encoded fixture is byte-identical to one without it.

## 2. Per-match player rows (small)

**Problem.** `run --detailed` writes player statistics averaged over the whole run. Experiments therefore play batches of 100 matches to get error bars, and can't look at single matches (for example, the matches where a player was injured early).

**Wanted.** An opt-in flag (e.g. `--per-match`) that writes one row per match per player, with the same columns plus the seed, next to the averaged file.

**Done when** the averages computed from the per-match file equal the existing averaged file for the same run.

## 3. A determinism check in `run` (small)

**Problem.** Every experiment script has to remember to replay a known baseline and compare it field by field before trusting new results.

**Wanted.** `run --verify <expected.csv>`: play, compare with a previous output (results and, with `--detailed`, player statistics), and fail on any difference, naming the first one.

**Done when** it passes on a replay of an existing `--keep-build` result and fails when one value in the expected file is changed.

## 4. Put any team into any fixture (medium; the most valuable item)

**Problem.** `replace-home` and `replace-away` only work on the game's current next fixture (`error: the input is not the game's next fixture`). Every fixture exported earlier is frozen with the opponent it had. The team-mates test wanted Liverpool and Real Madrid as opponents in the old Warrington fixture and couldn't have them.

**Idea.** The harness already copies one side's block over the other's when a team plays itself (`mirrorSide` in `src/dll/seed_build.c`, using `copyRecords`). Generalise that offline:
1. export the current next fixture and `replace-away` (or `-home`) it with the wanted club, then
2. copy that side's block, in place of the same side, into any other fixture from the same save.

**Risks to check.**
- Records that refer across sides: opposition instructions per opposing player (`part_4240` in FIXTURE.md), and the other side's player indices.
- Team IDs in the header (`home_team`, `away_team`).
- Manager and team values the game derives from the opponent (FIXTURE.md notes a few unnamed manager fields that hold its reputation).
- Venue, competition and date stay the target fixture's. That's wanted, but say so in the docs.

**Done when:**
- a fixture made this way encodes, plays with `--keep-build` and replays identically, and
- copying a side into the very fixture it came from gives a byte-identical file, and
- for the same pairing, its results over a few hundred seeds agree, within noise, with a real build (`replace-away` on the current next fixture).

## 5. League position in built fixtures (small to medium)

**Problem.** In harness builds the team's league-position value (`MATCH_TEAM+132`) is −100 for every team logged, so `MATCH_TEAM__match_bigness` never adds its league-position term. How big a match is decides how much Important Matches counts against Consistency (knowledge base note "FM24 Hidden Attributes in Matches", section "Important Matches and Consistency"). So harness matches may rate as less important than the same match in the game.

**Wanted.** Find why it is −100 (not filled before the build, or filled later in the game's own flow) and fill it, or expose it as an editable field.

**Done when** a live read during a harness build shows the real table position, and the knowledge base note is updated.

## 6. Substitutions for the human side (medium)

**Problem.** With `--human-control` the managed side never substitutes, not even for an injured player. Some test matches therefore have the AF playing 83–86 minutes on average with no replacement, and nobody gets the fresh legs a real match would have.

**Wanted.** An opt-in mode where the AI makes substitutions for the human side (or follows a simple plan, e.g. "replace anyone injured"), keeping `--human-control` for everything else (tactic, instructions). Document how it changes results.

## 7. Throughput (check first)

- Check whether `run` uses every core in practice (the default is logical CPUs minus one, at most 16) and where a 100-match batch spends its time: process start, encode, build, play, writing files.
- Experiment scripts call `fm24ctl` once per batch with a full JSON file. If start-up is a large share, a way to play many variants in one call (a list of fixtures, or of edits to one fixture) would help.

**Done when** there's a measured breakdown, and either a change that speeds up a 100-match batch by a stated amount or a note saying where the time goes and why it can't be cut.

## Not recommended now

- **Writing fixtures from nothing.** A fixture is the game's own saved match object: about 46,000 fields, about 37,000 of them unnamed, many derived by the game. Building one without the game isn't realistic.
- **Building any two clubs in the game** (any competition, date, venue), by generalising how the harness borrows the human's next fixture. This is the real "any fixture" feature, but it needs reverse-engineering of how the game creates fixtures and competitions, and risks game state. Consider it only after item 4 works.
- **Shared random streams per player**, so that a changed attribute doesn't make the rest of the match random. That would cut the matches each test needs by a lot, but it's a research question about the engine's random number use, not a harness feature.
