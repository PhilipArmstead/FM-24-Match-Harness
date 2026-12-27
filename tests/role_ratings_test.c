// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/common/role_ratings.h"
#include "test.h"
#include "tests.h"

#include <math.h>
#include <string.h>


// The expected values are FM-Player-Rater's own for the same players.
TEST(role_ratings_match_the_rater) {
	uint8_t ratings[69];
	uint8_t personality[8];
	float scores[ROLE_RATING_COUNT];
	memset(ratings, 50, sizeof ratings);
	memset(personality, 10, sizeof personality);
	roleRatings_score(ratings, personality, scores);
	for (size_t role = 0; role < ROLE_RATING_COUNT; ++role) {
		ASSERT_BOOL_EQ(fabsf(scores[role]) < 1e-6f, true); // 10 in everything
	}
	for (int i = 0; i < 69; ++i) {
		ratings[i] = (uint8_t)(1 + i * 37 % 100);
	}
	for (int i = 0; i < 8; ++i) {
		personality[i] = (uint8_t)(1 + i * 7 % 20);
	}
	static const float expected[ROLE_RATING_COUNT] = {
		-0.045646f, 0.017948f, 0.092936f, -0.013656f, -0.020504f, 0.077817f, 0.095452f};
	roleRatings_score(ratings, personality, scores);
	for (size_t role = 0; role < ROLE_RATING_COUNT; ++role) {
		ASSERT_BOOL_EQ(fabsf(scores[role] - expected[role]) < 1e-5f, true);
	}
}

TEST(roles_need_15_in_a_position) {
	for (size_t role = 0; role < ROLE_RATING_COUNT; ++role) {
		int playable = 0;
		for (size_t position = 0; position < 15; ++position) {
			double positions[15] = {0};
			positions[position] = 14.999;
			ASSERT_BOOL_EQ(roleRatings_playable(role, positions), false);
			positions[position] = 15;
			playable += roleRatings_playable(role, positions);
		}
		const char *name = roleRatings_name(role);
		bool wide = strcmp(name, "full_back") == 0 || strcmp(name, "inside_forward") == 0;
		ASSERT_INT_EQ(playable, wide ? 2 : 1);
	}
}

void registerRoleRatingsTests(void) {
	test_run("role ratings match the rater's", test_role_ratings_match_the_rater);
	test_run("roles need 15 in one of their positions", test_roles_need_15_in_a_position);
}
