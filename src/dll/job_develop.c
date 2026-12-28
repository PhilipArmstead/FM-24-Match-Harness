// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

// Job "develop": a player's training and development simulated month by month with the game's own
// routine (RVA_PLAYER_DEVELOP), each month's result being the next month's input. The output CSV
// has one row per month, averaged over the seeds, or one per seed and month; month 0 is the
// starting values. Each row ends with the role ratings (role_ratings.h). The game's date moves on
// to each month's real development day while the routine runs (then back), so the player ages and
// trains the weeks being predicted, and what the routine ties to calendar months (mentoring) falls
// in the right ones.
//
// This changes the game: the routine runs on the game's own player (a copy is not enough, it
// reaches the player through the game's lists; knowledge-base/FM24 Training — Attribute
// Growth.md, section 12) and passes them to other parts of the game (news, contracts, history).
// The simulated values (restoreValues) are put back after each seed and at the end, but the rest
// stays, so users save before and reload afterwards. The simulation runs with the game's other
// threads paused (freeze.h): the routine uses global state they also use.

#include "calendar.h"
#include "database.h"
#include "development_file.h"
#include "development_format.h"
#include "freeze.h"
#include "game.h"
#include "job.h"
#include "labels.h"
#include "log.h"
#include "memory.h"
#include "profiler.h"
#include "rng.h"
#include "role_ratings.h"
#include "schedule.h"
#include "sharpness.h"
#include "slug.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


enum {
	DAY_MASK = 0x1FF,
	PERSONALITY_TRAITS = DEVELOPMENT_CONTROVERSY - DEVELOPMENT_ADAPTABILITY + 1,
	// Values per CSV row after its first two columns: CA, PA, weight, height, sharpness, progress,
	// ratings, personality.
	ROW_FIRST_RATING = 5 + TRAINING_CATEGORY_COUNT,
	ROW_VALUES = ROW_FIRST_RATING + PLAYER_RATING_COUNT + PERSONALITY_TRAITS,
	SUM_VALUES = ROW_VALUES + ROLE_RATING_COUNT, // a month's sums: the row's, then the role ratings
	// u8 in the subobject at [[player+8]+8]: the scheduler skips development while 0x20 is set.
	DEVELOPMENT_FLAGS_BYTE = 0x142,
	NO_DEVELOPMENT = 0x20,
	INJURY_LIMIT = 32,          // the game's injuries develop handles per player
	PLANNED_INJURY_SIZE = 0x40, // covers every injury field the routines read (to +0x33)
};

// The routine's first bytes, as game.c checks the match functions (only this job calls it).
static const char developPrologue[] =
	"\x55\x41\x57\x41\x56\x41\x55\x41\x54\x56\x57\x53\x48\x81\xEC\xF8";

typedef struct Simulation {
	uint8_t *player;                      // the game's player, developed in place
	uint8_t original[PLAYER_RECORD_SIZE]; // the player when the job started
	int32_t week;                         // the training manager's week
	uint32_t id;                          // PERSON_ROW_ID: sets the development day
	unsigned firstDays;                   // days until the player's next development day
	uint8_t startDate[4];                 // the game's date (RVA_CURRENT_DATE), put back after
	const uint32_t *seeds;
	size_t seedCount;
	unsigned months;
	FILE *csv;
	bool perSeed;                    // one row per seed and month, not averages
	double *sums;                    // (months + 1) x SUM_VALUES, over the seeds
	int16_t *rows;                   // perSeed: seedCount x (months + 1) x ROW_VALUES, else NULL
	size_t rowCount;                 // rows recorded so far
	bool written;                    // every row was written
	const wchar_t *profile;          // sample file (profiler.h), or NULL
	const DevelopmentValues *values; // from a development file, or NULL
	DevelopmentSnapshot before;      // the file's fields before `values` were applied
	DevelopmentSnapshot start;       // and as every seed starts
	const char *failure;             // why the simulation did not run, or NULL
	// The file's injury windows as injuries the routine can read (only the fields it reads).
	uint8_t planned[DEVELOPMENT_INJURY_LIMIT][PLANNED_INJURY_SIZE];
} Simulation;

// The injury list the routine sees for one development (swapInjuries): the game's injuries that
// are still current and the planned ones under way, in develop's own vector.
typedef struct InjuryList {
	uint8_t **slot;     // player + PLAYER_INJURIES while swapped, else NULL
	uint8_t *original;  // the game's list there (may be NULL)
	uint8_t *vector[3]; // begin, end, capacity
	uint8_t *entries[INJURY_LIMIT + DEVELOPMENT_INJURY_LIMIT];
} InjuryList;

