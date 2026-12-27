// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

// Job "preview_training": what one week of the game's own weekly training does to a player, for
// each training unit (offensive, defensive, goalkeeping): the category loads (sub_143913940), the
// target rating each moves progress toward (sub_143919DA0) and the progress after the week
// (knowledge-base/ FM24 Training — Attribute Growth.md, section 6). The weekly routine runs for
// real, so the numbers are the game's own; two of its calls are redirected to force the unit and to
// read the loads and targets. Written as a CSV of PreviewRow lines (training_preview.h). The player
// is put back.
//
// The routine skips categories 2-4 at random each week (a PCG roll: one in eight for outfielders,
// one in three for goalkeepers), so a unit's week is run with seeds 1, 2, ... until each has been
// rated.

#include "calendar.h"
#include "development_file.h"
#include "freeze.h"
#include "game.h"
#include "job.h"
#include "labels.h"
#include "log.h"
#include "memory.h"
#include "rng.h"
#include "schedule.h"
#include "training_preview.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>


enum {
	DAYS_PER_WEEK = 7,
	CALL_LENGTH = 5, // E8 rel32
	CALL_OPCODE = 0xE8,
	TRAMPOLINE_SIZE = 16,
	FIRST_RANDOM_CATEGORY = 2, // categories 2-4 are skipped at random
	LAST_RANDOM_CATEGORY = 4,
	NO_FLOOR = -100, // what the target function returns for an untrained category
};

// A `call` in the game's code redirected through a jump page within rel32 reach.
typedef struct CallHook {
	uint32_t site;     // the call instruction's RVA
	uint32_t original; // the function it calls
	uint8_t *trampoline;
} CallHook;

// What the redirected calls saw during the week being run.
typedef struct Capture {
	unsigned unit; // the unit the load call is made with
	bool loaded;
	float loads[PREVIEW_CATEGORIES];
	bool rated[PREVIEW_CATEGORIES];
	int load[PREVIEW_CATEGORIES];
	int floor[PREVIEW_CATEGORIES];
	int ceiling[PREVIEW_CATEGORIES];
	int target[PREVIEW_CATEGORIES];
} Capture;

typedef struct Preview {
	uint8_t *player;
	uint8_t *manager;
	uint8_t original[PLAYER_RECORD_SIZE]; // the player as every week starts
	int32_t week;                         // the training manager's week
	uint8_t startDate[4];
	const DevelopmentValues *values;
	DevelopmentSnapshot before; // the file's fields before `values` were applied
	DevelopmentSnapshot start;  // and as every week starts
	PreviewRow rows[PREVIEW_ROWS];
	bool loadsRead[PREVIEW_UNITS]; // the unit's rows have their loads
	const char *failure;
} Preview;

static Capture capture;
static CallHook loadHook = {RVA_WEEKLY_LOAD_CALL, RVA_WEEKLY_LOAD, NULL};
static CallHook targetHook = {RVA_WEEKLY_TARGET_CALL, RVA_WEEKLY_TARGET, NULL};

// Stands in for the weekly load: the same call for the unit being previewed.
static char onLoad(
	uint8_t *manager,
	uint8_t *player,
	float *loads,
	uint8_t *schedule,
	uint8_t unit,
	uint64_t *roles,
	uint8_t *rest
) {
	(void)unit;
	char result = ((WeeklyLoadFn)game_function(RVA_WEEKLY_LOAD))(
		manager, player, loads, schedule, (uint8_t)capture.unit, roles, rest
	);
	memcpy(capture.loads, loads, sizeof capture.loads);
	capture.loaded = true;
	return result;
}

// Stands in for the target rating: the same call, noting its inputs and result.
static char onTarget(
	char load,
	char coaching,
	char form,
	char ceiling,
	char floor,
	float condition,
	uint8_t *player,
	uint8_t category
) {
	char target = ((WeeklyTargetFn)game_function(RVA_WEEKLY_TARGET))(
		load, coaching, form, ceiling, floor, condition, player, category
	);
	if (category < PREVIEW_CATEGORIES && !capture.rated[category]) {
		capture.rated[category] = true;
		capture.load[category] = (int)load;
		capture.floor[category] = (int)floor;
		capture.ceiling[category] = (int)ceiling;
		capture.target[category] = (int)target;
	}
	return target;
}

