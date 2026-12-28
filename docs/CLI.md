# CLI reference

`fm24ctl.exe` exports, edits, views and simulates FM24 fixtures.

Examples use PowerShell from the executable's directory. In Command Prompt,
use `fm24ctl.exe` instead of `.\fm24ctl.exe`. Quote paths and names containing
spaces. `<...>` means a required argument; `[...]` means optional.

## Requirements and conventions

Game-connected commands need Windows 10+, FM24 running with a save loaded,
and the game **idle**, not processing. Supported builds are Steam
(PE timestamp `1744804480`) and Epic Games (`1744804949`), match engine 24.2.
Exporting or rebuilding needs the human manager's upcoming fixture.

| Invocation                     | Needs FM24?                                 | Purpose                                    |
|--------------------------------|---------------------------------------------|--------------------------------------------|
| No arguments                   | Yes                                         | Export and open the next fixture           |
| `<fixture.json>`               | No, to view                                 | Open an existing JSON fixture              |
| `<fixture.bin>`                | Yes                                         | Decode and open an existing binary fixture |
| `get-next-fixture`             | Yes                                         | Export the next fixture                    |
| `run`                          | Yes                                         | Simulate one or more matches               |
| `encode`                       | No                                          | Convert fixture JSON to binary             |
| `replace-home`, `replace-away` | Yes                                         | Rebuild one side with another team         |
| `list-teams`                   | Yes                                         | Export team IDs and names                  |
| `list-players`                 | Yes                                         | Export player IDs, names and clubs         |
| `get-player`                   | Yes                                         | Export a player's database values          |
| `develop`                      | Yes; **changes the game**                   | Simulate a player's training and growth    |
| `get-development`              | Yes                                         | Export a player's development inputs       |
| `preview-training`             | Yes; patches game code while it runs        | One week of training: load, target, progress |
| `training-talks`               | Yes; changes the save                       | Praise/criticise a club's players          |
| `seed-development`             | Yes; patches game code until it fires       | Fix the game's next development seed       |
| `watch-write`                  | Yes; hardware breakpoints until stopped     | Log the code that writes a player field    |
| `inject-player`                | Only when given a player ID                 | Copy player values into a fixture          |
| `probe`                        | Only to discover an omitted executable path | Inspect a game executable on disk          |

Relative paths use the console's current directory. Create destination
directories first. Explicit output files and simulation results are overwritten
without prompting; do not use an input file as a results/profile path.
JSON simulation and team replacement, and player injection by ID, also need
write access beside `fm24ctl.exe` for temporary job inputs.

There is no global configuration file or global flag. Use command arguments
and editable fixture JSON; see [Editing a fixture file](FIXTURE.md) for its
fields and constraints. Flags take separate values (`--threads 4`, not
`--threads=4`); there are no short aliases or dedicated help/version flags.
An unknown command, including `--help`, prints usage and returns exit code 2.

## Export the next fixture: `get-next-fixture`

```text
fm24ctl get-next-fixture <output.json|output.bin> [--seed N] [--full]
```

Build the human manager's next fixture and write editable JSON or binary match
data. The seed controls match randomness and pre-match values such as attendance,
officials, weather and per-player random values.

| Flag       | Default            | Meaning                                                                                                                           |
|------------|--------------------|-----------------------------------------------------------------------------------------------------------------------------------|
| `--seed N` | Clock-derived seed | Decimal integer from `0` to `4294967295`                                                                                          |
| `--full`   | Off                | Add research annotations to JSON: header `bytes`/`paths` and field `site`/`p`/`member`; no effect on binary data or match results |

Options follow the output path, in either order. For a reproducible comparison
with the real match, export after **Simulate Match**/**Submit Team** and before
**Continue**/**Go to Match**, then run before advancing the game. Before team
submission, the game may choose a different human line-up for each seed.

Before match day the game hasn't yet scheduled you to attend the match, so it
builds your side as it would an AI side: the AI picks your line-up and tactic.
The export still succeeds, but the result line ends with a `warning:` saying so.
Export again on match day to get your own line-up and tactic.

```powershell
.\fm24ctl.exe get-next-fixture next-fixture.json
.\fm24ctl.exe get-next-fixture next-fixture.json --seed 42 --full
.\fm24ctl.exe get-next-fixture next-fixture.bin --seed 42
```

## Simulate fixtures: `run`

```text
fm24ctl run <input.json|input.bin> [seeds] [output.csv]
    [--threads N] [--profile <samples.txt>] [--detailed] [--per-match]
    [--human-control] [--keep-build] [--verify <expected.csv>]
    [--shootout N [--rotate-takers | --in-match] [--dive-at-once]]
```

JSON is encoded automatically. The default output replaces the input's
extension with `.csv`; for example, `next-fixture.json` produces
`next-fixture.csv`. An explicit output path may be given with or without seeds.
Flags can appear anywhere after `run`.

### Seeds

| Pattern           | Meaning                                                            |
|-------------------|--------------------------------------------------------------------|
| Omitted or `keep` | Play the stored fixture once with its own seed, without rebuilding |
| `42`              | Play seed 42                                                       |
| `1-1000`          | Play every seed in the inclusive range                             |
| `1,5,10-20`       | Combine individual seeds and ranges, in that order                 |
| `42,42,42`        | Repeat a seed; duplicates are retained                             |

Numeric seeds are decimal unsigned 32-bit integers (`0`-`4294967295`).
Do not include spaces or mix `keep` with numeric seeds. The pattern must fit
in 255 characters. Ranges must not descend and must satisfy `last - first <= 10000000`
(at most 10000001 matches per range). Large batches can take hours.