typedef struct CurrentSchedule {
	uint8_t *player;
	bool found;
	uint16_t sessions[SCHEDULE_SESSIONS];
} CurrentSchedule;

static void simulateAll(void *context);
static void readSchedule(void *context);

static const char *checkPlayer(const uint8_t *person, const uint8_t *player);
static bool simulateSeed(Simulation *sim, uint32_t seed, unsigned months);
static void restoreValues(Simulation *sim);
static void dropLaterEvents(const Simulation *sim);
static int dayNumber(const uint8_t *date);
static void planInjuries(Simulation *sim);
static void swapInjuries(Simulation *sim, bool dropHealed, InjuryList *list);
static bool restoreInjuries(const InjuryList *list);
static bool writeHeader(FILE *csv, bool perSeed);
static void recordRow(Simulation *sim, unsigned month);
static bool writeRows(const Simulation *sim);

// Finds a player the routine can develop; on failure writes the job result and returns false.
bool develop_findPlayer(
	uint32_t uniqueId,
	uint8_t **person,
	uint8_t **player,
	char *name,
	size_t size
) {
	PeopleIndex people;
	if (!database_loadPeople(&people)) {
		job_writeResult("error: cannot read the people list; is a save loaded?");
		return false;
	}
	*person = database_findPerson(&people, uniqueId);
	*player = *person ? database_playerRecord(*person) : NULL;
	name[0] = 0;
	if (*person && !database_personName(*person, name, size)) {
		(void)snprintf(name, size, "(unnamed, UID %u)", uniqueId);
	}
	database_freePeople(&people);
	const char *error = !*person   ? "no person with that unique ID"
											: !*player ? "that person is not a player"
																 : checkPlayer(*person, *player);
	if (error) {
		job_writeResult("error: %s (%u)", error, uniqueId);
	}
	return error == NULL;
}

// `directory`\<name>.json, the name being the person's common name, or else forename and surname,
// as lowercase hyphenated ASCII (slug.h); player-<unique ID> if no letters are left.
static bool defaultOutput(
	const uint8_t *person,
	uint32_t uniqueId,
	const wchar_t *directory,
	wchar_t *out,
	char *fileName,
	size_t fileNameSize
) {
	char name[PLAYER_NAME_LENGTH];
	char slug[PLAYER_NAME_LENGTH];
	if (!database_personCommonName(person, name, sizeof name) &&
			!database_personName(person, name, sizeof name)) {
		name[0] = 0;
	}
	if (!slug_fromName(name, slug, sizeof slug)) {
		(void)snprintf(slug, sizeof slug, "player-%u", uniqueId);
	}
	int written = snprintf(fileName, fileNameSize, "%s.json", slug);
	size_t length = wcslen(directory);
	bool separator = length && directory[length - 1] != L'\\' && directory[length - 1] != L'/';
	if (written < 0 || (size_t)written >= fileNameSize ||
			length + separator + (size_t)written >= HARNESS_PATH_LENGTH) {
		return false;
	}
	wmemcpy(out, directory, length);
	if (separator) {
		out[length++] = L'\\';
	}
	for (int i = 0; i <= written; ++i) { // the name is ASCII; <= copies its terminator
		out[length + (size_t)i] = (wchar_t)fileName[i];
	}
	return true;
}

void jobs_getDevelopment(const Job *job) {
	uint8_t *person = NULL;
	uint8_t *player = NULL;
	char name[PLAYER_NAME_LENGTH];
	if (!develop_findPlayer(job->personId, &person, &player, name, sizeof name)) {
		return;
	}
	wchar_t path[HARNESS_PATH_LENGTH];
	char fileName[PLAYER_NAME_LENGTH + 8] = "";
	const wchar_t *output = job->output;
	if (!output[0]) {
		if (!defaultOutput(
					person, job->personId, job->outputDirectory, path, fileName, sizeof fileName
				)) {
			job_writeResult("error: cannot name the output file; give one");
			return;
		}
		output = path;
	}
	CurrentSchedule current = {.player = player};
	bool hasSchedule = freeze_run(readSchedule, &current) == FREEZE_OK && current.found;
	const char *note = hasSchedule ? "" : " (no training schedule found: not written)";
	log_message("get_development: player record at %p", (void *)player); // for memory tools
	if (!developmentFile_write(
				output, player, job->personId, name, hasSchedule ? current.sessions : NULL
			)) {
		job_writeResult("error: cannot write the output file");
	} else if (fileName[0]) {
		log_message("get_development: %s (%u) -> %s%s", name, job->personId, fileName, note);
		job_writeResult("ok: %s (%u), wrote %s%s", name, job->personId, fileName, note);
	} else {
		log_message("get_development: %s (%u)%s", name, job->personId, note);
		job_writeResult("ok: %s (%u)%s", name, job->personId, note);
	}
}

