// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "seed_build.h"

#include "game.h"
#include "log.h"
#include "match.h"
#include "memory.h"
#include "sites.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


// Every path of a serialisation split into its RVAs (outermost first), so that records' call
// chains can be compared level by level.
typedef struct Chains {
	uint32_t *rvas;
	size_t *starts;  // per path: where its RVAs begin in `rvas`
	size_t *lengths; // per path: how many there are
	size_t deepest;
} Chains;

typedef struct Side {
	const Serialised *serialised;
	Chains chains;
} Side;

// A pointer in the game's data replaced for a build with another team.
typedef struct Swap {
	uint8_t *slot;
	uint8_t *original;
	const uint8_t *replacement;
} Swap;

enum { MAX_SWAPS = 16 };

// Pairs records of the input with records of a build (see align()).
typedef struct Alignment {
	Side input;
	Side built;
	size_t *source; // per built record: the input record it pairs with, or SIZE_MAX
} Alignment;

static bool addSwap(
	Swap *swaps,
	size_t *count,
	uint8_t *slot,
	const uint8_t *expected,
	const uint8_t *replacement
);
static bool swapFixture(
	Swap *swaps,
	size_t *count,
	uint8_t *fixture,
	uint8_t *const original[2],
	const uint8_t *const selected[2]
);
static bool swapAttendedCopies(
	Swap *swaps,
	size_t *count,
	const uint8_t *fixture,
	uint8_t *const original[2],
	const uint8_t *const selected[2]
);
static bool swapOpponents(
	Swap *swaps,
	size_t *count,
	uint8_t *const original[2],
	const uint8_t *const selected[2]
);
static bool swapTeams(const SeedBuilder *builder, Swap *swaps, size_t *count);
static void restoreSwaps(const Swap *swaps, size_t count);
static unsigned planBuild(const SeedBuilder *builder, SeedBuilder *build);
static bool findPart(const Side *side, uint32_t part, size_t range[2]);
static uint32_t movedPath(Serialised *serialised, uint32_t path, uint32_t part);
static bool copyRecords(
	Serialised *to,
	Serialised *from,
	size_t start,
	size_t end,
	uint32_t *paths,
	const uint32_t parts[2]
);
static bool mirrorSide(Serialised *built, unsigned from);
static bool findTeamReference(const Side *side, uint32_t reference, size_t range[2]);
static bool copyForeignRecords(
	Serialised *to,
	const Serialised *from,
	size_t start,
	size_t end,
	Serialised *table,
	uint32_t *map
);
static bool
buildSerialised(const SeedBuilder *builder, uint32_t seed, Serialised *out, bool traced);
static bool roundTrip(const ByteBuffer *bytes, Serialised *out);
static bool sameLayout(const Serialised *a, const Serialised *b);
static bool sameRecord(const Serialised *a, const Serialised *b, size_t i);
static bool appendRecord(ByteBuffer *out, const Serialised *from, size_t i);
static bool parseChains(const Serialised *serialised, Chains *chains);
static void freeChains(Chains *chains);
static uint32_t chainKey(const Side *side, size_t record, size_t depth);
static bool sameSites(const Alignment *a, size_t i0, size_t i1, size_t j0, size_t j1);
static size_t runEnd(const Side *side, size_t from, size_t to, size_t depth, uint32_t key);
static bool sameRuns(const Alignment *a, size_t i0, size_t i1, size_t j0, size_t j1, size_t depth);
static void alignEnds(const Alignment *a, size_t i0, size_t i1, size_t j0, size_t j1);
static void align(const Alignment *a, size_t i0, size_t i1, size_t j0, size_t j1, size_t depth);
static bool alignEdits(Alignment *alignment, const bool *edited, uint32_t seed);
static bool
mergeEdits(const SeedBuilder *builder, const Serialised *built, uint32_t seed, ByteBuffer *out);

