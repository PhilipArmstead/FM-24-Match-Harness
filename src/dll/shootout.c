// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "shootout.h"

#include "game.h"
#include "log.h"
#include "match_stats.h"
#include "memory.h"
#include "protocol.h"

#include <string.h>
#include <xmmintrin.h>


enum {
	RUN_ONE_TICK = 0,
	RUN_ON = 1,
	NO_LIMIT = -1,
	BEFORE_FULL_TIME = 21000, // ticks: 90 minutes are 21,600, before any added time
	REMAINING = 5,            // kicks left, as at the start of a shootout
	// GAME_MATCH
	MATCH_RULES = 1802,           // u16
	RULES_PENALTIES = 0x2,        // penalties if level at full time, no extra time
	MATCH_TAKER = 53808,          // MATCH_PLAYER *: who takes, or has just taken, the kick
	MATCH_KEEPERS = 53720,        // MATCH_PLAYER *[2]: home, away
	MATCH_KICK_PENDING = 57826,   // u8: 1 until the next kick is set up
	MATCH_SHOOTOUT_STATE = 57880, // u8: 1 set up, 2 kicks, 3 and 4 over
	STATE_KICKS = 2,
	MATCH_LAST_TOUCH = 58248, // MATCH_PLAYER *
	FLAG_FINISHED = 0x4,
	FLAG_SHOOTOUT = 0x10000,
	// MATCH_TEAM
	TEAM_SHOOTOUT_GOALS = 589,
	TEAM_KICKS_REMAINING = 590,
	TEAM_KICKS_TAKEN = 591,
	TEAM_KICKS_SCORED = 592, // u64: a bit per kick, the first 64 only
	TEAM_TAKERS = 1224,      // MATCH_PLAYER *[]
	TEAM_TAKER_COUNT = 1312, // u32
	TEAM_NEXT_TAKER = 1316,  // u32
	TEAM_TALLY = 1368,       // object whose u8 at TALLY_GOALS makes kicks harder from 11 on
	TALLY_GOALS = 339,
	// MATCH_PLAYER
	KICKER_UNIQUE_ID = 80,
	PLAYER_SIDE = 494,          // u8: 0 home, 1 away
	PLAYER_ACTION_DELAY = 3644, // float: part of a tick before the current action starts
	PLAYER_IMPORTANCE = 5412,   // i32
	// In-match penalties
	FLAG_STOPPED = 0x300,       // MATCH_FLAGS: play is stopped, or about to be
	MATCH_PITCH = 52840,        // object
	PITCH_HALF_LENGTH = 652,    // float, metres
	MATCH_NEGATIVE_END = 52768, // MATCH_TEAM *: the one whose own goal is at negative y
	MATCH_INCIDENT = 52848,     // object
	INCIDENT_FOULER = 496,      // MATCH_PLAYER *
	INCIDENT_FOULED = 504,      // MATCH_PLAYER *
	INCIDENT_TYPE = 516,        // i32
	INCIDENT_PLACE = 528,       // float[3]
	INCIDENT_CARD = 552,        // u8
	INCIDENT_REVIEW = 750,      // u16: VAR flags, 0 when there is no review
	MATCH_WHISTLE_AT = 2668,    // i32: the tick at which the incident's free kick is awarded
	TYPE_FOUL = 117,
	MATCH_OUTSIDE_RUN = 57822, // u8: 0 while GAME_MATCH__Run plays, 1 between its calls
	MATCH_PENALTY = 58301,     // u8: a penalty has been awarded
	TEAM_LINE_UP = 376,        // MATCH_PLAYER *[]
	TEAM_LINE_UP_COUNT = 961,
	PLAYER_STATE = 2736, // u8
	STATE_ON_PITCH = 1,
	PLAYER_STATISTICS = 5856, // object
	PENALTIES_TAKEN = 129,    // u8 in PLAYER_STATISTICS
	PENALTIES_SCORED = 130,   // u8
	PLAY_BETWEEN = 120,       // ticks from a settled penalty to the next, at least
	SETTLED_AFTER = 20,       // ticks: a miss is final
	GIVEN_UP_AFTER = 800,     // ticks: the penalty was never taken
};