// Runs on freeze_run's worker thread: the lookup may create the week's schedule.
static void readSchedule(void *context) {
	CurrentSchedule *current = context;
	current->found = schedule_readCurrent(current->player, current->sessions);
}

static void freeSimulation(Simulation *sim) {
	if (sim) {
		free(sim->sums);
		free(sim->rows);
		free(sim);
	}
}

// A zeroed Simulation with room for its results, or NULL without the memory.
// shortcut: per-seed rows are held until the end, as each ends with averages over every seed (about
// 190 bytes a row); write them to a temporary file if runs of millions of rows are needed.
static Simulation *
newSimulation(const uint32_t *seeds, size_t seedCount, unsigned months, bool perSeed) {
	Simulation *sim = calloc(1, sizeof *sim);
	if (!sim) {
		return NULL;
	}
	size_t rowsPerSeed = (size_t)months + 1;
	sim->seeds = seeds;
	sim->seedCount = seedCount;
	sim->months = months;
	sim->perSeed = perSeed;
	sim->sums = calloc(rowsPerSeed * SUM_VALUES, sizeof *sim->sums);
	sim->rows = perSeed ? calloc(seedCount * rowsPerSeed, ROW_VALUES * sizeof *sim->rows) : NULL;
	if (!sim->sums || (perSeed && !sim->rows)) {
		freeSimulation(sim);
		return NULL;
	}
	return sim;
}

void jobs_develop(const Job *job) {
	uint8_t *person = NULL;
	uint8_t *player = NULL;
	char name[PLAYER_NAME_LENGTH];
	if (!develop_findPlayer(job->personId, &person, &player, name, sizeof name)) {
		return;
	}
	char error[160] = "";
	DevelopmentValues *values = job->values ? malloc(sizeof *values) : NULL;
	if (job->values && (!values || !developmentFile_parse(job->values, values, error, sizeof error) ||
											 !developmentFile_fits(player, values, error, sizeof error))) {
		job_writeResult("error: %s", values ? error : "out of memory");
		free(values);
		return;
	}
	Simulation *sim = newSimulation(job->seeds, job->seedCount, job->months, job->perSeedBreakdown);
	uint8_t *manager = NULL;
	uint8_t today[4];
	if (!sim) {
		job_writeResult("error: out of memory; use fewer seeds or months");
	} else if (!memory_readPointer(game_address(RVA_TRAINING_MANAGER), 0, &manager) || !manager ||
						 !memory_read(manager + TRAINING_MANAGER_WEEK, &sim->week, sizeof sim->week) ||
						 !memory_read(player, sim->original, sizeof sim->original) ||
						 !memory_readU32(person, PERSON_ROW_ID, &sim->id) ||
						 !memory_read(game_address(RVA_CURRENT_DATE), today, sizeof today)) {
		job_writeResult("error: cannot read the training manager, the date or the player");
	} else if (!(sim->csv = _wfopen(job->output, L"wb")) || !writeHeader(sim->csv, sim->perSeed)) {
		job_writeResult("error: cannot write the output file");
	} else {
		sim->firstDays = calendar_daysToDevelopment(today, sim->id);
		sim->player = player;
		sim->values = values;
		sim->profile = job->profile[0] ? job->profile : NULL;
		log_message(
			"develop: %s (%u), %zu seeds x %u months, next development in %u days, %zu values set",
			name,
			job->personId,
			job->seedCount,
			job->months,
			sim->firstDays,
			values ? values->count : 0
		);
		FreezeResult frozen = freeze_run(simulateAll, sim);
		bool written = fclose(sim->csv) == 0 && sim->written;
		sim->csv = NULL;
		if (frozen == FREEZE_NOT_PAUSED) {
			job_writeResult("error: cannot pause the game's threads; is the game idle? See harness.log");
		} else if (frozen == FREEZE_TIMED_OUT) {
			job_writeResult(
				"error: the simulation outlasted the watchdog; restart FM24. See harness.log"
			);
		} else if (sim->failure) {
			job_writeResult("error: %s", sim->failure);
		} else if (!written) {
			job_writeResult("error: cannot write the output file");
		} else {
			job_writeResult(
				"ok: %s (%u), %zu seeds x %u months; reload the save before playing on",
				name,
				job->personId,
				job->seedCount,
				job->months
			);
		}
	}
	if (sim && sim->csv) {
		(void)fclose(sim->csv);
	}
	freeSimulation(sim);
	free(values);
}

