// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/common/training_preview.h"
#include "test.h"
#include "tests.h"

#include <string.h>


TEST(preview_load_rounds_and_clamps) {
	unsigned flags = 99;
	ASSERT_INT_EQ(trainingPreview_load(12.4F, &flags), 12);
	ASSERT_INT_EQ((int)flags, 0);
	ASSERT_INT_EQ(trainingPreview_load(12.5F, &flags), 13);
	ASSERT_INT_EQ(trainingPreview_load(31.0F, &flags), 25);
	ASSERT_INT_EQ((int)flags, PREVIEW_LOAD_CAPPED);
	ASSERT_INT_EQ(trainingPreview_load(-3.0F, &flags), 0);
	ASSERT_INT_EQ((int)flags, PREVIEW_LOAD_FLOORED);
	ASSERT_INT_EQ(trainingPreview_load(25.4F, &flags), 25); // rounds to the cap without exceeding it
	ASSERT_INT_EQ((int)flags, 0);
}

TEST(preview_target_follows_the_games_curve) {
	ASSERT_INT_EQ(trainingPreview_target(25.0F, 50, -50), 50);
	ASSERT_INT_EQ(trainingPreview_target(5.0F, 50, -50), 0);
	ASSERT_INT_EQ(trainingPreview_target(15.0F, 50, -50), 25);
	ASSERT_INT_EQ(trainingPreview_target(0.0F, 50, -50), -50);
	ASSERT_INT_EQ(trainingPreview_target(0.0F, 50, -75), -75);
	ASSERT_INT_EQ(trainingPreview_target(2.5F, 50, -50), -25);
}

TEST(preview_flags_mark_the_limits) {
	// Load 25: the input can reach 25 (target 50), and not go below 15 (target 25).
	ASSERT_INT_EQ((int)trainingPreview_targetFlags(25, 50, -50, 50), PREVIEW_TARGET_CEILING);
	ASSERT_INT_EQ((int)trainingPreview_targetFlags(25, 50, -50, 25), PREVIEW_TARGET_FLOOR);
	ASSERT_INT_EQ((int)trainingPreview_targetFlags(25, 50, -50, 37), 0);
	// Load 0: the input stays within 0..6, so a target of -50 is the floor of its range.
	ASSERT_INT_EQ((int)trainingPreview_targetFlags(0, 50, -50, -50), PREVIEW_TARGET_FLOOR);
	ASSERT_INT_EQ((int)trainingPreview_progressFlags(50, -50), PREVIEW_PROGRESS_CAP);
	ASSERT_INT_EQ((int)trainingPreview_progressFlags(-50, -50), PREVIEW_PROGRESS_FLOOR);
	ASSERT_INT_EQ((int)trainingPreview_progressFlags(-100, -50), PREVIEW_PROGRESS_FLOOR);
	ASSERT_INT_EQ((int)trainingPreview_progressFlags(12, -50), 0);
}

TEST(preview_rows_round_trip) {
	PreviewRow row = {.unit = 2,
		.category = 7,
		.seed = 3,
		.rawLoad = 26.5F,
		.load = 25,
		.target = 50,
		.before = -12,
		.after = 31,
		.flags = PREVIEW_LOAD_CAPPED | PREVIEW_TARGET_CEILING};
	char line[96];
	ASSERT_BOOL_EQ(trainingPreview_formatRow(&row, line, sizeof line), true);
	PreviewRow parsed = {0};
	ASSERT_BOOL_EQ(trainingPreview_parseRow(line, &parsed), true);
	ASSERT_INT_EQ(parsed.unit, 2);
	ASSERT_INT_EQ(parsed.category, 7);
	ASSERT_INT_EQ(parsed.seed, 3);
	ASSERT_INT_EQ(parsed.load, 25);
	ASSERT_INT_EQ(parsed.target, 50);
	ASSERT_INT_EQ(parsed.before, -12);
	ASSERT_INT_EQ(parsed.after, 31);
	ASSERT_INT_EQ((int)parsed.flags, PREVIEW_LOAD_CAPPED | PREVIEW_TARGET_CEILING);
	ASSERT_BOOL_EQ(trainingPreview_formatRow(&row, line, 8), false);
	ASSERT_BOOL_EQ(trainingPreview_parseRow("3,0,1,0.00,0,0,0,0,0", &parsed), false); // unit 3
	ASSERT_BOOL_EQ(trainingPreview_parseRow("0,11,1,0.00,0,0,0,0,0", &parsed), false); // category 11
	ASSERT_BOOL_EQ(trainingPreview_parseRow("0,0,1,0.00,0,0,0,0,0,9", &parsed), false); // extra
	ASSERT_BOOL_EQ(trainingPreview_parseRow(trainingPreview_header, &parsed), false);
}

TEST(preview_cells_mark_capped_values) {
	PreviewRow row = {.seed = 2,
		.rawLoad = 26.75F,
		.load = 25,
		.target = 50,
		.before = -12,
		.after = 31,
		.flags = PREVIEW_LOAD_CAPPED | PREVIEW_PROGRESS_CAP};
	char cell[32];
	trainingPreview_formatCell(&row, 0, cell, sizeof cell);
	ASSERT_BOOL_EQ(strcmp(cell, "26.75*") == 0, true);
	trainingPreview_formatCell(&row, 1, cell, sizeof cell);
	ASSERT_BOOL_EQ(strcmp(cell, "50") == 0, true); // not flagged: only the load and progress are
	trainingPreview_formatCell(&row, 2, cell, sizeof cell);
	ASSERT_BOOL_EQ(strcmp(cell, "-12 -> 31*") == 0, true);
	row.seed = PREVIEW_NOT_EVALUATED;
	trainingPreview_formatCell(&row, 1, cell, sizeof cell);
	ASSERT_BOOL_EQ(strcmp(cell, "-") == 0, true);
	trainingPreview_formatCell(&row, 2, cell, sizeof cell);
	ASSERT_BOOL_EQ(strcmp(cell, "-") == 0, true);
	trainingPreview_formatCell(&row, 0, cell, sizeof cell);
	// The load is known whether or not it was rated.
	ASSERT_BOOL_EQ(strcmp(cell, "26.75*") == 0, true);
}

void registerTrainingPreviewTests(void) {
	test_run("preview cells mark capped values", test_preview_cells_mark_capped_values);
	test_run("preview load rounds and clamps to 0-25", test_preview_load_rounds_and_clamps);
	test_run("preview target follows the game's curve", test_preview_target_follows_the_games_curve);
	test_run("preview flags mark caps and floors", test_preview_flags_mark_the_limits);
	test_run("preview rows round-trip through the CSV", test_preview_rows_round_trip);
}
