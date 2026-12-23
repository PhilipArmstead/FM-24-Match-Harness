// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

// run --shootout: plays a match, forces a penalty shootout at full time and keeps it going, with
// one taker per side or all of them in turn, so that each side takes a chosen number of kicks. How
// the game runs a shootout is in the knowledge base ("FM24 Penalties — Experiment Design").
#pragma once

#include "protocol.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>


typedef struct ShootoutKick {
	uint8_t side;   // the taker's: 0 home, 1 away
	uint8_t number; // 1 for the side's first
	bool scored;
	int8_t lead;        // in a match: goals the taker's side is ahead by, before the kick
	bool saved;         // not scored, and the keeper was the last to touch the ball
	uint32_t taker;     // person unique IDs
	uint32_t keeper;    //
	int32_t importance; // the match's importance to the taker (1-20), which the nerve check uses
	uint32_t clock;     // match ticks when the kick was settled (in a match: taken)
	float diveDelay;    // part of a tick (0-1) the keeper waits before his dive
} ShootoutKick;

typedef struct Shootout {
	size_t count;
	ShootoutKick kicks[2 * HARNESS_MAX_SHOOTOUT_KICKS]; // in the order taken
} Shootout;

// Prepares the match and plays it to the end, recording `kicksPerSide` kicks a side; fewer if the
// match reaches the game's last tick (48,001) first. The match's score is made level near full
// time, so it means nothing afterwards. Returns false if the game's own record of the kicks
// disagrees with `out`. With `rotateTakers` everyone on the pitch, goalkeeper included, takes turns
// in the game's order; otherwise the first of that order takes them all.
// With `diveAtOnce` the keeper's dive never inherits his previous action's delay, as on the first
// penalty he faces after open play; the game leaves the delay of the last one in place.
bool shootout_play(
	uint8_t *match,
	unsigned kicksPerSide,
	bool rotateTakers,
	bool diveAtOnce,
	Shootout *out
);

// Plays the match, awarding each side in turn a penalty whenever the ball has been in play for half
// a minute, until each side has had `kicksPerSide`; the rest of the match isn't played. A side's
// best taker takes them all. A rebound isn't a goal. Returns false if no penalty was taken. Keep
// `kicksPerSide` small: the game crashed in a run with about 40 a side (cause unknown).
bool shootout_playInMatch(uint8_t *match, unsigned kicksPerSide, bool diveAtOnce, Shootout *out);

// "<run output without .csv>-kicks.csv", one row per kick; NULL if it cannot be written.
FILE *shootout_openRows(const wchar_t *runOutput);
bool shootout_writeRows(FILE *file, const Shootout *shootout, uint32_t seed);