bool seedBuilder_open(
	SeedBuilder *builder,
	const ByteBuffer *input,
	uint32_t inputSeed,
	const uint8_t *const teams[2],
	char *error,
	size_t errorSize
) {
	*builder = (SeedBuilder){.teams = {teams ? teams[0] : NULL, teams ? teams[1] : NULL}};
	const char *why = NULL;
	if (!fixture_findNext(&builder->next, &why)) {
		(void)snprintf(error, errorSize, "no next fixture to rebuild: %s", why);
		return false;
	}
	// Compare the input with a build of its own seed, both loaded and serialised again so that the
	// serialiser's own differences (a header flag the deserialiser sets) cancel out.
	Serialised built = {0};
	Serialised reference = {0};
	bool ok = buildSerialised(builder, inputSeed, &built, false) &&
						roundTrip(&built.bytes, &reference) && roundTrip(input, &builder->input);
	trace_free(&built);
	if (!ok) {
		(void)snprintf(error, errorSize, "building or loading the match failed; see harness.log");
	} else if (!sameLayout(&reference, &builder->input)) {
		(void)snprintf(
			error,
			errorSize,
			"the input is not the game's next fixture (%s%s) or its layout was edited",
			builder->next.description,
			builder->teams[0] || builder->teams[1] ? ", with its team overrides" : ""
		);
		ok = false;
	}
	if (ok) {
		builder->edited = calloc(builder->input.recordCount, sizeof *builder->edited);
		ok = builder->edited != NULL;
		if (!ok) {
			(void)snprintf(error, errorSize, "out of memory recording the input's edits");
		}
	}
	for (size_t i = 0; ok && i < builder->input.recordCount; ++i) {
		builder->edited[i] = !sameRecord(&reference, &builder->input, i);
		builder->editCount += builder->edited[i];
	}
	trace_free(&reference);
	if (!ok) {
		seedBuilder_close(builder);
		return false;
	}
	InitializeCriticalSection(&builder->lock);
	log_message(
		"seed builds: %s%s; %zu fields differ from the game's build",
		builder->next.description,
		builder->teams[0] || builder->teams[1] ? " (with team overrides)" : "",
		seedBuilder_editCount(builder)
	);
	return true;
}

bool seedBuilder_dropTeamEdits(SeedBuilder *builder, unsigned teamSide, size_t *dropped) {
	*dropped = 0;
	if (builder->editCount == 0) {
		return true;
	}
	Side side = {.serialised = &builder->input};
	if (!parseChains(&builder->input, &side.chains)) {
		log_message("cannot identify the %s team's edits", teamSide ? "away" : "home");
		return false;
	}
	for (size_t i = 0; i < builder->input.recordCount; ++i) {
		if (builder->edited[i] &&
				chainKey(&side, i, 0) == (teamSide ? SITE_PART_AWAY : SITE_PART_HOME)) {
			builder->edited[i] = false;
			++*dropped;
		}
	}
	builder->editCount -= *dropped;
	freeChains(&side.chains);
	return true;
}

size_t seedBuilder_editCount(const SeedBuilder *builder) {
	return builder->editCount;
}

bool seedBuilder_build(SeedBuilder *builder, uint32_t seed, ByteBuffer *out) {
	Serialised built = {0};
	bool applyEdits = builder->editCount != 0;
	EnterCriticalSection(&builder->lock);
	bool ok = buildSerialised(builder, seed, &built, applyEdits);
	LeaveCriticalSection(&builder->lock);
	if (ok && applyEdits) {
		ok = mergeEdits(builder, &built, seed, out);
	} else if (ok) {
		buffer_free(out);
		*out = built.bytes;
		built.bytes = (ByteBuffer){0};
	}
	trace_free(&built);
	return ok;
}

void seedBuilder_close(SeedBuilder *builder) {
	if (builder->edited) {
		DeleteCriticalSection(&builder->lock);
	}
	trace_free(&builder->input);
	free(builder->edited);
	*builder = (SeedBuilder){0};
}

// Notes `slot` for swapping if it holds `expected`.
static bool addSwap(
	Swap *swaps,
	size_t *count,
	uint8_t *slot,
	const uint8_t *expected,
	const uint8_t *replacement
) {
	uint8_t *value = NULL;
	if (expected == replacement || !memory_readPointer(slot, 0, &value) || value != expected) {
		return true;
	}
	for (size_t i = 0; i < *count; ++i) {
		if (swaps[i].slot == slot) {
			return true;
		}
	}
	if (*count == MAX_SWAPS) {
		log_message("too many fixture pointers to replace safely");
		return false;
	}
	swaps[(*count)++] = (Swap){slot, value, replacement};
	return true;
}