static const float insideArea = 10; // metres from the goal line
static const size_t openPlayFlags[] =
	{58295, 58297, 58299, 58300, MATCH_PENALTY, 58303}; // restarts

static uint8_t *pointerAt(const uint8_t *object, size_t offset);
static bool step(uint8_t *match);
static void levelScore(uint8_t *const teams[2]);
static void startTakers(uint8_t *team, bool rotate);
static void resetScore(uint8_t *team);
static bool takeKick(const uint8_t *match, uint8_t *const teams[2], unsigned side, Shootout *out);
static void clearDiveDelay(const uint8_t *match, unsigned side);
static bool inOpenPlay(const uint8_t *match);
static bool incidentPending(const uint8_t *match);
static uint8_t *outfielder(const uint8_t *match, const uint8_t *team);
static bool awardPenalty(uint8_t *match, uint8_t *const teams[2], unsigned side);
static void clearPenaltyCounts(const uint8_t *team);
static const uint8_t *penaltyTaker(const uint8_t *team);
static bool settlePenalty(const uint8_t *match, const uint8_t *taker, ShootoutKick *kick);
static void playPenalties(
	uint8_t *match,
	uint8_t *const teams[2],
	unsigned perSide,
	bool diveAtOnce,
	Shootout *out
);
static bool playKicks(
	uint8_t *match,
	uint8_t *const teams[2],
	unsigned perSide,
	bool rotate,
	bool diveAtOnce,
	Shootout *out
);

bool shootout_play(
	uint8_t *match,
	unsigned kicksPerSide,
	bool rotateTakers,
	bool diveAtOnce,
	Shootout *out
) {
	out->count = 0;
	uint8_t *const teams[2] = {pointerAt(match, MATCH_TEAM_HOME), pointerAt(match, MATCH_TEAM_AWAY)};
	const uint16_t rules = RULES_PENALTIES;
	memcpy(match + MATCH_RULES, &rules, sizeof rules);
	MatchRunFn run = (MatchRunFn)game_function(RVA_GAME_MATCH_RUN);
	unsigned csr = _mm_getcsr();
	((MatchPrepareFn)game_function(RVA_GAME_MATCH_PREPARE))(match, 0);
	(void)run(match, RUN_ON, BEFORE_FULL_TIME);
	bool ok = playKicks(match, teams, kicksPerSide, rotateTakers, diveAtOnce, out);
	(void)run(match, RUN_ON, NO_LIMIT);
	_mm_setcsr(csr); // as match_play: Run changes the rounding mode
	return ok;
}

bool shootout_playInMatch(uint8_t *match, unsigned kicksPerSide, bool diveAtOnce, Shootout *out) {
	out->count = 0;
	uint8_t *const teams[2] = {pointerAt(match, MATCH_TEAM_HOME), pointerAt(match, MATCH_TEAM_AWAY)};
	unsigned csr = _mm_getcsr();
	((MatchPrepareFn)game_function(RVA_GAME_MATCH_PREPARE))(match, 0);
	playPenalties(match, teams, kicksPerSide, diveAtOnce, out);
	_mm_setcsr(csr);
	return out->count > 0;
}

FILE *shootout_openRows(const wchar_t *runOutput) {
	wchar_t path[HARNESS_PATH_LENGTH];
	if (!matchStats_siblingPath(runOutput, L"-kicks.csv", path, HARNESS_PATH_LENGTH)) {
		return NULL;
	}
	FILE *file = _wfopen(path, L"wb");
	if (file && fprintf(
								file,
								"seed,side,kick,scored,saved,taker_uid,keeper_uid,importance,clock_ticks,"
								"dive_delay,lead\n"
							) < 0) {
		(void)fclose(file);
		return NULL;
	}
	return file;
}

bool shootout_writeRows(FILE *file, const Shootout *shootout, uint32_t seed) {
	for (size_t i = 0; i < shootout->count; ++i) {
		const ShootoutKick *kick = &shootout->kicks[i];
		(void)fprintf(
			file,
			"%u,%s,%u,%d,%d,%u,%u,%d,%u,%.3f,%d\n",
			seed,
			kick->side ? "away" : "home",
			kick->number,
			kick->scored,
			kick->saved,
			kick->taker,
			kick->keeper,
			kick->importance,
			kick->clock,
			(double)kick->diveDelay,
			kick->lead
		);
	}
	return fflush(file) == 0 && !ferror(file);
}