// Why this player cannot be simulated, or NULL.
static const char *checkPlayer(const uint8_t *person, const uint8_t *player) {
	if (memcmp(game_address(RVA_PLAYER_DEVELOP), developPrologue, sizeof developPrologue - 1) != 0) {
		return "this game build's development routine is not the one the harness knows";
	}
	// shortcut: db::ACTUAL_PLAYER only; a player who is also staff is a bigger object with the
	// person elsewhere, so the file's person fields would be missed. Support it once its layout is
	// known.
	if (person != player + PLAYER_PERSON) {
		return "players who are also staff are not supported";
	}
	uint8_t *offsets = NULL;
	int32_t flagsBase = 0;
	uint8_t flags = 0;
	if (!memory_readPointer(player, 8, &offsets) || !memory_read(offsets + 8, &flagsBase, 4) ||
			!memory_read(player + flagsBase + DEVELOPMENT_FLAGS_BYTE, &flags, 1)) {
		return "cannot read the player's development flags";
	}
	return flags & NO_DEVELOPMENT ? "the game does not develop this player" : NULL;
}

bool develop_runHere(
	uint8_t *player,
	const uint32_t *seeds,
	size_t seedCount,
	const wchar_t *output
) {
	Simulation *sim = newSimulation(seeds, seedCount, 1, true); // to compare seeds with the game's
	if (!sim) {
		return false;
	}
	// firstDays stays 0: the development is due now.
	sim->player = player;
	uint8_t *manager = NULL;
	bool ok = memory_readPointer(game_address(RVA_TRAINING_MANAGER), 0, &manager) && manager &&
						memory_read(manager + TRAINING_MANAGER_WEEK, &sim->week, sizeof sim->week) &&
						memory_read(player, sim->original, sizeof sim->original) &&
						(sim->csv = _wfopen(output, L"wb")) != NULL && writeHeader(sim->csv, true);
	if (ok) {
		simulateAll(sim);
		ok = sim->written;
	}
	if (sim->csv) {
		ok = fclose(sim->csv) == 0 && ok;
	}
	freeSimulation(sim);
	return ok;
}

// Runs on freeze_run's worker thread while the game's own threads are paused, or on the game's
// thread from develop_runHere.
static void simulateAll(void *context) {
	Simulation *sim = context;
	memcpy(sim->startDate, game_address(RVA_CURRENT_DATE), sizeof sim->startDate);
	planInjuries(sim);
	if (sim->values) {
		developmentFile_save(sim->player, &sim->before);
		developmentFile_apply(sim->player, sim->values);
		memcpy(sim->original, sim->player, sizeof sim->original); // every seed starts from these
	}
	developmentFile_save(sim->player, &sim->start);
	size_t weeks = sim->values ? sim->values->scheduleWeeks : 0;
	// Without a file schedule the hook only logs the club's weeks, so develop runs without it.
	bool hooked = schedule_override(weeks ? sim->values->schedule : NULL, weeks);
	if (weeks && !hooked) {
		sim->failure = "cannot replace the training schedule; see harness.log";
		sim->written = false;
	} else {
		sim->written = true;
	}
	Profiler *profiler = sim->profile ? profiler_start(sim->profile) : NULL;
	if (sim->profile && !profiler) {
		sim->failure = "cannot start the profiler; see harness.log";
		sim->written = false;
	}
	for (size_t i = 0; i < sim->seedCount && sim->written; ++i) {
		sim->written = simulateSeed(sim, sim->seeds[i], sim->months);
	}
	profiler_stop(profiler);
	if (hooked) {
		schedule_release();
	}
	memcpy(game_address(RVA_CURRENT_DATE), sim->startDate, sizeof sim->startDate);
	restoreValues(sim);
	if (sim->values) {
		developmentFile_restore(sim->player, &sim->before);
	}
	if (sim->written) {
		sim->written = writeRows(sim);
	}
}