// Notes both of `fixture`'s team slots for swapping from `original` to `selected`.
static bool swapFixture(
	Swap *swaps,
	size_t *count,
	uint8_t *fixture,
	uint8_t *const original[2],
	const uint8_t *const selected[2]
) {
	for (unsigned side = 0; side < 2; ++side) {
		if (!addSwap(
					swaps,
					count,
					fixture + (side ? FIXTURE_AWAY : FIXTURE_HOME),
					original[side],
					selected[side]
				)) {
			return false;
		}
	}
	return true;
}

// Notes the copies of `fixture` in the human's attended matches for swapping.
static bool swapAttendedCopies(
	Swap *swaps,
	size_t *count,
	const uint8_t *fixture,
	uint8_t *const original[2],
	const uint8_t *const selected[2]
) {
	uint8_t *holder = NULL;
	uint8_t *start = NULL;
	uint8_t *end = NULL;
	if (!memory_readPointer(game_address(RVA_HUMAN_MATCHES_HOLDER), 0, &holder) ||
			!memory_readPointer(holder, HUMAN_MATCHES, &start) ||
			!memory_readPointer(holder, HUMAN_MATCHES + sizeof(void *), &end)) {
		return true;
	}
	for (uint8_t *entry = start; entry < end; entry += sizeof(void *)) {
		uint8_t *match = NULL;
		uint8_t *copy = NULL;
		uint8_t *copyHome = NULL;
		uint8_t *copyAway = NULL;
		if (memory_readPointer(entry, 0, &match) && memory_readPointer(match, 0, &copy) &&
				copy != fixture && memory_readPointer(copy, FIXTURE_HOME, &copyHome) &&
				memory_readPointer(copy, FIXTURE_AWAY, &copyAway) && copyHome == original[0] &&
				copyAway == original[1] && !swapFixture(swaps, count, copy, original, selected)) {
			return false;
		}
	}
	return true;
}

// Notes each original team's next-match opponent for swapping to its new opponent.
static bool swapOpponents(
	Swap *swaps,
	size_t *count,
	uint8_t *const original[2],
	const uint8_t *const selected[2]
) {
	for (unsigned side = 0; side < 2; ++side) {
		const uint8_t *opponent = original[side] == selected[0]   ? selected[1]
															: original[side] == selected[1] ? selected[0]
																															: selected[1 - side];
		if (opponent == original[1 - side]) {
			continue;
		}
		uint8_t *data = NULL;
		if (memory_readPointer(original[side], TEAM_IN_GAME_DATA, &data) &&
				!addSwap(swaps, count, data + NEXT_MATCH_OPPONENT, original[1 - side], opponent)) {
			return false;
		}
	}
	return true;
}

// Updates the fixture, its copies in the human's attended matches and each original team's
// next-match opponent. Collect everything before writing so an overflow leaves the game untouched.
static bool swapTeams(const SeedBuilder *builder, Swap *swaps, size_t *count) {
	*count = 0;
	if (!builder->teams[0] && !builder->teams[1]) {
		return true;
	}
	uint8_t *fixture = builder->next.fixture;
	uint8_t *original[2] = {0};
	if (!memory_readPointer(fixture, FIXTURE_HOME, &original[0]) ||
			!memory_readPointer(fixture, FIXTURE_AWAY, &original[1]) || !original[0] || !original[1]) {
		log_message("cannot read the fixture's teams for replacement");
		return false;
	}
	const uint8_t *selected[2] = {builder->teams[0] ? builder->teams[0] : original[0],
		builder->teams[1] ? builder->teams[1] : original[1]};
	if (!swapFixture(swaps, count, fixture, original, selected) ||
			!swapAttendedCopies(swaps, count, fixture, original, selected) ||
			!swapOpponents(swaps, count, original, selected)) {
		return false;
	}
	for (size_t i = 0; i < *count; ++i) {
		memcpy(swaps[i].slot, &swaps[i].replacement, sizeof swaps[i].replacement);
	}
	return true;
}

static void restoreSwaps(const Swap *swaps, size_t count) {
	for (size_t i = 0; i < count; ++i) {
		memcpy(swaps[i].slot, &swaps[i].original, sizeof swaps[i].original);
	}
}