// Points the hook's call at `target` if it calls the function or its trampoline now.
static bool patchCall(CallHook *hook, const uint8_t *target) {
	uint8_t *call = game_address(hook->site);
	int32_t displacement = 0;
	memcpy(&displacement, call + 1, sizeof displacement);
	const uint8_t *current = call + CALL_LENGTH + displacement;
	if (call[0] != CALL_OPCODE || (current != (const uint8_t *)game_address(hook->original) &&
																	(!hook->trampoline || current != hook->trampoline))) {
		log_message("preview: fm.exe+0x%x is not a call of fm.exe+0x%x", hook->site, hook->original);
		return false;
	}
	displacement = (int32_t)(target - (call + CALL_LENGTH));
	DWORD protection = 0;
	if (!VirtualProtect(call + 1, sizeof displacement, PAGE_EXECUTE_READWRITE, &protection)) {
		log_message("preview: cannot unprotect the call (Windows error %lu)", GetLastError());
		return false;
	}
	memcpy(call + 1, &displacement, sizeof displacement);
	VirtualProtect(call + 1, sizeof displacement, protection, &protection);
	FlushInstructionCache(GetCurrentProcess(), call, CALL_LENGTH);
	return true;
}

static bool installHook(CallHook *hook, void (*replacement)(void)) {
	if (!hook->trampoline) {
		uint8_t *memory = game_allocateNear(TRAMPOLINE_SIZE);
		if (!memory) {
			return false;
		}
		static const uint8_t jump[6] = {0xFF, 0x25, 0, 0, 0, 0}; // jmp [rip+0]
		memcpy(memory, jump, sizeof jump);
		memcpy(memory + sizeof jump, &replacement, sizeof replacement);
		FlushInstructionCache(GetCurrentProcess(), memory, TRAMPOLINE_SIZE);
		hook->trampoline = memory;
	}
	return patchCall(hook, hook->trampoline);
}

static bool removeHook(CallHook *hook) {
	return patchCall(hook, game_address(hook->original));
}

static int8_t progressOf(const uint8_t *player, unsigned category) {
	return (int8_t)player[PLAYER_TRAINING_PROGRESS + category];
}

// Runs the weekly routine for `unit` with `seed` on the player as every week starts, then reads
// what the calls saw.
static void runWeek(Preview *preview, unsigned unit, uint32_t seed) {
	uint8_t *date = game_address(RVA_CURRENT_DATE);
	develop_restoreFields(preview->player, preview->original);
	developmentFile_restore(preview->player, &preview->start);
	memcpy(date, preview->startDate, sizeof preview->startDate);
	// The routine dates the weeks it trains back from the game's date: move it on a week so the
	// week trained is the one starting today.
	calendar_addDays(date, DAYS_PER_WEEK);
	int32_t last = preview->week - 1;
	// shortcut: 0 means "never trained" to the game, as in develop's weeks.
	memcpy(preview->player + PLAYER_TRAINING_WEEK, &(int32_t){last ? last : -1}, 4);
	capture = (Capture){.unit = unit};
	rng_seedThread(seed);
	((WeeklyTrainingFn)game_function(RVA_WEEKLY_TRAINING))(
		preview->manager, preview->player, 0, 0, 0, 0
	);
	memcpy(date, preview->startDate, sizeof preview->startDate);
}

// Fills the unit's rows from the week just run: loads from the first seed that made the load call,
// targets and progress for each category not yet rated.
static void recordWeek(Preview *preview, unsigned unit, uint32_t seed) {
	bool loads = capture.loaded && !preview->loadsRead[unit];
	preview->loadsRead[unit] |= loads;
	for (unsigned category = 0; category < PREVIEW_CATEGORIES; ++category) {
		PreviewRow *row = &preview->rows[unit * PREVIEW_CATEGORIES + category];
		if (loads) {
			row->rawLoad = capture.loads[category];
			row->load = trainingPreview_load(row->rawLoad, &row->flags);
		}
		if (!capture.rated[category] || row->seed != PREVIEW_NOT_EVALUATED) {
			continue;
		}
		int floor = capture.target[category] == NO_FLOOR ? NO_FLOOR : capture.floor[category];
		row->seed = (int)seed;
		row->load = capture.load[category];
		row->target = capture.target[category];
		row->after = (int)progressOf(preview->player, category);
		row->flags |=
			trainingPreview_targetFlags(row->load, capture.ceiling[category], floor, row->target) |
			trainingPreview_progressFlags(row->after, floor);
	}
}

static bool randomCategoriesRated(const Preview *preview, unsigned unit) {
	for (unsigned category = FIRST_RANDOM_CATEGORY; category <= LAST_RANDOM_CATEGORY; ++category) {
		if (preview->rows[unit * PREVIEW_CATEGORIES + category].seed == PREVIEW_NOT_EVALUATED) {
			return false;
		}
	}
	return true;
}

