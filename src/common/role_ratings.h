// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

// FM-Player-Rater's role ratings (its src/app/helpers/ratings.c, which explains each formula): the
// expected change in the team's goal difference per match against a player with 10 in everything.
// The formulas are copied, so a change there must be made here too.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>


enum { ROLE_RATING_COUNT = 7 };

const char *roleRatings_name(size_t role);

// Every role's rating, whether or not the player can play there. `ratings` are the 69 of
// development_format.h; `personality` the 8 traits from Adaptability, 1-20.
void roleRatings_score(
	const uint8_t *ratings,
	const uint8_t *personality,
	float out[ROLE_RATING_COUNT]
);

// Whether the player has 15 or more familiarity in one of the role's positions. `positions` are the
// first 15 ratings, or their averages.
bool roleRatings_playable(size_t role, const double *positions);
