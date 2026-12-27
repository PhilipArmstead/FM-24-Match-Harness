// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "training_preview.h"

#include <stdio.h>
#include <stdlib.h>


enum {
	TARGET_WINDOW_UP = 6, // the input stays within [load - 10, load + 6]
	TARGET_WINDOW_DOWN = 10,
};

// The input's distance from 5 to 25 and from 5 to 0 (flt_145B04A88), and where the target is 0.
static const float RISE_SPAN = 20.0F;
static const float FALL_SPAN = 5.0F;
static const float NEUTRAL = 5.0F;

const char trainingPreview_header[] = "unit,category,seed,raw_load,load,target,before,after,flags";

int trainingPreview_load(float raw, unsigned *flags) {
	int rounded = (int)(raw + 0.5F);
	*flags = (rounded > PREVIEW_LOAD_MAX ? PREVIEW_LOAD_CAPPED : 0) |
					 (rounded < 0 ? PREVIEW_LOAD_FLOORED : 0);
	return rounded < 0 ? 0 : rounded > PREVIEW_LOAD_MAX ? PREVIEW_LOAD_MAX : rounded;
}

int trainingPreview_target(float x, int ceiling, int floor) {
	return x >= NEUTRAL ? (int)((float)ceiling * (x - NEUTRAL) / RISE_SPAN)
											: (int)((float)floor * (NEUTRAL - x) / FALL_SPAN);
}

unsigned trainingPreview_targetFlags(int load, int ceiling, int floor, int target) {
	int high =
		load + TARGET_WINDOW_UP < PREVIEW_LOAD_MAX ? load + TARGET_WINDOW_UP : PREVIEW_LOAD_MAX;
	int low = load - TARGET_WINDOW_DOWN > 0 ? load - TARGET_WINDOW_DOWN : 0;
	return (target == trainingPreview_target((float)high, ceiling, floor) ? PREVIEW_TARGET_CEILING
																																				: 0) |
				 (target == trainingPreview_target((float)low, ceiling, floor) ? PREVIEW_TARGET_FLOOR : 0);
}

unsigned trainingPreview_progressFlags(int progress, int floor) {
	return (progress >= PREVIEW_PROGRESS_MAX ? PREVIEW_PROGRESS_CAP : 0) |
				 (progress <= floor ? PREVIEW_PROGRESS_FLOOR : 0);
}

void trainingPreview_formatCell(const PreviewRow *row, unsigned value, char *out, size_t size) {
	bool rated = row->seed != PREVIEW_NOT_EVALUATED;
	if (value == 0) {
		bool marked = row->flags & (PREVIEW_LOAD_CAPPED | PREVIEW_LOAD_FLOORED);
		(void)snprintf(out, size, "%.2f%s", (double)row->rawLoad, marked ? "*" : "");
	} else if (!rated) {
		(void)snprintf(out, size, "-");
	} else if (value == 1) {
		bool marked = row->flags & (PREVIEW_TARGET_CEILING | PREVIEW_TARGET_FLOOR);
		(void)snprintf(out, size, "%d%s", row->target, marked ? "*" : "");
	} else {
		bool marked = row->flags & (PREVIEW_PROGRESS_CAP | PREVIEW_PROGRESS_FLOOR);
		(void)snprintf(out, size, "%d -> %d%s", row->before, row->after, marked ? "*" : "");
	}
}

bool trainingPreview_formatRow(const PreviewRow *row, char *out, size_t size) {
	int length = snprintf(
		out,
		size,
		"%u,%u,%d,%.2f,%d,%d,%d,%d,%u\n",
		row->unit,
		row->category,
		row->seed,
		(double)row->rawLoad,
		row->load,
		row->target,
		row->before,
		row->after,
		row->flags
	);
	return length > 0 && (size_t)length < size;
}

// Reads the next number of `*cursor`, ended by a comma or, for the last, the line's end.
static bool nextNumber(const char **cursor, double *value, bool last) {
	char *end = NULL;
	*value = strtod(*cursor, &end);
	bool ended = last ? *end == 0 || *end == '\n' || *end == '\r' : *end == ',';
	if (end == *cursor || !ended) {
		return false;
	}
	*cursor = end + (last ? 0 : 1);
	return true;
}

bool trainingPreview_parseRow(const char *line, PreviewRow *row) {
	enum { FIELDS = 9 };
	double values[FIELDS];
	const char *cursor = line;
	for (size_t i = 0; i < FIELDS; ++i) {
		if (!nextNumber(&cursor, &values[i], i == FIELDS - 1)) {
			return false;
		}
	}
	if (values[0] < 0 || values[0] >= (double)PREVIEW_UNITS || values[1] < 0 ||
			values[1] >= (double)PREVIEW_CATEGORIES || values[8] < 0) {
		return false;
	}
	*row = (PreviewRow){.unit = (uint8_t)values[0],
		.category = (uint8_t)values[1],
		.seed = (int)values[2],
		.rawLoad = (float)values[3],
		.load = (int)values[4],
		.target = (int)values[5],
		.before = (int)values[6],
		.after = (int)values[7],
		.flags = (unsigned)values[8]};
	return true;
}