// The game cannot build a team against itself: before the human submits the team for the match,
// the away side gets unnamed filler players (the home side has taken the squad); after, both sides
// do. So a team playing itself is built against the fixture's own team on one side, and its block
// copied over that team's. Sets `build`'s fixture and overrides and returns the side to copy from
// (the team's own side in the fixture, else home), or 2 if the team does not play itself.
static unsigned planBuild(const SeedBuilder *builder, SeedBuilder *build) {
	*build = (SeedBuilder){.next = builder->next, .teams = {builder->teams[0], builder->teams[1]}};
	uint8_t *original[2] = {0};
	if ((!builder->teams[0] && !builder->teams[1]) ||
			!memory_readPointer(builder->next.fixture, FIXTURE_HOME, &original[0]) ||
			!memory_readPointer(builder->next.fixture, FIXTURE_AWAY, &original[1])) {
		return 2;
	}
	const uint8_t *home = builder->teams[0] ? builder->teams[0] : original[0];
	const uint8_t *away = builder->teams[1] ? builder->teams[1] : original[1];
	if (home != away) {
		return 2;
	}
	unsigned from = original[1] == away ? 1 : 0;
	build->teams[from] = home;
	build->teams[1 - from] = NULL;
	return from;
}

bool seedBuilder_transplant(
	const ByteBuffer *input,
	unsigned side,
	const uint8_t *team,
	uint32_t seed,
	Serialised *out,
	NextFixture *next,
	char *error,
	size_t errorSize
) {
	const char *why = NULL;
	if (!fixture_findNext(next, &why)) {
		(void)snprintf(error, errorSize, "no next fixture to build the team in: %s", why);
		return false;
	}
	SeedBuilder build = {.next = *next};
	build.teams[side ? 1 : 0] = team;
	Serialised built = {0};
	bool ok = false;
	if (!buildSerialised(&build, seed, &built, true)) {
		(void)snprintf(error, errorSize, "building the next fixture with the team failed");
	} else if (!roundTrip(input, out)) {
		(void)snprintf(error, errorSize, "cannot load the input; it must come from the loaded save");
	} else if (!seedBuilder_spliceSide(out, &built, side)) {
		(void)snprintf(error, errorSize, "cannot find the team's parts in the input or the build");
	} else {
		ok = true;
	}
	trace_free(&built);
	if (!ok) {
		trace_free(out);
	}
	return ok;
}

bool seedBuilder_spliceSide(Serialised *target, const Serialised *source, unsigned side) {
	uint32_t part = side ? SITE_PART_AWAY : SITE_PART_HOME;
	uint32_t reference = side ? SITE_FIXTURE_AWAY_TEAM : SITE_FIXTURE_HOME_TEAM;
	Side to = {.serialised = target};
	Side from = {.serialised = source};
	size_t targetPart[2] = {0};
	size_t targetReference[2] = {0};
	size_t sourcePart[2] = {0};
	size_t sourceReference[2] = {0};
	bool ok = parseChains(target, &to.chains) && parseChains(source, &from.chains) &&
						findPart(&to, part, targetPart) && findPart(&from, part, sourcePart) &&
						findTeamReference(&to, reference, targetReference) &&
						findTeamReference(&from, reference, sourceReference) &&
						targetReference[1] <= targetPart[0];
	freeChains(&to.chains);
	freeChains(&from.chains);
	if (!ok) {
		log_message("cannot find the %s team's block and fixture reference", side ? "away" : "home");
		return false;
	}
	uint32_t *map = malloc((source->pathCount ? source->pathCount : 1) * sizeof *map);
	ok = map != NULL;
	for (size_t p = 0; ok && p < source->pathCount; ++p) {
		map[p] = UINT32_MAX;
	}
	Serialised spliced = {0};
	ok = ok && copyRecords(&spliced, target, 0, targetReference[0], NULL, NULL) &&
			 copyForeignRecords(&spliced, source, sourceReference[0], sourceReference[1], target, map) &&
			 copyRecords(&spliced, target, targetReference[1], targetPart[0], NULL, NULL) &&
			 copyForeignRecords(&spliced, source, sourcePart[0], sourcePart[1], target, map) &&
			 copyRecords(&spliced, target, targetPart[1], target->recordCount, NULL, NULL);
	free(map);
	if (!ok) {
		log_message("cannot copy the %s team into the input", side ? "away" : "home");
		trace_free(&spliced);
		return false;
	}
	log_message(
		"%s team: %zu fields and a %zu-field fixture reference replace %zu and %zu",
		side ? "away" : "home",
		sourcePart[1] - sourcePart[0],
		sourceReference[1] - sourceReference[0],
		targetPart[1] - targetPart[0],
		targetReference[1] - targetReference[0]
	);
	buffer_free(&target->bytes);
	free(target->records);
	target->bytes = spliced.bytes;
	target->records = spliced.records;
	target->recordCount = spliced.recordCount;
	target->recordCapacity = spliced.recordCapacity;
	return true;
}