static uint8_t *pointerAt(const uint8_t *object, size_t offset) {
	return *(uint8_t *const *)(object + offset);
}

// Plays one tick; false once the match is over.
static bool step(uint8_t *match) {
	return ((MatchRunFn)game_function(RVA_GAME_MATCH_RUN))(match, RUN_ONE_TICK, NO_LIMIT) > 0 &&
				 !(memory_loadU32(match + MATCH_FLAGS) & FLAG_FINISHED);
}

static bool playKicks(
	uint8_t *match,
	uint8_t *const teams[2],
	unsigned perSide,
	bool rotate,
	bool diveAtOnce,
	Shootout *out
) {
	while (!(memory_loadU32(match + MATCH_FLAGS) & FLAG_SHOOTOUT)) {
		levelScore(teams); // every tick, as either side can still score
		if (!step(match)) {
			log_message("shootout: the match ended without one");
			return false;
		}
	}
	while (match[MATCH_SHOOTOUT_STATE] != STATE_KICKS) {
		if (!step(match)) {
			log_message("shootout: it never reached the kicks");
			return false;
		}
	}
	// The list of takers has just been made, and the first is chosen on a later tick.
	for (unsigned side = 0; side < 2; ++side) {
		startTakers(teams[side], rotate);
		resetScore(teams[side]);
	}
	unsigned taken[2] = {teams[0][TEAM_KICKS_TAKEN], teams[1][TEAM_KICKS_TAKEN]};
	bool ready = false; // the next kick is set up
	while (out->count < (size_t)2 * perSide && step(match)) {
		if (!ready && !match[MATCH_KICK_PENDING] && pointerAt(match, MATCH_TAKER)) {
			ready = true;
			if (diveAtOnce) {
				clearDiveDelay(match, pointerAt(match, MATCH_TAKER)[PLAYER_SIDE]);
			}
		}
		for (unsigned side = 0; side < 2; ++side) {
			if (teams[side][TEAM_KICKS_TAKEN] == taken[side]) {
				continue;
			}
			taken[side] = teams[side][TEAM_KICKS_TAKEN];
			ready = false;
			if (!takeKick(match, teams, side, out)) {
				log_message("shootout: kick %zu differs from the game's record", out->count);
				return false;
			}
			// Every kick starts from the same score, and neither side can win.
			resetScore(teams[0]);
			resetScore(teams[1]);
		}
	}
	return true;
}

static void levelScore(uint8_t *const teams[2]) {
	uint8_t home = teams[0][MATCH_TEAM_GOALS];
	uint8_t away = teams[1][MATCH_TEAM_GOALS];
	uint8_t goals = home > away ? home : away;
	teams[0][MATCH_TEAM_GOALS] = goals;
	teams[1][MATCH_TEAM_GOALS] = goals;
}

// Unless the whole list takes turns, its first (the side's best taker) takes every kick.
static void startTakers(uint8_t *team, bool rotate) {
	const uint32_t count = 1;
	const uint32_t next = 0;
	if (!rotate) {
		memcpy(team + TEAM_TAKER_COUNT, &count, sizeof count);
	}
	memcpy(team + TEAM_NEXT_TAKER, &next, sizeof next);
}

// The game sets every other field of a penalty dive, but not when in the tick it starts.
static void clearDiveDelay(const uint8_t *match, unsigned side) {
	uint8_t *keeper = pointerAt(match, MATCH_KEEPERS + sizeof(void *) * (1 - side));
	memset(keeper + PLAYER_ACTION_DELAY, 0, sizeof(float));
}

static void resetScore(uint8_t *team) {
	team[TEAM_SHOOTOUT_GOALS] = 0;
	team[TEAM_KICKS_REMAINING] = REMAINING;
	pointerAt(team, TEAM_TALLY)[TALLY_GOALS] = 0;
}