// Sets the file's plan for this month (from 0): the last month given repeats.
// The game's fitness update: sharpness, fatigue and condition brought up to its date.
static void updateFitness(uint8_t *player) {
	uint8_t *manager = NULL;
	if (memory_readPointer(game_address(RVA_PLAYER_MANAGER), 0, &manager)) {
		((PlayerFitnessUpdateFn)game_function(RVA_PLAYER_FITNESS_UPDATE))(manager, player, 1);
	}
}

// Plays the month's planned matches, for sharpness: spread evenly over the `days` from the game's
// date to this month's development, each after the game's update for the days before it. Leaves
// the date where it was.
// shortcut: the matches' other effects (condition, fatigue, injuries) aren't simulated.
static void playMonth(Simulation *sim, unsigned month, unsigned days, uint64_t *random) {
	const DevelopmentValues *values = sim->values;
	size_t index = month < values->playMonths ? month : values->playMonths - 1;
	unsigned count = values->playCount[index];
	uint8_t *date = game_address(RVA_CURRENT_DATE);
	uint8_t start[4];
	memcpy(start, date, sizeof start);
	for (unsigned k = 0; k < count; ++k) {
		memcpy(date, start, sizeof start);
		calendar_addDays(date, (int)((2 * k + 1) * days / (2 * count)));
		updateFitness(sim->player);
		uint16_t sharpness = sharpness_afterMatch(
			memory_loadU16(sim->player + PLAYER_SHARPNESS),
			values->playMinutes[index],
			sharpness_drawFactor(random)
		);
		memcpy(sim->player + PLAYER_SHARPNESS, &sharpness, sizeof sharpness);
	}
	memcpy(date, start, sizeof start);
}

static void planMonth(uint8_t *player, const DevelopmentValues *values, unsigned month) {
	size_t planned = values->matchMonths;
	if (planned) {
		// The routine moves this to last_total and bands it (knowledge-base section 20).
		// shortcut: the match count isn't planned, as the band reads only the total; plan it if
		// another use of the count turns up.
		uint16_t points = values->matchPoints[month < planned ? month : planned - 1];
		memcpy(player + PLAYER_DEVELOPMENT_PERIOD, &points, sizeof points);
	}
	size_t focused = values->focusMonths;
	uint8_t *record = NULL;
	// The weekly and monthly routines read the focus (knowledge-base section 15); the record
	// exists, made by developmentFile_apply if the player had none.
	if (focused && memory_readPointer(player, PLAYER_FOCUS_RECORD, &record)) {
		record[FOCUS_ID] = values->focus[month < focused ? month : focused - 1];
	}
}

static bool simulateSeed(Simulation *sim, uint32_t seed, unsigned months) {
	PlayerDevelopFn develop = (PlayerDevelopFn)game_function(RVA_PLAYER_DEVELOP);
	restoreValues(sim);
	memcpy(game_address(RVA_CURRENT_DATE), sim->startDate, sizeof sim->startDate);
	schedule_restart();     // a file's schedule starts from its first week for every seed
	rng_seedThread(seed);   // the routine draws from this thread's PCG
	uint64_t random = seed; // the planned matches' draws (sharpness_drawFactor)
	recordRow(sim, 0);
	for (unsigned month = 0; month < months; ++month) {
		// From one development day to the next, with the weekly training the game runs between.
		uint8_t *date = game_address(RVA_CURRENT_DATE);
		unsigned days = month == 0 ? sim->firstDays : calendar_daysToDevelopment(date, sim->id);
		int32_t weeks = (int32_t)calendar_trainingWeeks(date, days);
		// The routine trains the weeks since PLAYER_TRAINING_WEEK (a signed comparison), then
		// sets it to the manager's week again.
		int32_t lastTrained = sim->week - weeks;
		// shortcut: 0 means "never trained" to the game, so in the save's week 4 or 5 a month
		// gets one extra week. Harmless after that.
		memcpy(sim->player + PLAYER_TRAINING_WEEK, &(int32_t){lastTrained ? lastTrained : -1}, 4);
		// The routine dates the weeks it trains back from the game's date, and ages the player by
		// it: move it to this month's development day, or it trains the weeks before the start.
		bool played = sim->values && sim->values->playMonths;
		if (played) {
			playMonth(sim, month, days, &random);
		}
		calendar_addDays(date, (int)days);
		if (played) {
			updateFitness(sim->player); // the days since the last match
		}
		if (sim->values) {
			planMonth(sim->player, sim->values, month);
		}
		// At the real date the game's list is current; once the date moves on, it would have
		// dropped the injuries healed by then.
		InjuryList injuries = {0};
		swapInjuries(sim, days != 0, &injuries);
		develop(sim->player, false, 1);
		if (!restoreInjuries(&injuries)) {
			sim->failure = "the development routine changed the injury list; reload the save";
			return false;
		}
		recordRow(sim, month + 1);
	}
	return true;
}

