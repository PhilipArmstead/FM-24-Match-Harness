// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

// What `fm24ctl preview-training` reports: one week of the game's own weekly training for a player,
// per training unit and category (knowledge-base/FM24 Training — Attribute Growth.md, section 6),
// and which of its values sit on a cap or floor. The DLL writes the CSV and the viewer reads it.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>


enum {
	PREVIEW_UNITS = 3, // offensive, defensive, goalkeeping (the weekly load's playerUnit)
	PREVIEW_CATEGORIES = 11,
	PREVIEW_ROWS = PREVIEW_UNITS * PREVIEW_CATEGORIES,
	PREVIEW_SEEDS = 16, // seeds tried per unit: the game skips categories 2-4 at random each week
	PREVIEW_LOAD_MAX = 25,
	PREVIEW_PROGRESS_MAX = 50,
	PREVIEW_NOT_EVALUATED = -1, // `seed` of a category the weekly routine never rated
};

typedef enum PreviewFlag {
	PREVIEW_LOAD_CAPPED = 1,     // the load was above 25
	PREVIEW_LOAD_FLOORED = 2,    // the load was below 0
	PREVIEW_TARGET_CEILING = 4,  // the target is as high as its input allows: 25, or load + 6
	PREVIEW_TARGET_FLOOR = 8,    // the target is as low as its input allows: 0, or load - 10
	PREVIEW_PROGRESS_CAP = 16,   // progress is at its 50 cap
	PREVIEW_PROGRESS_FLOOR = 32, // progress is at its floor
} PreviewFlag;

typedef struct PreviewRow {
	uint8_t unit;
	uint8_t category;
	int seed;      // the seed whose week rated the category, or PREVIEW_NOT_EVALUATED
	float rawLoad; // before rounding and clamping
	int load;      // 0-25, what the progress step uses
	int target;    // the rating progress moves toward
	int before;    // progress at the start
	int after;     // progress after the week
	unsigned flags;
} PreviewRow;

// The load the game uses for a raw one: rounded, then clamped to 0-25 (sub_1442E05A0). `flags`
// gets PREVIEW_LOAD_CAPPED or PREVIEW_LOAD_FLOORED.
int trainingPreview_load(float raw, unsigned *flags);

// The target rating for an input x of 0-25 (sub_143919DA0): `ceiling` (50) * (x - 5) / 20 from 5
// up, `floor` (-50, or -75) * (5 - x) / 5 below.
int trainingPreview_target(float x, int ceiling, int floor);

// PREVIEW_TARGET_* flags: whether `target` equals the target at the nearest limit of the input,
// min(load + 6, 25) or max(load - 10, 0). The input itself is not known outside the game.
unsigned trainingPreview_targetFlags(int load, int ceiling, int floor, int target);

// PREVIEW_PROGRESS_* flags for a progress value. `floor` is the target function's floor.
unsigned trainingPreview_progressFlags(int progress, int floor);

// What the viewer's table shows for `row`'s raw load (0), target (1) or progress (2): the value,
// "*" after it when it is capped or clamped, and for progress "before -> after". A category the
// game did not rate has "-" for its target and progress.
void trainingPreview_formatCell(const PreviewRow *row, unsigned value, char *out, size_t size);

// "unit,category,seed,raw_load,load,target,before,after,flags" and its header line.
extern const char trainingPreview_header[];
bool trainingPreview_formatRow(const PreviewRow *row, char *out, size_t size);
// False unless `line` is exactly a row; `row` is then complete.
bool trainingPreview_parseRow(const char *line, PreviewRow *row);