// Records the kick `side` has just taken; false if it isn't what the game recorded.
static bool takeKick(const uint8_t *match, uint8_t *const teams[2], unsigned side, Shootout *out) {
	const uint8_t *team = teams[side];
	const uint8_t *taker = pointerAt(match, MATCH_TAKER);
	const uint8_t *keeper = pointerAt(match, MATCH_KEEPERS + sizeof(void *) * (1 - side));
	unsigned number = team[TEAM_KICKS_TAKEN];
	bool scored = team[TEAM_SHOOTOUT_GOALS] != 0;
	out->kicks[out->count++] = (ShootoutKick){
		.side = (uint8_t)side,
		.number = (uint8_t)number,
		.scored = scored,
		.saved = !scored && pointerAt(match, MATCH_LAST_TOUCH) == keeper,
		.taker = memory_loadU32(taker + KICKER_UNIQUE_ID),
		.keeper = memory_loadU32(keeper + KICKER_UNIQUE_ID),
		.importance = (int32_t)memory_loadU32(taker + PLAYER_IMPORTANCE),
		.clock = memory_loadU32(match + MATCH_CLOCK),
	};
	memcpy(&out->kicks[out->count - 1].diveDelay, keeper + PLAYER_ACTION_DELAY, sizeof(float));
	uint32_t takers = memory_loadU32(team + TEAM_TAKER_COUNT);
	if (!takers || taker != pointerAt(team, TEAM_TAKERS + sizeof(void *) * ((number - 1) % takers))) {
		return false;
	}
	return number > 64 ||
				 ((memory_loadU64(team + TEAM_KICKS_SCORED) >> (number - 1)) & 1) == (uint64_t)scored;
}

// As the game's own scripted set pieces test it (sub_14451E740).
static bool inOpenPlay(const uint8_t *match) {
	if (memory_loadU32(match + MATCH_FLAGS) & (FLAG_FINISHED | FLAG_STOPPED | FLAG_SHOOTOUT)) {
		return false;
	}
	for (size_t i = 0; i < sizeof openPlayFlags / sizeof openPlayFlags[0]; ++i) {
		if (match[openPlayFlags[i]]) {
			return false;
		}
	}
	return true;
}

// The game still has to deal with a foul or an offside of its own. Overwriting it crashes the game:
// at MATCH_WHISTLE_AT it awards the free kick without checking that there is a fouler.
static bool incidentPending(const uint8_t *match) {
	const uint8_t *incident = pointerAt(match, MATCH_INCIDENT);
	return memory_loadU32(match + MATCH_WHISTLE_AT) + 1 > memory_loadU32(match + MATCH_CLOCK) ||
				 pointerAt(incident, INCIDENT_FOULER) || incident[INCIDENT_REVIEW] ||
				 incident[INCIDENT_REVIEW + 1];
}

static uint8_t *outfielder(const uint8_t *match, const uint8_t *team) {
	for (size_t i = 0; i < team[TEAM_LINE_UP_COUNT]; ++i) {
		uint8_t *player = pointerAt(team, TEAM_LINE_UP + i * sizeof(void *));
		if (player && player[PLAYER_STATE] == STATE_ON_PITCH &&
				player != pointerAt(match, MATCH_KEEPERS) &&
				player != pointerAt(match, MATCH_KEEPERS + sizeof(void *))) {
			return player;
		}
	}
	return NULL;
}

// Gives `side` a penalty for an ordinary foul without a card, through the game's own free kick
// code.
static bool awardPenalty(uint8_t *match, uint8_t *const teams[2], unsigned side) {
	const uint8_t *fouler = outfielder(match, teams[1 - side]);
	const uint8_t *fouled = outfielder(match, teams[side]);
	if (!fouler || !fouled) {
		return false;
	}
	float end = 0;
	memcpy(&end, pointerAt(match, MATCH_PITCH) + PITCH_HALF_LENGTH, sizeof end);
	end -= insideArea;
	const float place[3] = {
		0, pointerAt(match, MATCH_NEGATIVE_END) == teams[1 - side] ? -end : end, 0};
	const int32_t type = TYPE_FOUL;
	uint8_t *incident = pointerAt(match, MATCH_INCIDENT);
	memcpy(incident + INCIDENT_FOULER, &fouler, sizeof(void *));
	memcpy(incident + INCIDENT_FOULED, &fouled, sizeof(void *));
	memcpy(incident + INCIDENT_TYPE, &type, sizeof type);
	memcpy(incident + INCIDENT_PLACE, place, sizeof place);
	incident[INCIDENT_CARD] = 0;
	// The game shows a message box if this code runs outside its match loop.
	match[MATCH_OUTSIDE_RUN] = 0;
	((MatchAwardFn)game_function(RVA_AWARD_FREE_KICK))(match, 0);
	match[MATCH_OUTSIDE_RUN] = 1;
	return match[MATCH_PENALTY] != 0;
}