// The fields the simulation is about, the only ones put back between seeds and at the end. Nothing
// points into them. Everything else the routine changed stays as it left it: the player's other
// fields describe lists and objects shared with the rest of the game (e.g. the list at +0x178 that
// the player's teardown destroys), and putting them back alone crashed the game later.
static const struct {
	size_t offset;
	size_t size;
} restoredFields[] = {
	{PLAYER_WEIGHT, 1},
	{PLAYER_HEIGHT, 2},
	{PLAYER_HOME_REPUTATION, 6}, // home, current and world
	{PLAYER_TRAINING_WEEK, 4},
	{PLAYER_TRAINING_PROGRESS, TRAINING_CATEGORY_COUNT},
	{PLAYER_CURRENT_ABILITY, 2},
	{PLAYER_POTENTIAL_ABILITY, 2},
	{PLAYER_RATINGS, PLAYER_RATING_COUNT},
	{PLAYER_PERSON + PERSON_DATE_OF_BIRTH, 4},
	{PLAYER_PERSON + PERSON_PERSONALITY, 8}, // youth players' personalities develop too
	// The fitness update's own date and state: the routine runs it too, so without them each seed
	// would start from the dates the last one left.
	{PLAYER_FITNESS_DATE, 4},
	{PLAYER_FITNESS_STATE, 6},
};

void develop_restoreFields(uint8_t *player, const uint8_t *original) {
	for (size_t i = 0; i < sizeof restoredFields / sizeof restoredFields[0]; ++i) {
		size_t offset = restoredFields[i].offset;
		memcpy(player + offset, original + offset, restoredFields[i].size);
	}
}

// Puts the simulated fields back as they were when the job started, so every seed starts with the
// same ratings, abilities, progress, build, reputation, personality and age.
static void restoreValues(Simulation *sim) {
	develop_restoreFields(sim->player, sim->original);
	// The development file's fields too, training happiness among them: the routine updates it.
	developmentFile_restore(sim->player, &sim->start);
	dropLaterEvents(sim);
}

// Frees the player's events dated after the run's first date, as the game does (sub_142904FB0).
// The routine only drops old events, so those a seed leaves would never go once the date is back:
// they piled up, and every simulated week and month scans them all.
static void dropLaterEvents(const Simulation *sim) {
	uint8_t *list = NULL;
	void **bounds[2] = {NULL, NULL};
	if (!memory_read(sim->player + PLAYER_EVENTS, &list, sizeof list) || !list ||
			!memory_read(list, bounds, sizeof bounds)) {
		return;
	}
	int today = dayNumber(sim->startDate);
	void **kept = bounds[0];
	for (void **entry = bounds[0]; entry < bounds[1]; ++entry) {
		void **event = *entry;
		if (dayNumber((uint8_t *)event + EVENT_DATE) <= today) {
			*kept++ = event;
			continue;
		}
		void **vtable = *(void ***)event[0];
		((EventReleaseFn)game_functionAt(vtable[2]))(event[0], event);
		((EventFreeFn)game_function(RVA_EVENT_FREE))(event);
	}
	memcpy(list + sizeof(void *), &kept, sizeof(void *)); // the vector's end
}

// Days since 1 January of year 1 for a date as addDays stores it.
static int dayNumber(const uint8_t *date) {
	int year = memory_loadU16(date + 2) - 1;
	return 365 * year + year / 4 - year / 100 + year / 400 + (memory_loadU16(date) & DAY_MASK);
}

// Whether the game would have dropped `injury` by `today`: sub_142741D60 counts days from its end
// in either direction, so a healed one left in the list zeroes every rise (knowledge-base section
// 19, v1383). Injuries timed in weeks, or in the form marked by bit 15, are kept.
static bool isHealed(const uint8_t *injury, int today) {
	uint16_t length = 0;
	int8_t weeks = 0;
	uint8_t start[4];
	return memory_readU16(injury, INJURY_DAYS, &length) &&
				 memory_read(injury + INJURY_WEEKS, &weeks, 1) &&
				 memory_read(injury + INJURY_START, start, 4) && weeks < 0 && !(length & 0x8000) &&
				 today >= dayNumber(start) + length;
}