With explicit numeric seeds, the game rebuilds the fixture for each seed and
re-applies your edits. This reproduces its pre-match randomness, but requires
the input to match the human manager's next fixture in the current game state.
A seed fails if the rebuilt structure cannot accommodate an edit, such as an
edited player no longer in the line-up. See `harness.log` for the field.

Use `--keep-build` for older or otherwise non-rebuildable inputs. It changes
only the seed, leaving the stored attendance, weather and other pre-match
values unchanged; other seeds can therefore differ from the game's results.
The fixture must still come from the loaded save or an earlier point in it: in
a different, earlier save, every seed failed with `deserialize failed`.

A positional argument made solely of digits, commas and hyphens is treated
as seeds, not an output path. Use a filename such as `2024.csv`, not `2024`.

### Flags

| Flag                      | Default                                          | Meaning                                                                                                              |
|---------------------------|--------------------------------------------------|----------------------------------------------------------------------------------------------------------------------|
| `--threads N`             | Logical CPU count minus one, clamped to `1`-`16` | Set `1`-`16` workers; at most one worker per requested match                                                         |
| `--profile <samples.txt>` | Off                                              | Sample worker 0's stack about every 1 ms into a text file, with phase/timing comments; not a profile of every worker |
| `--detailed`              | Off                                              | Also write averaged player and team statistics                                                                       |
| `--per-match`             | Off                                              | Also write the player and team statistics one row per match (implies `--detailed`)                                  |
| `--human-control`         | Off                                              | Preserve the input's human-control and match-plan flags instead of handing human-managed teams to the AI             |
| `--keep-build`            | Off                                              | Skip per-seed rebuilding; patch only the seed into the input                                                         |
| `--verify <expected.csv>` | Off                                              | After the run, compare its output with an earlier run's and fail on any difference                                   |
| `--shootout N`            | Off                                              | Force a penalty shootout of `N` (`1`-`100`) kicks a side at full time and record every kick                          |
| `--rotate-takers`         | Off                                              | With `--shootout`: everyone on the pitch takes turns, instead of one player a side                                   |
| `--in-match`              | Off                                              | With `--shootout`: up to `N` penalties a side during the match instead of a shootout                                 |
| `--dive-at-once`          | Off                                              | With `--shootout`: the keeper's dive never keeps the delay left by his previous action                               |