// The records [range[0], range[1]) written for `part` (a SITE_PART_*), which must be contiguous.
static bool findPart(const Side *side, uint32_t part, size_t range[2]) {
	size_t count = side->serialised->recordCount;
	size_t start = 0;
	while (start < count && chainKey(side, start, 0) != part) {
		++start;
	}
	size_t end = runEnd(side, start, count, 0, part);
	for (size_t i = end; i < count; ++i) {
		if (chainKey(side, i, 0) == part) {
			return false;
		}
	}
	range[0] = start;
	range[1] = end;
	return start < end;
}

// The counterpart in block `part` of another team block's call chain, added to the path table if
// new.
static uint32_t movedPath(Serialised *serialised, uint32_t path, uint32_t part) {
	const char *rest = strchr(serialised->paths[path], '>');
	char chain[512];
	int written = snprintf(chain, sizeof chain, "%x%s", (unsigned)part, rest ? rest : "");
	if (written < 0 || (size_t)written >= sizeof chain) {
		return UINT32_MAX;
	}
	return trace_findPath(serialised, chain);
}

// Appends `from`'s records [start, end) to `to`'s bytes and records. With `paths` (per path: its
// counterpart in block `toPart`, or UINT32_MAX until looked up), they move from block `fromPart`.
static bool copyRecords(
	Serialised *to,
	Serialised *from,
	size_t start,
	size_t end,
	uint32_t *paths,
	const uint32_t parts[2]
) {
	for (size_t i = start; i < end; ++i) {
		TraceRecord record = from->records[i];
		const uint8_t *bytes = from->bytes.data + record.offset;
		if (paths) {
			if (paths[record.path] == UINT32_MAX) {
				paths[record.path] = movedPath(from, record.path, parts[1]);
			}
			if (paths[record.path] == UINT32_MAX) {
				return false;
			}
			record.path = paths[record.path];
			record.caller = record.caller == parts[0] ? parts[1] : record.caller;
		}
		record.offset = (uint32_t)to->bytes.length;
		if (!buffer_append(&to->bytes, bytes, record.length) || !trace_appendRecord(to, record)) {
			return false;
		}
	}
	return true;
}

// The fixture part's records [range[0], range[1]) written by the call returning at `reference` (a
// SITE_FIXTURE_*_TEAM), which must be contiguous.
static bool findTeamReference(const Side *side, uint32_t reference, size_t range[2]) {
	size_t count = side->serialised->recordCount;
	size_t start = 0;
	while (start < count && !(chainKey(side, start, 0) == SITE_PART_FIXTURE &&
														chainKey(side, start, 1) == reference)) {
		++start;
	}
	size_t end = start;
	while (end < count && chainKey(side, end, 0) == SITE_PART_FIXTURE &&
				 chainKey(side, end, 1) == reference) {
		++end;
	}
	for (size_t i = end; i < count; ++i) {
		if (chainKey(side, i, 0) == SITE_PART_FIXTURE && chainKey(side, i, 1) == reference) {
			return false;
		}
	}
	range[0] = start;
	range[1] = end;
	return start < end;
}