// The file's injury windows as injuries starting `start` days after the run's first date. Only the
// fields the development and weekly routines read are set (sub_142741D60, sub_1421781F0,
// sub_1438F1890); the pointers stay NULL, as nothing those routines call reads them.
static void planInjuries(Simulation *sim) {
	size_t windows = sim->values ? sim->values->injuryWindows : 0;
	for (size_t i = 0; i < windows; ++i) {
		uint8_t *injury = sim->planned[i];
		memcpy(injury + INJURY_START, sim->startDate, 4);
		calendar_addDays(injury + INJURY_START, sim->values->injuryStart[i]);
		memset(injury + INJURY_START + 4, 0xFF, 4); // as in the game's injuries
		memcpy(injury + INJURY_DAYS, &sim->values->injuryDays[i], 2);
		injury[INJURY_TYPE] = 1;
		injury[INJURY_WEEKS] = 0xFF; // timed in days
	}
}

// Points the player's injury list at develop's own for the routine's call when it differs from the
// game's: without the injuries healed by today if `dropHealed`, and with the planned ones under
// way today. Leaves `list` empty, and the game's list in place, otherwise.
static void swapInjuries(Simulation *sim, bool dropHealed, InjuryList *list) {
	// memory_read, not memory_readPointer: no list, or an empty one (NULL begin and end), is common.
	uint8_t *original = NULL;
	uint8_t *bounds[2] = {NULL, NULL};
	if (!memory_read(sim->player + PLAYER_INJURIES, &original, sizeof original) ||
			(original && (!memory_read(original, bounds, sizeof bounds) || bounds[1] < bounds[0] ||
										 (size_t)(bounds[1] - bounds[0]) > INJURY_LIMIT * sizeof(void *)))) {
		return; // shortcut: a list longer than INJURY_LIMIT is left as it is
	}
	uint8_t *first = bounds[0];
	uint8_t *last = bounds[1];
	int today = dayNumber(game_address(RVA_CURRENT_DATE));
	size_t count = 0;
	bool changed = false;
	for (uint8_t **entry = (uint8_t **)first; entry < (uint8_t **)last; ++entry) {
		if (dropHealed && isHealed(*entry, today)) {
			changed = true;
		} else {
			list->entries[count++] = *entry;
		}
	}
	size_t windows = sim->values ? sim->values->injuryWindows : 0;
	for (size_t i = 0; i < windows; ++i) {
		uint8_t *injury = sim->planned[i];
		if (dayNumber(injury + INJURY_START) <= today && !isHealed(injury, today)) {
			list->entries[count++] = injury;
			changed = true;
		}
	}
	if (!changed) {
		return;
	}
	list->slot = (uint8_t **)(sim->player + PLAYER_INJURIES);
	list->original = original;
	list->vector[0] = (uint8_t *)list->entries;
	list->vector[1] = list->vector[2] = (uint8_t *)(list->entries + count);
	*list->slot = (uint8_t *)list->vector;
}

// Puts the game's list back. False if the routine replaced or resized develop's list meanwhile;
// the game's is put back regardless, as develop's is gone with the caller's stack.
static bool restoreInjuries(const InjuryList *list) {
	if (!list->slot) {
		return true;
	}
	bool intact = *list->slot == (uint8_t *)list->vector &&
								list->vector[0] == (uint8_t *)list->entries && list->vector[1] == list->vector[2];
	*list->slot = list->original;
	return intact;
}

// Per-seed rows start "seed,month"; averaged rows "month,seeds" (how many seeds each averages).
static bool writeHeader(FILE *csv, bool perSeed) {
	fputs(perSeed ? "seed,month" : "month,seeds", csv);
	fputs(",current_ability,potential_ability,weight,height,sharpness", csv);
	for (size_t i = 0; i < TRAINING_CATEGORY_COUNT; ++i) {
		fprintf(csv, ",progress_%s", labels_categoryName(i));
	}
	for (size_t i = 0; i < PLAYER_RATING_COUNT; ++i) {
		fprintf(csv, ",%s", labels_ratingName(i));
	}
	for (size_t i = 0; i < PERSONALITY_TRAITS; ++i) {
		fprintf(csv, ",%s", developmentFields[DEVELOPMENT_ADAPTABILITY + i].name);
	}
	for (size_t i = 0; i < ROLE_RATING_COUNT; ++i) {
		const char *role = roleRatings_name(i);
		fprintf(csv, ",rating_%s_average,rating_%s_difference", role, role);
	}
	return fputc('\n', csv) != EOF;
}