By default, a human-managed side is handed to the assistant: it substitutes
as the AI does, but it doesn't change the team's instructions during the
match. With `--human-control` it keeps the input's flags: a side with a Match
Plan then substitutes only when it is down to 10 players, and a side under
human control makes no changes at all. AI-managed teams are unaffected either
way. In the Warrington v Arsenal fixture (seeds 1-100), the default brought on
4.8 Warrington substitutes a match and the Advanced Forward played 76 minutes;
`--human-control` brought on 0.2, and he played 88. See
[FIXTURE.md](FIXTURE.md#substitutions-and-the-managers-flags).
Thread count does not change results; CSV rows remain in seed-list order.

```powershell
.\fm24ctl.exe run next-fixture.json
.\fm24ctl.exe run next-fixture.json results.csv
.\fm24ctl.exe run next-fixture.json keep results.csv
.\fm24ctl.exe run next-fixture.json 1
.\fm24ctl.exe run next-fixture.json 1-10 results.csv --threads 4
.\fm24ctl.exe run next-fixture.json 42,99,300-400 lots-of-results.csv --detailed
.\fm24ctl.exe run next-fixture.bin 1-100 --keep-build --human-control
.\fm24ctl.exe run next-fixture.json 42 --threads 1 --profile samples.txt
.\fm24ctl.exe run next-fixture.json 1-100 batch.csv --per-match
.\fm24ctl.exe run next-fixture.json 1-100 replay.csv --detailed --verify baseline.csv
```

### Results

The console prints the first ten results, win/draw/loss totals and average
goals. The main CSV has one row per completed match:

| Column                     | Meaning                                                   |
|----------------------------|-----------------------------------------------------------|
| `seed`                     | Match seed                                                |
| `home_goals`, `away_goals` | Final score                                               |
| `clock_ticks`              | Match clock, four ticks per second                        |
| `finished`                 | Whether the engine reports the match finished (`1` = yes) |
| `rng_final`                | Final random-number state, useful for exact comparisons   |
| `ms`                       | Match load/play elapsed time in milliseconds              |

For `results.csv`, `--detailed` adds `results-players.csv` and
`results-teams.csv`. A trailing `.csv` is removed before adding these suffixes;
otherwise they are appended to the output name. Reports include the engine's
player and team statistics, averaged per match: goals, assists, possession,
shots, xG/xA, passing, defending, cards, goalkeeping, distance and more.
Player average ratings are averaged over appearances; substitutes are included
and rows are grouped by unique ID even if squad order changes.

Detailed reports are written only after all seeds succeed. A failed run may
leave a partial main CSV; output-write failures return an error.

`--per-match` adds `results-players-per-match.csv` and
`results-teams-per-match.csv`: one row per match and player (every player in
that match's squad, whether or not they played) and per match and side, with
`seed` as the first column and then the same columns as the averaged files,
for that match alone (`matches` is 1). Rows follow the seed list, as in the
main CSV, and are written as each match finishes. Values are exact rather
than rounded to three decimals (an xG of 0.1 is written `0.10000038146972656`,
the engine's float rounded to 2^-20), so averaging a column over the seeds
gives the averaged file's value: add up the column for each player and
divide by the run's match count (a player missing from a match's squad counts
as 0 there).

`--verify <expected.csv>` checks that a run reproduces an earlier one. After
the run it compares the output with `expected.csv` line by line, and with
`--detailed` also `-players.csv` and `-teams.csv`, and with `--per-match`
also the two per-match files, each beside `expected.csv` with the same naming.
Every column must be identical except `ms` (wall time). The first difference
is printed, for example `verify: FAILED, ...replay.csv differs from
...baseline.csv at line 7, away_goals: 2, expected 1`, and the command
returns `1`; otherwise it prints `verify: identical to ...` and returns `0`.
The run's own files are written as usual either way. Replay with the same
seeds, input and flags as the expected run (for a `--keep-build` result, also
`--keep-build`); the thread count doesn't matter.

`--shootout N` is for experiments on penalties. The harness makes the score
level near full time, so a shootout starts, then keeps it going until each side
has taken `N` kicks. One player per side, the first in the game's own order of
takers, takes them all (with `--rotate-takers`, everyone on the pitch, goalkeeper
included, takes turns in that order), and every kick starts from the same score,
so no kick is ever decisive. The game doesn't set when in the tick a keeper's
penalty dive starts, so the delay of his previous action stays: usually 0 after
open play, longer once he has faced a penalty. `--dive-at-once` makes it 0 for
every kick. For `results.csv` it adds `results-kicks.csv`, one row per kick:
`seed`, `side` (the taker's), `kick` (from 1), `scored`, `saved` (not scored, and
the keeper touched the ball last), `taker_uid`, `keeper_uid`, `importance` (of the
match to the taker, 1-20), `clock_ticks` and `dive_delay` (the part of a tick the keeper
waited before his dive) and `lead` (with `--in-match`, how many goals the taker's side
was ahead by). The match's score then means nothing.
A match that reaches the game's last tick (48,001) has fewer kicks. `--verify`
doesn't compare the kicks file.

With `--in-match` there is no shootout. Whenever the ball has been in play for
half a minute, the harness has the game award a penalty for a foul without a card,
to each side in turn, until both have had `N`, and stops the match there. `N` is at
most 10, because the game crashed in a run with up to about 40 a side (cause not proven). The side's best
taker takes them all, and a goal from the rebound counts as a miss.

## Convert JSON to binary: `encode`

```text
fm24ctl encode <input.json> <output.bin>
```

Encode a fixture offline; no flags. Invalid field values produce an error
with the field number. The console reports the byte count on success.
`run` already performs this conversion for JSON inputs.

Team replacement metadata (`home_team`/`away_team`) is not stored in the
binary data. Keep the JSON for later per-seed rebuilds of replaced teams;
use `keep` or `--keep-build` to play their stored binary fixture.

```powershell
.\fm24ctl.exe encode next-fixture.json next-fixture.bin
```

## Replace a team: `replace-home`, `replace-away`

```text
fm24ctl replace-home <input.json> <team ID or club name> <output.json> [--full] [--any-fixture]
fm24ctl replace-away <input.json> <team ID or club name> <output.json> [--full] [--any-fixture]
```

Have the game choose a new squad and tactic for one side, using the input's
seed. Requires the next fixture in the same game state, as with per-seed
rebuilding. Both input and output must be JSON.

Use the team's unique ID or the club's in-game short name (for example,
`"Man City"`). Ambiguous names report candidate IDs; use `list-teams` to find
an exact ID. The replaced side's edits are discarded; other edits are kept.
Both team overrides remain in the JSON for subsequent replacements and runs.

`--full` adds the same research annotations as `get-next-fixture --full`;
it defaults to off.

`--any-fixture` puts the team into a fixture that isn't the game's next
fixture, such as one exported earlier: the game builds its next fixture with
the team on that side (with the input's seed), and the harness copies that
side's block into the input. The input's venue, competition, date, officials,
attendance and other side stay as they were. The result can only be played
with `run --keep-build`. Both flags follow the output path, in either order.
See [Changing teams](FIXTURE.md#changing-teams) and [Into any
fixture](FIXTURE.md#into-any-fixture) for details.

```powershell
.\fm24ctl.exe replace-away next-fixture.json "Luton Town" luton.json
.\fm24ctl.exe replace-away next-fixture.json 677 luton.json --full
.\fm24ctl.exe replace-home luton.json "Norwich City" norwich-v-luton.json
.\fm24ctl.exe run norwich-v-luton.json 1-100
.\fm24ctl.exe replace-away old-fixture.json "Liverpool" old-v-liverpool.json --any-fixture
.\fm24ctl.exe run old-v-liverpool.json 1-100 --keep-build
```

## Export team IDs: `list-teams`

```text
fm24ctl list-teams <output.txt>
```

Write a UTF-8 text file of every club's first team in the loaded database,
one `uniqueId<TAB>short name` line per team. No flags.

```powershell
.\fm24ctl.exe list-teams teams.txt
```

## Export player IDs: `list-players`

```text
fm24ctl list-players <output.txt>
```

Write a UTF-8 text file of every player in the loaded database, one
`uniqueId<TAB>forename<TAB>surname<TAB>common name<TAB>club short name` line
per player. The common name and club are empty when the player has none. No
flags. Use it to find a player's unique ID for `get-player`,
`get-development`, `develop` and the other player commands.

```powershell
.\fm24ctl.exe list-players players.txt
Select-String -Path players.txt -Pattern "Abba"
```

## Export player values: `get-player`

```text
fm24ctl get-player <person unique ID> <output.json>
```

Export a player's database values as an editable `fm24-player/1` JSON file
for `inject-player`. The ID is a decimal integer from `1` to `4294967295`.
The player may belong to any club in the loaded database. Age is calculated
on the human manager's next match day, so an upcoming fixture is required.
No flags.

```powershell
.\fm24ctl.exe get-player 2000040347 torre-values.json
```

## Simulate a player's development: `develop`

```text
fm24ctl develop <person unique ID|development.json> <months> <seeds> <output.csv>
    [--per-seed-breakdown] [--profile <samples.txt>]
```

Runs the game's own monthly training and development routine on a player,
month after month, with each month starting from the previous month's result.
It uses the player's current training and club. While each month runs, the
game's date moves on to that month's development day (and back afterwards),
so the player ages and trains on the weeks being predicted, with the club's
rest days and season dates for those weeks. Month 1 ends on the player's next
development day (day `id % 28 + 1` of a month) and each later month on that
day of the next calendar month. Each trains the weeks the game would have
between them: its weekly training runs on days 1, 8, 15 … 365 of the year.
The game's own mentoring roll (two calendar months a year) runs too, with the
player's current mentoring group. Injuries
that have healed by a simulated month's date are left out of that month, as
the game would have cleared them; current ones still stop the player's
attributes rising. A development file can plan more (`injury.windowN`).
`months` is
`1` to `600`. Seeds take the same forms as `run` (`42`, `1-100`,
`1,5,10-20`, not `keep`); each seed is a separate simulation from the
player's current values.

| Flag                   | Default | Meaning                                                              |
|------------------------|---------|----------------------------------------------------------------------|
| `--per-seed-breakdown` | Off     | Write one row per seed and month instead of the average of the seeds |
| `--profile <samples.txt>` | Off    | Sample the simulation's stack about every 1 ms into a text file, to find what is slow |

The flags may appear anywhere after `develop`.

Given a development file (see `get-development`) instead of an ID, it first
sets the player's values to the file's, simulates from them, and afterwards
puts the player's own values back.

**Save the game first, and reload it afterwards without saving.** The routine
works on the game's real player and passes them to other parts of the game
(history, news, contracts). After each seed and at the end, the tool puts
back the player's ratings, current and potential ability, training progress,
height, weight, reputation, personality and age, so every seed starts from
them. Everything else the game changed stays, including state carried from one
seed to the next (such as the player's development history). For example, a
youth player sends one training report to the inbox for every simulated month
of every seed, so 500 seeds mean 500 inbox items. If the game misbehaves after
reloading, restart FM24.
The game pauses while the simulation runs (about a second for 500 seeds of
one month).

```powershell
.\fm24ctl.exe develop 2000147523 24 1-100 kellyman.csv
.\fm24ctl.exe develop 2000147523 24 1-100 kellyman-seeds.csv --per-seed-breakdown
```

By default the CSV has one row per month, starting with month `0` (the
starting state), with every value averaged over the seeds to three decimal
places: `month`, `seeds` (how many seeds each row averages), then the player
values below. With `--per-seed-breakdown` it has one row per seed and month
instead, with whole values: `seed`, `month`, then the same player values.

| Columns                                          | Meaning                                                                                   |
|--------------------------------------------------|-------------------------------------------------------------------------------------------|
| `current_ability`, `potential_ability`           | CA and PA                                                                                 |
| `weight`, `height`                               | kg, cm                                                                                    |
| `sharpness`                                      | match sharpness at that month's development, 0–10000                                      |
| `progress_strength` … `progress_set_pieces` (11) | training progress, `-100` to `50`                                                         |
| the 69 ratings by name                           | the game's 1–100 scale (divide by 5 for the 1–20 scale shown in the game); positions 1–20 |
| `personality.adaptability` … `personality.controversy` (8) | 1–20; Determination is among the ratings, on 1–100     |
| `rating_<role>_average`, `rating_<role>_difference` (7 roles) | role ratings, below |

The role ratings are FM-Player-Rater's: the expected change in the team's goal
difference per match against a player with 10 in every attribute, to four
decimal places. The roles are `sweeper_keeper`, `full_back`,
`ball_playing_defender`, `defensive_midfielder`, `attacking_midfielder`,
`inside_forward` and `advanced_forward`. `average` is the rating at that row's
month averaged over all the seeds, so month `0` has the rating before any
development, and `difference` is the change since month `0`. With
`--per-seed-breakdown` they are still averages, so every seed's row for a month
has the same ones.

A rating is blank while the player's familiarity, averaged over the seeds, is
below 15 in the role's position (either side for `full_back` and
`inside_forward`). A role learned during the simulation therefore has an
`average` from the month it reaches 15, and no `difference`.

Players who are also staff, and players the game does not develop, are
refused.

## Export a player's development inputs: `get-development`

```text
fm24ctl get-development <person unique ID> [output.json]
```

Writes the values the development routine reads from a player as an
editable `fm24-development/1` file, in the same field syntax as a fixture
(change values only; don't add, remove or reorder fields or ratings). Remove
a field to leave the player's own value alone. Nothing in the game is changed.

The header comments give the game date of the export (as a day of the year)
and the day of the month the player develops on.
A `//` comment above each field gives its range or meaning (the table below
has them all). Add your own `//` comments anywhere between values: `develop`
skips them, as do all of fm24ctl's JSON inputs. Fields the game computes as it
plays (training progress, condition, morale, the development counters and
flags) come last, under `// here be dragons`: leave them alone to simulate
training.

Without an output file, it writes to the current directory, named after the
player's common name, or else forename and surname, in lowercase ASCII
letters joined by hyphens: accents are dropped (`Álex Moreno` →
`alex-moreno.json`), as are apostrophes (`Tommi O'Reilly` →
`tommi-oreilly.json`). A name with no Latin letters gives
`player-<unique ID>.json`. An existing file is overwritten.

```powershell
.\fm24ctl.exe get-development 2000128236          # harvey-rhoades.json
# edit harvey-rhoades.json, then
.\fm24ctl.exe develop harvey-rhoades.json 12 1-200 rhoades-edited.csv
```

The viewer's **Training** tab can also open and save these files. Its player
search (by name, or unique ID and Enter) exports the chosen player with
`get-development` to the temp folder, as `fm24-development-<ID>.json`, and
opens it. Save
checks that every filled-in value is in range, then writes the file with the
same layout and comments. A blank input leaves its field out, so `develop`
keeps the game's value; a map (such as `ratings`) or the schedule must be
filled in completely or left blank completely. The additional focus is a
drop-down of the focus names below (blank when the export has none).
Training intensity is a drop-down of Normal, Double, Half and Team workload
with no blank: a file without it, or with another value (such as 0, which the
game also treats as normal), opens as Normal and saves as 1. Save
leaves out what only the game knows (the export date, the develop day and the
player's name) and later schedule weeks. It writes back the opened file's
planning entries (`matches.monthN`, `training_focus.monthN`,
`injury.windowN`) unchanged. `match_points.month1` alone shows in the
Simulation tab's **Match points per month**; several months show there as
"varies by month (from file)" and are kept until you type in it, which
replaces them all with the one value (saved as `match_points.month1`, so it
applies to every month, the first included). Blank plans no matches after
the first month.

| Field | Values |
|---|---|
| `person_uid` | the player (don't change) |
| `current_ability`, `potential_ability` | 1–200 |
| `ratings` | the 69 ratings by name: positions 1–20, attributes 1–100 |
| `training_progress.<category>` (11) | `s8`, −100 to 50 |
| `training_intensity` | 0 or 1 normal, 2 double, 254 half, 255 the team's workload |
| `training_focus` | the additional focus by ID (below), 255 none |
| `training_role` | `u16`: the position/role/duty training key (below), 0 the playing position |
| `condition`, `sharpness` | 0–10000 |
| `fatigue` | `s16`; 0 is fresh |
| `morale` | 0–255 |
| `height`, `weight` | cm, kg |
| `personality.<trait>` (8) | 1–20 |
| `date_of_birth.day`, `date_of_birth.year` | day of the year from 1, and the year |
| `training_happiness` | −100 to 100 (only if the player has a training happiness record) |
| `training_happiness.unknown_08` | the record's age counter, as the bits of an `s16`: set to the last change to `training_happiness` (new − old), then lowered by 1 a day while it is 2 or more |
| `last_development.gains`, `last_development.other_gains` | `s16`; rating points from the last development |
| `weak_foot_progress` | 0–65535; the weaker foot gains 1 above 10 × its rating + 500 |
| `development_period.*` (4) | match points and matches since the last development (`total`, `count`), moved to `last_total`, `last_count` on the development day, which then bands `last_total` |
| `rating_progress.important_matches`, `rating_progress.determination` | 0–65535; the rating gains 1 at a threshold |
| `personality_progress.pressure`, `personality_progress.professionalism` | 0–65535; the trait gains 1 at a threshold |
| `played_level`, `played_level.appearances` | best league reputation ÷ 10 with 11+ league appearances in a season (cups and Europe not counted); appearances there, 0–120 |
| `development_flags` | `0x40` late developer, `0x200` late growth due, `0x100` late growth had |
| `training_rating` | 0–20 |
| `ability_carry` | `hex`: the 4 bytes of a float, the CA growth carried to the next development |
| `ability_cap_tier` | 0–5: 1–4 stop CA growth at 70/75/85/95% of PA, 5 no cap; 0 has the game roll a tier at the next development (from personality, facilities, morale, relationships and more). A capped player can still grow in a "bypass" month: every month with training facilities 17+, Professionalism 15+ and PA 180+; otherwise a (Professionalism − 9) in 120 chance each month, but only with facilities 17+ or PA under 125. The bypass lifts the low-Ambition cap too |
| `coaching` | the team's coaching rating per category (11), 0–100: best coach + training facilities − 10 |
| `coach_workload` | the team's coach workload per category (11), 0–100; progress builds `(100 − workload)%` as fast |
| `training_facilities` | the club's training facilities, 1–20 |
| `schedule.week1` … `schedule.weekN` | `sessions`: 21 training sessions, `day1.slot1` to `day7.slot3`; up to 52 weeks |
| `match_points.month1` … `match_points.monthN` | `u16`: the match points each simulated month earns (not exported; add them); up to 600 months |
| `matches.month1.count`, `matches.month1.minutes` … | `u16` each: the matches in each simulated month and the minutes in each, for sharpness (not exported; add them); up to 600 months |
| `training_focus.month1` … `training_focus.monthN` | `u8`: the additional focus in each simulated month, IDs below or 255 for none (not exported; add them); up to 600 months |
| `injury.window1.start`, `injury.window1.days` … | `u16` each: a planned injury from `start` days after the game's date for `days` days (not exported; add them); up to 16 windows |

`get-development` writes the schedule the player's team trains on this week
as `schedule.week1`. `develop` trains every simulated week on the file's
weeks in turn (week 1, 2, … N, then 1 again, restarting for each seed),
instead of the club's own schedules. Remove every `schedule.week` field to
keep the club's schedules; `harness.log` then lists each week trained (its
start date and 21 sessions, `|` between days), once per run. Add
`schedule.week2` and so on (numbered in order) for a rotation. Sessions are
named as in the game's `training_sessions.jsb` (case doesn't matter), e.g.
`"Team Physical"`, `"Team Rest"`, `"Match Prep Match Practice"`,
`"Unit Technical Chance Conversion"`. The game's short aliases work too
(`"Match Practice"`, `"Team Bonding"`). An unknown name is an error. A
number is taken as a session ID.

```json
{"name": "schedule.week1", "sessions": {
  "day1.slot1": "Team Physical", "day1.slot2": "Team Outfield", "day1.slot3": "Team Rest",
  ...
  "day7.slot1": "Team Rest", "day7.slot2": "Team Rest", "day7.slot3": "Team Rest"
}}
```

`match_points.monthN` plans the player's match time. Every match a player
appears in adds points to `development_period.total`, and on each
development day the game bands the period's total: under 20 points is "no
matches", then 20, 40, 60, 80, 100, 125 and 150 start bands 0 to 6. A higher
band means more growth for players with headroom (about +1 to +1.8 CA a
month for a full month), but bands 0 and 1 can cost players at their peak.
Under-19s get a band of 2 to 4 without playing, depending on Professionalism,
so for them only points above that count (knowledge base, section 20).
Without these fields `develop` plays no matches: month 1 uses the
`development_period.total` already earned, and later months have none.
With them, month N's development uses `match_points.monthN` as the period's
total, replacing what the player had earned. Months after the last one given
repeat it, so `match_points.month1` alone sets every month. To keep the
points the player has already earned for month 1, give
`development_period.total`'s value as `match_points.month1` and plan from
month 2.

A full Premier League game earns a regular senior about 27–33 points, and a
young player up to twice that. A full U21 game earns about 20–23. The
per-match formula is in the knowledge base ("FM24 Training — Attribute
Growth", §20 "The points formula"); add up a month's matches by hand.

`matches.monthN.count` and `matches.monthN.minutes` plan the same matches for
match sharpness: how many the player plays in month N, and the minutes in each
(0–31 matches, 0–120 minutes). Number the months in order; each needs both,
and months after the last one repeat it. `develop` spreads the month's matches
evenly over the days before its development. For each it first runs the
game's own fitness update for the days since the last one (sharpness drops
without matches), then raises sharpness as the match engine does at the end of
a match: per minute, 2x while below 7500, 1.5x up to 9000 and 0.5x above,
capped at 10000. x is a factor from 5 to 15 that the game sets for each player
every day; `develop` draws it from the values seen in the game (half the time
15, a fifth of the time 5), so seeds differ. A full match takes a player from
5000 to between 5900 and 7700. Sharpness matters for growth only from 5000:
an extra rise roll that passes more often the closer it is to 10000. Without
`matches` fields, sharpness keeps the file's value, as before. The CSV's
`sharpness` column shows it at each development.

Only the points total and the matches are planned, not the match count's
effect on the points band, which made no difference to growth in tests.
Matches also fill the `rating_progress` and `personality_progress` counters
in the game, and change condition and fatigue; `develop` doesn't simulate
those yet.

`injury.windowN.start` and `injury.windowN.days` plan injuries. Number the
windows from 1 in order; each needs both fields, and `days` must be 1 or more.
`start` counts days from the game's date when `develop` starts (0 = injured
from today). At each simulated development, the game's routine sees the
injuries under way that day, planned and real, as the game's injury list
would hold them. An injury under way on a development day stops almost all
of that month's growth; with 7 or more days still to go it stops every rise.
Attributes can still fall. For example, to have a player out for six weeks
from a month after today:

```json
{"name": "injury.window1.start", "u16": 30},
{"name": "injury.window1.days", "u16": 42}
```

Not simulated: the attribute losses an injury can cause when it happens, and
the lighter weekly training load while injured. Plan the matches the player
misses with `match_points.monthN`.

`training_focus` is the player's additional focus. Right after loading a
save the game hasn't set it up yet (it does at the first training day), so
`get-development` leaves the field out; add it yourself (or pick it in the
Training tab) and `develop` gives
the player the focus for the run. Names marked * were confirmed in the
game; the others are inferred from the attributes.

`training_focus` holds one focus for the whole run. To change it over time,
add `training_focus.month1`, `training_focus.month2` and so on (numbered in
order): month N's focus is used for that month's training and development,
replacing `training_focus`, and months after the last one repeat it. Use 255
for no focus. Only the IDs 0 to 26 below and 255 are accepted. The game
clears a focus the player can't have (such as a goalkeeping focus for an
outfield player) at the next weekly training; it doesn't change a valid one,
as it can in a real season, so plan those changes yourself.

```json
{"name": "training_focus.month1", "u8": 255},
{"name": "training_focus.month2", "u8": 15}
```

| ID | Focus | Attributes |
|---|---|---|
| 0–4 | injury recovery (Quickness, Agility and Balance, Strength, Stamina, Physical) | only offered after an injury; no effect in `develop` |
| 5, 6, 7 | Free Kicks, Corners, Penalty Taking | each + Technique |
| 8 | Long Throws | Long Throws |
| 9 | Quickness* | Pace, Acceleration |
| 10 | Agility and Balance | Agility, Balance |
| 11 | Strength | Strength, Jumping Reach (+ Aerial Reach for goalkeepers) |
| 12 | Endurance* | Stamina, Work Rate |
| 13 | Defensive Positioning | Marking, Positioning, Decisions |
| 14 | Attacking Movement | Off The Ball, Anticipation, Decisions |
| 15 | Shooting* | Finishing, Long Shots, Technique |
| 16 | Passing | Vision, Passing, Technique |
| 17 | Decisions | Composure, Decisions |
| 18 | Crossing | Crossing, Technique |
| 19 | Ball Control | First Touch, Dribbling, Technique |
| 20 | Heading | Heading, Bravery |
| 21–25 | Goalkeeping | Shot Stopping, Positioning, Handling, One on Ones, Distribution |
| 26 | Playmaking | First Touch, Passing, Vision |

`coaching`, `coach_workload` and `training_facilities` belong to the
player's team and club, not the player: `develop` sets them for the run and
puts them back afterwards. The game works `coaching` out from the coaches'
attributes and assignments, the training facilities and the squad's
schedules (see the knowledge base, section 18); `develop` doesn't, so
`coaching` already includes the facilities at export. If you change
`training_facilities`, change `coaching` by the same amount to match.
`training_facilities` also decides whether a capped player can bypass
`ability_cap_tier` (17 or more; see that field). Teams
without a coaching record (it is made when the game first rates the team's
coaches) don't export these two, and a file with them is refused.

`training_role` is the position/role/duty the player trains (the
Development screen's POSITION/ROLE/DUTY menu), as the game's key: bits 0–5
the signed position code, 6–12 the signed role code, 13–15 the signed duty
code (knowledge base, section 16). 0 is "Playing position". The Training
tab's Position/Role/Duty list offers every combination the game's menu
does, by name; for example `0xb8f3` (47347) is D (R) Full-Back (Defend).
`develop` and `preview-training` make it the active one without the week of
training the game runs when you pick a role, and put the player's
position training back afterwards. A key that isn't a position, role and
duty is refused, and so is a role for a player the game has never given
position training if no player in the save has any yet.

Not in the file yet: rest (the club's rest list).

## Preview a week of training: `preview-training`

```text
fm24ctl preview-training <person unique ID|development.json> <output.csv>
```

Runs the game's own weekly training for one week, once for each training unit
(offensive, defensive and goalkeeping: the viewer's Attackers, Defenders and
Goalkeepers), and writes what it did to each of the 11 training categories. A
development file's values are applied first, and its `schedule.week1` is the
week trained (without one, the club's own schedule); `develop`'s other planning
entries are ignored. The player's values are put back afterwards. It pauses the
game's threads while it runs, as `develop` does, but trains one week instead of
developing, so it is quick. The viewer's Training tab calls it from the
Schedule's **Preview one week** button.

The CSV has one row per unit (0 offensive, 1 defensive, 2 goalkeeping) and
category (in the order of the file's `training_progress` fields):

| Column | Meaning |
| --- | --- |
| `seed` | the seed whose week rated the category, or -1 if no seed did |
| `raw_load` | the weekly load before rounding and clamping |
| `load` | the load the game uses: rounded, clamped to 0-25 |
| `target` | the rating progress moves toward (-100 to 50) |
| `before`, `after` | progress at the start, and after the week (-100 to 50) |
| `flags` | which values are capped or clamped: 1 load above 25, 2 load below 0, 4 target at the top of its input's range (25, or load + 6), 8 at the bottom (0, or load - 10), 16 progress at its cap of 50, 32 at its floor |

The game skips GK Shot Stopping, GK Handling and Defending at random each week
(one in eight for outfield players, one in three for goalkeepers), so each unit
is run with seeds 1, 2, ... up to 16 until all three have been rated. A category
no seed rated has `seed` -1, and only its load is meaningful. The unit is
forced on the weekly load's call; which categories the load covers still
follows the player's own position (knowledge base, section 6, step 1), so a
unit other than the player's is a what-if on the sessions' tiers only. Target
flags compare `target` with the target at the
nearest limit of the input, so a target that lands exactly there by chance is
flagged too.

## Training talks: `training-talks`

```text
fm24ctl training-talks <team ID or club name> [--dry-run]
```

For every player under contract with your club (U21 and U18 players
included), it works out the training talk the game's evaluator would accept,
holds it through the game's own quick chat and prints a table. It only
considers the talks the game offers at the time (the Praise and Criticise
buttons on the player's individual training screen); how often you've praised
or criticised a player in the last 30 days still counts against the talk, as
the game's own rules say. With `--dry-run` it only
plans: nothing in the game changes. It only runs for the club you manage. A
held talk changes the save like
one you'd hold yourself: save a copy first.

The inputs are the game's own: each player's two base scores (personality,
Man Management, how much he likes you, shared history), the decimal training
rating, how often you've praised or criticised him in the last 30 days, and
what each greeting gesture would add. The rules that combine them are in the
knowledge base (section 22).

| Column | Meaning |
| --- | --- |
| `Rating` | the decimal training rating (0.00: none yet; the whole-number rating is used instead) |
| `Talk` | `praise` or `criticise`; `none` if no talk is predicted to be accepted |
| `Gesture` | the greeting gesture to pick, or `none`; a gesture is only suggested when it changes the reply |
| `Back down` | `yes`: he is expected to push back, so pick the top option (back down) |
| `Reply` | `positive`, or `questions*`: he accepts but questions it (its effect isn't measured yet) |
| `Accept/resist` | the predicted scores the reply compares (positive when the first is at least the second) |
| `Held` | without `--dry-run`: the player's actual reply and its line id, or why the talk wasn't held |

The plan prefers, in order: a reply that's positive straight away, praise
followed by backing down, then an acceptance that questions the talk.
Backing down is modelled on one validated case; a second, unexplained case
added far less, so treat `Back down` rows as less certain.

## Seed the game's own development: `seed-development`

```text
fm24ctl seed-development <person unique ID> <seed> [<seeds> <output.csv>]
```

Makes the game's own next development of that player draw its random numbers
from `seed`, exactly as `develop` does for that seed. Advance past the
player's development day, then compare their values (`get-player`) with
`develop`'s month `1` row for the same seed, run from the same save. It
checks how closely `develop` reproduces the game.

```powershell
.\fm24ctl.exe develop 2000128236 1 7 predicted.csv --per-seed-breakdown   # from a save; then reload it
.\fm24ctl.exe seed-development 2000128236 7                              # arm, then advance in the game
.\fm24ctl.exe get-player 2000128236 actual.json
```

With `<seeds>` and `<output.csv>`, the hook first runs `develop`'s simulation
of that very development, one month for each of those seeds, on the game's
own thread at the moment the game develops the player, and writes `develop`'s
CSV with one row per seed (as `--per-seed-breakdown`, so each seed can be
compared). It then puts the player's simulated values back and lets the game's call
run. This rules out differences of date, state or thread between `develop`
and the game; the player's other side effects (see `develop`) still apply.

It changes game code: the daily scheduler's two calls of the development
routine are redirected through a small hook until that player develops, then
put back. Other players develop normally. Running it again before then
replaces the player and seed. Reloading a save keeps the hook armed; it lasts
until the player develops or FM24 exits.

## Find the code that writes a player field: `watch-write`

```text
fm24ctl watch-write <person unique ID> <offset>
fm24ctl watch-write stop
```

Logs every instruction that writes that field of the player's record, to find
the game code behind a value. The offset is in the player record, decimal or
`0x` hex, below `0x1000`; an even address is watched as 2 bytes, an odd one as
1. Advance the game, then read `harness.log`:

```powershell
.\fm24ctl.exe watch-write 2000147523 0x1AE   # Kellyman's match-points counter
# play a match and advance a day
.\fm24ctl.exe watch-write stop
```

Each write logs one line: the instruction **after** the write (data
breakpoints stop once it has happened), the field's value now, some registers,
and up to eight `fm.exe` addresses found on the stack, which are likely
callers. The first 200 writes are logged; later ones are only counted, and
`stop` reports the total.

It sets hardware breakpoint 0 on every thread that exists when it runs, and
clears it on `stop`. Threads the game creates later are not watched: run it
again after loading a save. Reloading a save also moves the player's record,
so the old address is meaningless: stop, then run it again. Arming it again
replaces the watch. Debug registers can upset copy protection or debuggers;
try it first on a save you can lose.

## Copy a player's values into a slot: `inject-player`

```text
fm24ctl inject-player <input.json> <home|away>.player[N]
    <person unique ID|player.json> <output.json> [--allow-duplicate]
```

Patch an existing player block without changing squad order or fixture
structure. `N` is the block's zero-based index, including substitutes; it
must exist in the fixture. A numeric ID is fetched from FM24 first; a
`get-player` JSON file works offline. Input and output must be JSON.

Copies database values such as ratings, condition, sharpness, fatigue,
personality, traits, age, height, weight and identity. It does not copy
derived ability/role ratings, caps or squad number. See
[Putting another player in a slot](FIXTURE.md#putting-another-player-in-a-slot)
for the exact scope.

By default, all three unique-ID copies are replaced and duplicate players
elsewhere in the fixture are rejected. `--allow-duplicate`, placed last,
injects the player even if they are already in the fixture, so the same
person can play twice (for example on both sides). Detailed statistics list
them once per side, under their own name. The flag defaults to off.

```powershell
.\fm24ctl.exe inject-player next-fixture.json "home.player[10]" 2000040347 torre.json
.\fm24ctl.exe run torre.json 1-100
.\fm24ctl.exe inject-player next-fixture.json "away.player[0]" torre-values.json edited.json --allow-duplicate
```

## Open the viewer

```text
fm24ctl
fm24ctl <fixture.json|fixture.bin>
```

With no arguments, export the next fixture to `temp-fixture.json` in the
Windows temporary directory and open it. A failed export prints an error
and exits without opening a window. The summary's **Click here** link saves
the temporary fixture into the current directory as
`<home-team>-v-<away-team>-<unix-timestamp>.json`, without overwriting a file.

With exactly one JSON or binary path, open that fixture without running a
match. JSON viewing is offline. Binary viewing uses FM24 to decode the
stored input, without building or playing a new fixture. Dragging a file
onto the executable in Explorer is equivalent. Neither mode accepts flags;
use the window's **Simulation** tab or `run` to simulate.

```powershell
.\fm24ctl.exe
.\fm24ctl.exe next-fixture.json
.\fm24ctl.exe next-fixture.bin
```

See the [viewer notes](../README.md#view-a-fixture) for its controls and
display limits.

## Inspect another game build: `probe`

```text
fm24ctl probe [path to fm.exe]
```

Read an executable on disk and locate the functions/data used by the harness.
If the path is omitted, discover it from the running `fm.exe`. With an
explicit path, the game need not be running. No flags.

Print a summary and write `probe.txt` beside `fm24ctl.exe`, overwriting the
previous report. The executable is read-only; nothing is injected or patched.
This is a diagnostic report, not automatic support for another game build.
If the report cannot be created, it is printed to the console and the
command returns failure.

```powershell
.\fm24ctl.exe probe
.\fm24ctl.exe probe "C:\Games\Football Manager 2024\fm.exe"
```

## Errors, logs and timeouts

| Exit code | Meaning                      |
|-----------|------------------------------|
| `0`       | Success                      |
| `1`       | Operation failed             |
| `2`       | Invalid command or arguments |

Some invalid values are detected by the game-side job parser and return
`1` rather than `2`. Check the console message as well as the exit code.

Game-connected commands inject the harness automatically when needed.
An already-loaded DLL of the same protocol is reused. Otherwise a matching
`fm24-harness-<version>.dll` beside the runner takes precedence over the
embedded copy, which is extracted into `%LOCALAPPDATA%\fm24-harness\`.
`harness.log` is beside the DLL actually loaded, normally in that directory.
If another build of the same protocol is already loaded, restart FM24 or
follow the [development rebuild instructions](DEVELOPMENT.md#building).

The DLL handles one job at a time; other runners wait. `run` waits up to
six hours, and other game jobs up to ten minutes, including queue time.
These limits are not command-line configurable. A timeout stops the runner
waiting, **not** the DLL's work; later jobs still wait for it.

For build scripts, regression-test commands and toolchain configuration,
see [Development](DEVELOPMENT.md).