// Appends `from`'s records [start, end) to `to`, their call chains looked up (and added if new) in
// `table`'s path table; `map` caches each `from` path's index there (UINT32_MAX until looked up).
static bool copyForeignRecords(
	Serialised *to,
	const Serialised *from,
	size_t start,
	size_t end,
	Serialised *table,
	uint32_t *map
) {
	for (size_t i = start; i < end; ++i) {
		TraceRecord record = from->records[i];
		if (record.path >= from->pathCount) {
			return false;
		}
		if (map[record.path] == UINT32_MAX) {
			map[record.path] = trace_findPath(table, from->paths[record.path]);
		}
		if (map[record.path] == UINT32_MAX) {
			return false;
		}
		const uint8_t *bytes = from->bytes.data + record.offset;
		record.path = map[record.path];
		record.offset = (uint32_t)to->bytes.length;
		if (!buffer_append(&to->bytes, bytes, record.length) || !trace_appendRecord(to, record)) {
			return false;
		}
	}
	return true;
}

// Writes side `from`'s team block (0: home, 1: away) in the other side's place: the same players,
// line-up and tactic on both sides, the same for every seed.
static bool mirrorSide(Serialised *built, unsigned from) {
	const uint32_t parts[2] = {
		from ? SITE_PART_AWAY : SITE_PART_HOME, from ? SITE_PART_HOME : SITE_PART_AWAY};
	Side side = {.serialised = built};
	size_t source[2] = {0};
	size_t target[2] = {0};
	bool ok = parseChains(built, &side.chains) && findPart(&side, parts[0], source) &&
						findPart(&side, parts[1], target);
	freeChains(&side.chains);
	if (!ok) {
		log_message("cannot find both teams' blocks to copy one over the other");
		return false;
	}
	uint32_t *paths = malloc(built->pathCount * sizeof *paths);
	ok = paths != NULL;
	for (size_t p = 0; ok && p < built->pathCount; ++p) {
		paths[p] = UINT32_MAX;
	}
	Serialised mirrored = {0};
	ok = ok && copyRecords(&mirrored, built, 0, target[0], NULL, parts) &&
			 copyRecords(&mirrored, built, source[0], source[1], paths, parts) &&
			 copyRecords(&mirrored, built, target[1], built->recordCount, NULL, parts);
	free(paths);
	if (!ok) {
		log_message("cannot copy one team's block over the other's");
		trace_free(&mirrored);
		return false;
	}
	log_message(
		"same team on both sides: %zu %s fields replace %zu %s fields",
		source[1] - source[0],
		from ? "away" : "home",
		target[1] - target[0],
		from ? "home" : "away"
	);
	buffer_free(&built->bytes);
	free(built->records);
	built->bytes = mirrored.bytes;
	built->records = mirrored.records;
	built->recordCount = mirrored.recordCount;
	built->recordCapacity = mirrored.recordCapacity;
	return true;
}

// The game's build of the fixture with `seed` (with team overrides if set), serialised with
// its write records. A team playing itself is traced either way, to copy its block (planBuild()).
static bool
buildSerialised(const SeedBuilder *builder, uint32_t seed, Serialised *out, bool traced) {
	SeedBuilder build;
	unsigned from = planBuild(builder, &build);
	bool selfPlay = from < 2;
	Swap swaps[MAX_SWAPS];
	size_t swapped = 0;
	if (!swapTeams(&build, swaps, &swapped)) {
		return false;
	}
	uint8_t *match = match_build(build.next.fixture, seed);
	bool ok = match && trace_serialize(match, out, traced || selfPlay) &&
						(!selfPlay || mirrorSide(out, from));
	if (match) {
		match_freeBuilt(match);
	}
	restoreSwaps(swaps, swapped);
	return ok;
}

// Loads serialised match bytes and serialises the match again, with its write records.
static bool roundTrip(const ByteBuffer *bytes, Serialised *out) {
	ByteBuffer copy = {0};
	if (!buffer_append(&copy, bytes->data, bytes->length)) {
		return false;
	}
	uint8_t *match = match_deserialize(&copy);
	bool ok = match && trace_serialize(match, out, true);
	if (match) {
		match_delete(match);
	}
	buffer_free(&copy);
	return ok;
}

// The same writes in the same order (values, and so string lengths, may differ).
static bool sameLayout(const Serialised *a, const Serialised *b) {
	if (a->recordCount != b->recordCount) {
		return false;
	}
	for (size_t i = 0; i < a->recordCount; ++i) {
		if (a->records[i].site != b->records[i].site) {
			return false;
		}
	}
	return true;
}