// A row's values, in writeHeader's order after its first two columns.
static void rowValues(const uint8_t *player, int out[ROW_VALUES]) {
	size_t n = 0;
	out[n++] = memory_loadU16(player + PLAYER_CURRENT_ABILITY);
	out[n++] = memory_loadU16(player + PLAYER_POTENTIAL_ABILITY);
	out[n++] = player[PLAYER_WEIGHT];
	out[n++] = memory_loadU16(player + PLAYER_HEIGHT);
	out[n++] = memory_loadU16(player + PLAYER_SHARPNESS);
	for (size_t i = 0; i < TRAINING_CATEGORY_COUNT; ++i) {
		int progress = player[PLAYER_TRAINING_PROGRESS + i]; // stored as s8
		out[n++] = progress > INT8_MAX ? progress - 256 : progress;
	}
	for (size_t i = 0; i < PLAYER_RATING_COUNT; ++i) {
		out[n++] = player[PLAYER_RATINGS + i];
	}
	for (size_t i = 0; i < PERSONALITY_TRAITS; ++i) {
		out[n++] = player[PLAYER_PERSON + PERSON_PERSONALITY + i];
	}
}

// Adds the player's values and role ratings to the month's sums, and keeps the row if each seed is
// written.
static void recordRow(Simulation *sim, unsigned month) {
	int values[ROW_VALUES];
	float roles[ROLE_RATING_COUNT];
	rowValues(sim->player, values);
	roleRatings_score(
		sim->player + PLAYER_RATINGS, sim->player + PLAYER_PERSON + PERSON_PERSONALITY, roles
	);
	double *sums = &sim->sums[(size_t)month * SUM_VALUES];
	for (size_t i = 0; i < ROW_VALUES; ++i) {
		sums[i] += values[i];
	}
	for (size_t i = 0; i < ROLE_RATING_COUNT; ++i) {
		sums[ROW_VALUES + i] += roles[i];
	}
	if (sim->rows) {
		int16_t *row = &sim->rows[sim->rowCount++ * ROW_VALUES];
		for (size_t i = 0; i < ROW_VALUES; ++i) {
			row[i] = (int16_t)values[i];
		}
	}
}

// Each role's rating at `month`, averaged over the seeds, and its difference from month 0's. The
// rating is blank while the player's familiarity (averaged too) is below 15 in the role's
// positions, and the difference if it was in either month.
static void writeRoles(const Simulation *sim, unsigned month) {
	const double *sums[2] = {sim->sums, &sim->sums[(size_t)month * SUM_VALUES]};
	double count = (double)sim->seedCount;
	double positions[2][DEVELOPMENT_POSITION_COUNT];
	for (size_t i = 0; i < DEVELOPMENT_POSITION_COUNT; ++i) {
		positions[0][i] = sums[0][ROW_FIRST_RATING + i] / count;
		positions[1][i] = sums[1][ROW_FIRST_RATING + i] / count;
	}
	for (size_t role = 0; role < ROLE_RATING_COUNT; ++role) {
		double rating[2];
		bool playable[2];
		for (size_t i = 0; i < 2; ++i) {
			rating[i] = sums[i][ROW_VALUES + role] / count;
			playable[i] = roleRatings_playable(role, positions[i]);
		}
		fputc(',', sim->csv);
		if (playable[1]) {
			fprintf(sim->csv, "%.4f", rating[1]);
		}
		fputc(',', sim->csv);
		if (playable[0] && playable[1]) {
			fprintf(sim->csv, "%.4f", rating[1] - rating[0]);
		}
	}
}

// One row per seed and month, or one per month with every value averaged over the seeds.
static bool writeRows(const Simulation *sim) {
	const int16_t *row = sim->rows;
	for (size_t seed = 0; seed < (sim->perSeed ? sim->seedCount : 1); ++seed) {
		for (unsigned month = 0; month <= sim->months; ++month) {
			if (sim->perSeed) {
				fprintf(sim->csv, "%u,%u", sim->seeds[seed], month);
				for (size_t i = 0; i < ROW_VALUES; ++i) {
					fprintf(sim->csv, ",%d", *row++);
				}
			} else {
				fprintf(sim->csv, "%u,%zu", month, sim->seedCount);
				for (size_t i = 0; i < ROW_VALUES; ++i) {
					double sum = sim->sums[(size_t)month * SUM_VALUES + i];
					fprintf(sim->csv, ",%.3f", sum / (double)sim->seedCount);
				}
			}
			writeRoles(sim, month);
			if (fputc('\n', sim->csv) == EOF) {
				return false;
			}
		}
	}
	return true;
}