// Also makes the game forget a player's earlier misses, which count against him as a taker.
static void clearPenaltyCounts(const uint8_t *team) {
	for (size_t i = 0; i < team[TEAM_LINE_UP_COUNT]; ++i) {
		uint8_t *statistics =
			pointerAt(pointerAt(team, TEAM_LINE_UP + i * sizeof(void *)), PLAYER_STATISTICS);
		statistics[PENALTIES_TAKEN] = 0;
		statistics[PENALTIES_SCORED] = 0;
	}
}

// Who has taken a penalty since clearPenaltyCounts; NULL if nobody.
static const uint8_t *penaltyTaker(const uint8_t *team) {
	for (size_t i = 0; i < team[TEAM_LINE_UP_COUNT]; ++i) {
		const uint8_t *player = pointerAt(team, TEAM_LINE_UP + i * sizeof(void *));
		if (pointerAt(player, PLAYER_STATISTICS)[PENALTIES_TAKEN]) {
			return player;
		}
	}
	return NULL;
}

// Watches a penalty already struck; true once its outcome, in `kick`, is final.
static bool settlePenalty(const uint8_t *match, const uint8_t *taker, ShootoutKick *kick) {
	if (pointerAt(taker, PLAYER_STATISTICS)[PENALTIES_SCORED]) {
		kick->scored = true;
		kick->saved = false;
		return true;
	}
	unsigned opponents = 1U - kick->side;
	if (pointerAt(match, MATCH_LAST_TOUCH) ==
			pointerAt(match, MATCH_KEEPERS + sizeof(void *) * opponents)) {
		kick->saved = true;
	}
	return memory_loadU32(match + MATCH_CLOCK) >= kick->clock + SETTLED_AFTER;
}

// Awards penalties in turn whenever the ball has been in play for a while.
static void playPenalties(
	uint8_t *match,
	uint8_t *const teams[2],
	unsigned perSide,
	bool diveAtOnce,
	Shootout *out
) {
	const uint8_t *taker = NULL;
	bool awarded = false;
	uint32_t awardedAt = 0;
	uint32_t next = PLAY_BETWEEN;
	while (out->count < (size_t)2 * perSide && step(match)) {
		uint32_t clock = memory_loadU32(match + MATCH_CLOCK);
		unsigned side = out->count % 2;
		ShootoutKick *kick = &out->kicks[out->count];
		if (!awarded) {
			if (clock >= next && inOpenPlay(match) && !incidentPending(match)) {
				clearPenaltyCounts(teams[side]);
				awarded = awardPenalty(match, teams, side);
				awardedAt = clock;
				next = clock + PLAY_BETWEEN;
			}
			continue;
		}
		if (taker) {
			if (settlePenalty(match, taker, kick)) {
				++out->count;
				taker = NULL;
				awarded = false;
				next = clock + PLAY_BETWEEN;
			}
			continue;
		}
		if (diveAtOnce) {
			clearDiveDelay(match, side);
		}
		taker = penaltyTaker(teams[side]);
		if (taker) {
			const uint8_t *keeper = pointerAt(match, MATCH_KEEPERS + sizeof(void *) * (1 - side));
			*kick = (ShootoutKick){
				.side = (uint8_t)side,
				.number = (uint8_t)(out->count / 2 + 1),
				.taker = memory_loadU32(taker + KICKER_UNIQUE_ID),
				.keeper = memory_loadU32(keeper + KICKER_UNIQUE_ID),
				.importance = (int32_t)memory_loadU32(taker + PLAYER_IMPORTANCE),
				.lead = (int8_t)(teams[side][MATCH_TEAM_GOALS] - teams[1 - side][MATCH_TEAM_GOALS]),
				.clock = clock,
			};
			memcpy(&kick->diveDelay, keeper + PLAYER_ACTION_DELAY, sizeof kick->diveDelay);
		} else if (clock > awardedAt + GIVEN_UP_AFTER) {
			awarded = false;
		}
	}
}