static bool sameRecord(const Serialised *a, const Serialised *b, size_t i) {
	const TraceRecord *x = &a->records[i];
	const TraceRecord *y = &b->records[i];
	return x->length == y->length &&
				 memcmp(a->bytes.data + x->offset, b->bytes.data + y->offset, x->length) == 0;
}

static bool appendRecord(ByteBuffer *out, const Serialised *from, size_t i) {
	const TraceRecord *record = &from->records[i];
	return buffer_append(out, from->bytes.data + record->offset, record->length);
}

static bool parseChains(const Serialised *serialised, Chains *chains) {
	*chains = (Chains){0};
	for (size_t i = 0; i < serialised->recordCount; ++i) {
		if (serialised->records[i].path >= serialised->pathCount) {
			log_message("invalid call chain at record %zu", i);
			return false;
		}
	}
	size_t total = 0;
	for (size_t p = 0; p < serialised->pathCount; ++p) {
		for (const char *c = serialised->paths[p]; *c; ++c) {
			total += *c == '>';
		}
		++total;
	}
	size_t paths = serialised->pathCount ? serialised->pathCount : 1;
	chains->rvas = malloc((total ? total : 1) * sizeof *chains->rvas);
	chains->starts = malloc(paths * sizeof *chains->starts);
	chains->lengths = malloc(paths * sizeof *chains->lengths);
	if (!chains->rvas || !chains->starts || !chains->lengths) {
		freeChains(chains);
		return false;
	}
	size_t used = 0;
	for (size_t p = 0; p < serialised->pathCount; ++p) {
		chains->starts[p] = used;
		for (const char *text = serialised->paths[p]; *text && used < total;) {
			char *end = NULL;
			chains->rvas[used++] = (uint32_t)strtoul(text, &end, 16);
			text = *end == '>' ? end + 1 : end + strlen(end);
		}
		chains->lengths[p] = used - chains->starts[p];
		if (chains->lengths[p] > chains->deepest) {
			chains->deepest = chains->lengths[p];
		}
	}
	return true;
}

static void freeChains(Chains *chains) {
	free(chains->rvas);
	free(chains->starts);
	free(chains->lengths);
	*chains = (Chains){0};
}

// A record's call chain at `depth`: the return address there, then the write's own call site,
// then 0.
static uint32_t chainKey(const Side *side, size_t record, size_t depth) {
	const TraceRecord *entry = &side->serialised->records[record];
	size_t length = side->chains.lengths[entry->path];
	if (depth < length) {
		return side->chains.rvas[side->chains.starts[entry->path] + depth];
	}
	return depth == length ? entry->site : 0;
}

static bool sameSites(const Alignment *a, size_t i0, size_t i1, size_t j0, size_t j1) {
	if (i1 - i0 != j1 - j0) {
		return false;
	}
	for (size_t k = 0; k < i1 - i0; ++k) {
		if (a->input.serialised->records[i0 + k].site != a->built.serialised->records[j0 + k].site) {
			return false;
		}
	}
	return true;
}

// The end of the run of records from `from` whose chain at `depth` is `key`.
static size_t runEnd(const Side *side, size_t from, size_t to, size_t depth, uint32_t key) {
	while (from < to && chainKey(side, from, depth) == key) {
		++from;
	}
	return from;
}

// Whether both ranges are the same sequence of runs at `depth` (e.g. the same parts of a team,
// whatever each part holds).
static bool sameRuns(const Alignment *a, size_t i0, size_t i1, size_t j0, size_t j1, size_t depth) {
	size_t i = i0;
	size_t j = j0;
	while (i < i1 && j < j1) {
		uint32_t key = chainKey(&a->input, i, depth);
		if (chainKey(&a->built, j, depth) != key) {
			return false;
		}
		i = runEnd(&a->input, i, i1, depth, key);
		j = runEnd(&a->built, j, j1, depth, key);
	}
	return i == i1 && j == j1;
}