// Runs on freeze_run's worker thread while the game's own threads are paused.
static void previewAll(void *context) {
	Preview *preview = context;
	memcpy(preview->startDate, game_address(RVA_CURRENT_DATE), sizeof preview->startDate);
	if (preview->values) {
		developmentFile_save(preview->player, &preview->before);
		developmentFile_apply(preview->player, preview->values);
		memcpy(preview->original, preview->player, sizeof preview->original);
	}
	developmentFile_save(preview->player, &preview->start);
	for (unsigned unit = 0; unit < PREVIEW_UNITS; ++unit) {
		for (unsigned category = 0; category < PREVIEW_CATEGORIES; ++category) {
			preview->rows[unit * PREVIEW_CATEGORIES + category] = (PreviewRow){
				.unit = (uint8_t)unit,
				.category = (uint8_t)category,
				.seed = PREVIEW_NOT_EVALUATED,
				.before = progressOf(preview->original, category),
			};
			preview->rows[unit * PREVIEW_CATEGORIES + category].after =
				preview->rows[unit * PREVIEW_CATEGORIES + category].before;
		}
	}
	// The file's first week is every week's schedule; without one, the game's own is used.
	size_t weeks = preview->values ? preview->values->scheduleWeeks : 0;
	bool scheduled = weeks && schedule_override(preview->values->schedule, 1);
	if (weeks && !scheduled) {
		preview->failure = "cannot replace the training schedule; see harness.log";
	} else if (!installHook(&loadHook, (void (*)(void))onLoad) ||
						 !installHook(&targetHook, (void (*)(void))onTarget)) {
		preview->failure = "cannot hook the weekly training; see harness.log";
	} else {
		for (unsigned unit = 0; unit < PREVIEW_UNITS; ++unit) {
			for (uint32_t seed = 1; seed <= PREVIEW_SEEDS; ++seed) {
				runWeek(preview, unit, seed);
				recordWeek(preview, unit, seed);
				if (randomCategoriesRated(preview, unit)) {
					break;
				}
			}
		}
	}
	if (loadHook.trampoline && !removeHook(&loadHook)) {
		preview->failure = "cannot unhook the weekly training; restart FM24";
	}
	if (targetHook.trampoline && !removeHook(&targetHook)) {
		preview->failure = "cannot unhook the weekly training; restart FM24";
	}
	if (scheduled) {
		schedule_release();
	}
	memcpy(game_address(RVA_CURRENT_DATE), preview->startDate, sizeof preview->startDate);
	develop_restoreFields(preview->player, preview->original);
	developmentFile_restore(preview->player, &preview->start);
	if (preview->values) {
		developmentFile_restore(preview->player, &preview->before);
	}
}

static bool writeRows(const wchar_t *path, const PreviewRow *rows) {
	FILE *csv = _wfopen(path, L"wb");
	if (!csv) {
		return false;
	}
	fprintf(csv, "%s\n", trainingPreview_header);
	for (size_t i = 0; i < PREVIEW_ROWS; ++i) {
		char line[128];
		if (!trainingPreview_formatRow(&rows[i], line, sizeof line)) {
			(void)fclose(csv);
			return false;
		}
		fputs(line, csv);
	}
	return fclose(csv) == 0;
}

void jobs_previewTraining(const Job *job) {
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
	Preview *preview = calloc(1, sizeof *preview);
	if (!preview || !memory_readPointer(game_address(RVA_TRAINING_MANAGER), 0, &preview->manager) ||
			!preview->manager ||
			!memory_read(
				preview->manager + TRAINING_MANAGER_WEEK, &preview->week, sizeof preview->week
			) ||
			!memory_read(player, preview->original, sizeof preview->original)) {
		job_writeResult("error: cannot read the training manager or the player");
	} else {
		preview->player = player;
		preview->values = values;
		FreezeResult frozen = freeze_run(previewAll, preview);
		if (frozen == FREEZE_NOT_PAUSED) {
			job_writeResult("error: cannot pause the game's threads; is the game idle? See harness.log");
		} else if (frozen == FREEZE_TIMED_OUT) {
			job_writeResult("error: the preview outlasted the watchdog; restart FM24. See harness.log");
		} else if (preview->failure) {
			job_writeResult("error: %s", preview->failure);
		} else if (!writeRows(job->output, preview->rows)) {
			job_writeResult("error: cannot write the output file");
		} else {
			log_message("preview_training: %s (%u)", name, job->personId);
			job_writeResult("ok: %s (%u), one week of training per unit", name, job->personId);
		}
	}
	free(preview);
	free(values);
}