// Pairs the records two ranges share at their start and at their end.
static void alignEnds(const Alignment *a, size_t i0, size_t i1, size_t j0, size_t j1) {
	const TraceRecord *input = a->input.serialised->records;
	const TraceRecord *built = a->built.serialised->records;
	size_t shorter = i1 - i0 < j1 - j0 ? i1 - i0 : j1 - j0;
	size_t head = 0;
	while (head < shorter && input[i0 + head].site == built[j0 + head].site) {
		a->source[j0 + head] = i0 + head;
		++head;
	}
	size_t tail = 0;
	while (head + tail < shorter && input[i1 - 1 - tail].site == built[j1 - 1 - tail].site) {
		a->source[j1 - 1 - tail] = i1 - 1 - tail;
		++tail;
	}
}

// Pairs the input's records [i0, i1) with the build's [j0, j1). Where their writes differ, both
// are split into the parts written by each call at `depth` of the serialiser's call chains (the
// match's blocks, then a team's parts, then a tactic's, ...) and, if both have the same parts in
// the same order, each pair of parts is aligned one level deeper. Otherwise only the records the
// two ranges share at their start and end are paired.
static void align(const Alignment *a, size_t i0, size_t i1, size_t j0, size_t j1, size_t depth) {
	if (sameSites(a, i0, i1, j0, j1)) {
		for (size_t j = j0; j < j1; ++j) {
			a->source[j] = i0 + (j - j0);
		}
		return;
	}
	size_t deepest = a->input.chains.deepest > a->built.chains.deepest ? a->input.chains.deepest
																																		 : a->built.chains.deepest;
	if (depth > deepest || !sameRuns(a, i0, i1, j0, j1, depth)) {
		alignEnds(a, i0, i1, j0, j1);
		return;
	}
	size_t i = i0;
	size_t j = j0;
	while (i < i1 && j < j1) {
		uint32_t key = chainKey(&a->input, i, depth);
		size_t iEnd = runEnd(&a->input, i, i1, depth, key);
		size_t jEnd = runEnd(&a->built, j, j1, depth, key);
		align(a, i, iEnd, j, jEnd, depth + 1);
		i = iEnd;
		j = jEnd;
	}
}

static bool alignEdits(Alignment *alignment, const bool *edited, uint32_t seed) {
	size_t inputCount = alignment->input.serialised->recordCount;
	size_t builtCount = alignment->built.serialised->recordCount;
	alignment->source = malloc((builtCount ? builtCount : 1) * sizeof *alignment->source);
	bool *placed = calloc(inputCount ? inputCount : 1, sizeof *placed);
	bool ok = alignment->source && placed &&
						parseChains(alignment->input.serialised, &alignment->input.chains) &&
						parseChains(alignment->built.serialised, &alignment->built.chains);
	if (!ok) {
		log_message("seed %u: cannot align the input's edits", seed);
	} else {
		for (size_t j = 0; j < builtCount; ++j) {
			alignment->source[j] = SIZE_MAX;
		}
		align(alignment, 0, inputCount, 0, builtCount, 0);
		for (size_t j = 0; j < builtCount; ++j) {
			if (alignment->source[j] < inputCount) {
				placed[alignment->source[j]] = true;
			}
		}
	}
	for (size_t i = 0; ok && i < inputCount; ++i) {
		if (edited[i] && !placed[i]) {
			log_message(
				"seed %u: the game's build has a different structure around edited field #%zu", seed, i
			);
			ok = false;
		}
	}
	free(placed);
	return ok;
}

// The game's build for `seed` with the input's edits re-applied. The build's structure can differ
// from the input's (the AI manager picks its tactic with the seed, which changes how many player
// instructions it writes; another away team has another squad), so the two are aligned by
// align(). An edit that cannot be paired with a record of the build fails the seed.
static bool
mergeEdits(const SeedBuilder *builder, const Serialised *built, uint32_t seed, ByteBuffer *out) {
	const Serialised *input = &builder->input;
	size_t builtCount = built->recordCount;
	Alignment a = {.input = {.serialised = input}, .built = {.serialised = built}};
	bool ok = sameLayout(input, built) || alignEdits(&a, builder->edited, seed);
	if (ok) {
		buffer_clear(out);
	}
	for (size_t j = 0; ok && j < builtCount; ++j) {
		size_t i = a.source ? a.source[j] : j;
		bool fromInput = i != SIZE_MAX && builder->edited[i];
		ok = appendRecord(out, fromInput ? input : built, fromInput ? i : j);
	}
	freeChains(&a.input.chains);
	freeChains(&a.built.chains);
	free(a.source);
	return ok;
}
