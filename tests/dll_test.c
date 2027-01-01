// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "test.h"
#include "tests.h"

#include <stdlib.h>


static int traceAllocationsUntilFailure = -1;
static void *traceRealloc(void *pointer, size_t size);

#define realloc traceRealloc
#include "../src/dll/trace.c" // NOLINT(bugprone-suspicious-include): inject trace allocation failures.
#undef realloc

#include "../src/dll/config_writer.c" // NOLINT(bugprone-suspicious-include): exercise UTF-8 recognition.
#include "../src/dll/labels.c" // NOLINT(bugprone-suspicious-include): exercise label walk state.
#include "../src/dll/match_stats.c" // NOLINT(bugprone-suspicious-include): use synthetic engine objects.
#include "../src/dll/shootout.c" // NOLINT(bugprone-suspicious-include): use synthetic engine objects.
#include "../src/dll/seed_build.c" // NOLINT(bugprone-suspicious-include): exercise record alignment.


static ByteBuffer engineOutput;
static SharedBuffer engineShared;
static DataBuffer engineStream;
static void *engineVtable[VTABLE_SLOTS + 1];
static void **engineOutputVtable;
static uint32_t builtSeed;
static bool usedTrace;
static bool hasFixture;
static unsigned serialisations;
static unsigned tracedSerialisations;
static uint8_t *humanMatchesHolder;
static const uint8_t *expectedBuildTeams[2];
static bool failBuild;

static void *traceRealloc(void *pointer, size_t size) {
	if (traceAllocationsUntilFailure == 0) {
		return NULL;
	}
	if (traceAllocationsUntilFailure > 0) {
		--traceAllocationsUntilFailure;
	}
	return realloc(pointer, size);
}

static int64_t engineWrite(void *self, const void *bytes, int64_t length) {
	(void)self;
	if (length < 0 || !buffer_append(&engineOutput, bytes, (size_t)length)) {
		return -1;
	}
	return length;
}

// NOLINTBEGIN(readability-non-const-parameter): test doubles retain the game's signatures.
static char engineSerialise(uint8_t *match, void **handle, unsigned flags) {
	(void)match;
	(void)flags;
	void **vtable = *(void ***)*handle;
	usedTrace = vtable != &engineVtable[1];
	++serialisations;
	tracedSerialisations += usedTrace;
	StreamWriteFn write = NULL;
	memcpy(&write, &vtable[WRITE_SLOT], sizeof write);
	return (char)(write(*handle, &builtSeed, sizeof builtSeed) == sizeof builtSeed);
}

VoidFn game_function(uint32_t rva) {
	ASSERT_INT_EQ((int)rva, RVA_GAME_MATCH_SERIALIZE);
	MatchStreamFn serialise = engineSerialise;
	VoidFn function = NULL;
	memcpy(&function, &serialise, sizeof function);
	return function;
}

VoidFn game_functionAt(const void *address) {
	VoidFn function = NULL;
	memcpy(&function, &address, sizeof function);
	return function;
}

void *game_address(uint32_t rva) {
	if (rva == RVA_HUMAN_MATCHES_HOLDER) {
		return &humanMatchesHolder;
	}
	return (void *)(uintptr_t)rva; // NOLINT(performance-no-int-to-ptr): synthetic engine address.
}

uint32_t game_rva(const void *address) {
	uintptr_t value = (uintptr_t)address;
	return value <= UINT32_MAX ? (uint32_t)value : 0;
}

static uint32_t timestamp = GAME_PE_TIMESTAMP_STEAM;

uint32_t game_timestamp(void) {
	return timestamp;
}

DataBuffer *stream_create(void) {
	StreamWriteFn write = engineWrite;
	memcpy(&engineVtable[1 + WRITE_SLOT], &write, sizeof write);
	engineOutputVtable = &engineVtable[1];
	engineStream.shared = &engineShared;
	engineStream.output = &engineOutputVtable;
	return &engineStream;
}

void stream_resetOutput(DataBuffer *buffer) {
	(void)buffer;
	buffer_clear(&engineOutput);
}

const uint8_t *stream_outputData(const DataBuffer *buffer) {
	(void)buffer;
	return engineOutput.data;
}

size_t stream_outputSize(const DataBuffer *buffer) {
	(void)buffer;
	return engineOutput.length;
}

uint8_t *match_build(uint8_t *fixture, uint32_t seed) {
	for (unsigned side = 0; side < 2; ++side) {
		if (expectedBuildTeams[side]) {
			uint8_t *team = NULL;
			ASSERT_BOOL_EQ(memory_readPointer(fixture, side ? FIXTURE_AWAY : FIXTURE_HOME, &team), true);
			ASSERT_BOOL_EQ(team == expectedBuildTeams[side], true);
		}
	}
	builtSeed = seed;
	return failBuild ? NULL : (uint8_t *)&builtSeed;
}

void match_freeBuilt(uint8_t *match) {
	(void)match;
}

uint8_t *match_deserialize(ByteBuffer *bytes) {
	ASSERT_BOOL_EQ(bytes->length >= sizeof builtSeed, true);
	if (bytes->length < sizeof builtSeed) {
		return NULL;
	}
	memcpy(&builtSeed, bytes->data, sizeof builtSeed);
	return (uint8_t *)&builtSeed;
}

void match_delete(uint8_t *match) {
	(void)match;
}

bool match_seedOffset(const uint8_t *bytes, size_t size, size_t *offset) {
	(void)bytes;
	(void)size;
	*offset = 0;
	return false;
}

bool fixture_findNext(NextFixture *next, const char **error) {
	if (!hasFixture) {
		*error = "no test fixture";
		return false;
	}
	*next = (NextFixture){.fixture = (uint8_t *)&builtSeed};
	return true;
}

bool database_loadPeople(PeopleIndex *index) {
	*index = (PeopleIndex){0};
	return true;
}

void database_freePeople(PeopleIndex *index) {
	(void)index;
}

uint8_t *database_findPerson(const PeopleIndex *index, uint32_t uniqueId) {
	(void)index;
	(void)uniqueId;
	return NULL;
}

bool database_personName(const uint8_t *person, char *out, size_t size) {
	(void)person;
	(void)snprintf(out, size, "player");
	return true;
}

void database_clubShortName(const uint8_t *team, char *out, size_t size) {
	(void)team;
	(void)snprintf(out, size, "team");
}
// NOLINTEND(readability-non-const-parameter)

TEST(interns_numeric_paths) {
	Serialised serialised = {0};
	active = &serialised;
	memset(pathBuckets, 0, sizeof pathBuckets);
	uint32_t first[] = {SITE_PART_HOME, SITE_TEAM_PLAYER};
	uint32_t collision[] = {SITE_PART_HOME, SITE_TEAM_PLAYER + PATH_BUCKETS};
	ASSERT_BOOL_EQ(
		(hashChain(first, 2) & (PATH_BUCKETS - 1)) == (hashChain(collision, 2) & (PATH_BUCKETS - 1)),
		true
	);
	ASSERT_INT_EQ((int)internPath(first, 2), 0);
	ASSERT_INT_EQ((int)internPath(collision, 2), 1);
	for (unsigned i = 0; i < 1000; ++i) {
		ASSERT_INT_EQ((int)internPath(first, 2), 0);
	}
	ASSERT_BOOL_EQ(serialised.pathCount == 2, true);
	if (serialised.pathCount == 2) {
		ASSERT_BOOL_EQ(strcmp(serialised.paths[0], "1ac77d5>1b6f456") == 0, true);
	}
	void *frames[] = {
		game_address(SITE_PLAYER_UID),
		game_address(SITE_TEAM_PLAYER),
		game_address(SITE_PART_HOME),
		NULL,
	};
	ASSERT_INT_EQ((int)pathOf(frames, 4), 0);
	ASSERT_INT_EQ((int)internPath(first, 0), 2);
	trace_free(&serialised);
	memset(pathBuckets, 0, sizeof pathBuckets);
	for (uint32_t i = 0; i < PATH_BUCKETS; ++i) {
		ASSERT_BOOL_EQ(internPath(&i, 1) != UINT32_MAX, true);
	}
	uint32_t extra = PATH_BUCKETS;
	ASSERT_BOOL_EQ(internPath(&extra, 1) == UINT32_MAX, true);
	trace_free(&serialised);
	active = NULL;
}

TEST(rejects_incomplete_traces) {
	uint8_t bytes[3] = {0};
	TraceRecord records[] = {{.length = 1}, {.offset = 1, .length = 2}, {.offset = 3}};
	Serialised serialised = {
		.bytes = {.data = bytes, .length = sizeof bytes},
		.records = records,
		.recordCount = 2,
		.pathCount = 1,
	};
	ASSERT_BOOL_EQ(recordsTileBytes(&serialised), true);
	records[1].length = 3;
	ASSERT_BOOL_EQ(recordsTileBytes(&serialised), false);
	records[1].length = 2;
	records[1].path = 1;
	ASSERT_BOOL_EQ(recordsTileBytes(&serialised), false);
	records[1].path = 0;
	serialised.recordCount = 3;
	ASSERT_BOOL_EQ(recordsTileBytes(&serialised), false);
}

TEST(reports_trace_allocation_failures) {
	for (int failure = 0; failure < 2; ++failure) {
		Serialised serialised = {0};
		traceAllocationsUntilFailure = failure;
		ASSERT_BOOL_EQ(trace_serialize((uint8_t *)&builtSeed, &serialised, true), false);
		ASSERT_BOOL_EQ(active == NULL && engineOutputVtable == &engineVtable[1], true);
		trace_free(&serialised);
	}
	traceAllocationsUntilFailure = -1;
	Serialised serialised = {0};
	ASSERT_BOOL_EQ(trace_serialize((uint8_t *)&builtSeed, &serialised, true), true);
	trace_free(&serialised);
}

TEST(only_traces_setup_round_trips) {
	uint32_t seed = 99;
	ByteBuffer input = {.data = (uint8_t *)&seed, .length = sizeof seed};
	SeedBuilder builder;
	char error[256] = "";
	serialisations = 0;
	tracedSerialisations = 0;
	hasFixture = true;
	bool ok = seedBuilder_open(&builder, &input, seed, NULL, error, sizeof error);
	hasFixture = false;
	ASSERT_BOOL_EQ(ok, true);
	ASSERT_BOOL_EQ(serialisations == 3 && tracedSerialisations == 2, true);
	if (ok) {
		ASSERT_BOOL_EQ(seedBuilder_editCount(&builder) == 0, true);
		seedBuilder_close(&builder);
	}
}

TEST(drops_only_replaced_team_edits) {
	TraceRecord records[] = {{.path = 0}, {.path = 1}, {.path = 1}};
	char *paths[] = {"1ac77d5", "1ac77e8"};
	bool edited[3];
	SeedBuilder builder = {
		.input = {.records = records, .recordCount = 3, .paths = paths, .pathCount = 2},
		.edited = edited,
	};
	size_t dropped = 0;
	for (unsigned side = 0; side < 2; ++side) {
		edited[0] = edited[1] = edited[2] = true;
		builder.editCount = 3;
		ASSERT_BOOL_EQ(seedBuilder_dropTeamEdits(&builder, side, &dropped), true);
		ASSERT_BOOL_EQ(dropped == (side ? 2u : 1u), true);
		ASSERT_BOOL_EQ(seedBuilder_editCount(&builder) == (side ? 1u : 2u), true);
		ASSERT_BOOL_EQ(
			edited[0] == (side != 0) && edited[1] == (side == 0) && edited[2] == (side == 0), true
		);
	}
	records[0].path = 2;
	ASSERT_BOOL_EQ(seedBuilder_dropTeamEdits(&builder, 1, &dropped), false);
	ASSERT_BOOL_EQ(dropped == 0 && seedBuilder_editCount(&builder) == 1, true);
}

static void storePointer(uint8_t *base, size_t offset, const void *value) {
	memcpy(base + offset, &value, sizeof value);
}

TEST(swaps_either_or_both_teams_and_restores_game_state) {
	uint8_t fixture[FIXTURE_AWAY + sizeof(void *)] = {0};
	uint8_t copies[8][sizeof fixture];
	uint8_t teams[2][TEAM_IN_GAME_DATA + sizeof(void *)] = {0};
	uint8_t nextMatch[2][NEXT_MATCH_OPPONENT + sizeof(void *)] = {0};
	uint8_t replacements[2] = {0};
	uint8_t holder[HUMAN_MATCHES + 2 * sizeof(void *)] = {0};
	uint8_t *copyPointers[8];
	uint8_t **entries[8];
	for (unsigned side = 0; side < 2; ++side) {
		storePointer(fixture, side ? FIXTURE_AWAY : FIXTURE_HOME, teams[side]);
		storePointer(teams[side], TEAM_IN_GAME_DATA, nextMatch[side]);
		storePointer(nextMatch[side], NEXT_MATCH_OPPONENT, teams[1 - side]);
	}
	for (unsigned i = 0; i < 8; ++i) {
		memcpy(copies[i], fixture, sizeof fixture);
		copyPointers[i] = copies[i];
		entries[i] = &copyPointers[i];
	}
	storePointer(holder, HUMAN_MATCHES, entries);
	storePointer(holder, HUMAN_MATCHES + sizeof(void *), entries + 1);
	humanMatchesHolder = holder;
	const uint8_t *overrides[][2] = {{&replacements[0], NULL},
		{NULL, &replacements[1]},
		{&replacements[0], &replacements[1]},
		{teams[1], &replacements[1]},
		{&replacements[0], teams[0]},
		{teams[1], teams[0]}};
	const uint8_t *opponents[][2] = {{teams[1], &replacements[0]},
		{&replacements[1], teams[0]},
		{&replacements[1], &replacements[0]},
		{&replacements[1], &replacements[1]},
		{&replacements[0], &replacements[0]},
		{teams[1], teams[0]}};
	for (unsigned scenario = 0; scenario < sizeof overrides / sizeof overrides[0]; ++scenario) {
		SeedBuilder builder = {.next = {.fixture = fixture}};
		for (unsigned side = 0; side < 2; ++side) {
			builder.teams[side] = overrides[scenario][side];
			expectedBuildTeams[side] = builder.teams[side] ? builder.teams[side] : teams[side];
		}
		Swap swaps[MAX_SWAPS];
		size_t count = 0;
		ASSERT_BOOL_EQ(swapTeams(&builder, swaps, &count), true);
		for (unsigned side = 0; side < 2; ++side) {
			uint8_t *value = NULL;
			ASSERT_BOOL_EQ(memory_readPointer(fixture, side ? FIXTURE_AWAY : FIXTURE_HOME, &value), true);
			ASSERT_BOOL_EQ(value == expectedBuildTeams[side], true);
			ASSERT_BOOL_EQ(
				memory_readPointer(copies[0], side ? FIXTURE_AWAY : FIXTURE_HOME, &value), true
			);
			ASSERT_BOOL_EQ(value == expectedBuildTeams[side], true);
			ASSERT_BOOL_EQ(memory_readPointer(nextMatch[side], NEXT_MATCH_OPPONENT, &value), true);
			ASSERT_BOOL_EQ(value == opponents[scenario][side], true);
		}
		restoreSwaps(swaps, count);
		for (unsigned failure = 0; failure < 2; ++failure) {
			Serialised serialised = {0};
			failBuild = failure != 0;
			ASSERT_BOOL_EQ(buildSerialised(&builder, 99, &serialised, false), !failBuild);
			trace_free(&serialised);
			for (unsigned side = 0; side < 2; ++side) {
				uint8_t *value = NULL;
				ASSERT_BOOL_EQ(
					memory_readPointer(fixture, side ? FIXTURE_AWAY : FIXTURE_HOME, &value), true
				);
				ASSERT_BOOL_EQ(value == teams[side], true);
				ASSERT_BOOL_EQ(
					memory_readPointer(copies[0], side ? FIXTURE_AWAY : FIXTURE_HOME, &value), true
				);
				ASSERT_BOOL_EQ(value == teams[side], true);
				ASSERT_BOOL_EQ(memory_readPointer(nextMatch[side], NEXT_MATCH_OPPONENT, &value), true);
				ASSERT_BOOL_EQ(value == teams[1 - side], true);
			}
		}
	}
	SeedBuilder builder = {
		.next = {.fixture = fixture}, .teams = {&replacements[0], &replacements[1]}};
	storePointer(holder, HUMAN_MATCHES + sizeof(void *), entries + 8);
	Swap swaps[MAX_SWAPS];
	size_t count = 0;
	ASSERT_BOOL_EQ(swapTeams(&builder, swaps, &count), false);
	for (unsigned i = 0; i < 8; ++i) {
		ASSERT_INT_EQ(memcmp(copies[i], fixture, sizeof fixture), 0);
	}
	for (unsigned side = 0; side < 2; ++side) {
		uint8_t *value = NULL;
		ASSERT_BOOL_EQ(memory_readPointer(fixture, side ? FIXTURE_AWAY : FIXTURE_HOME, &value), true);
		ASSERT_BOOL_EQ(value == teams[side], true);
	}
	// The same team may play on both sides.
	builder.teams[0] = teams[1];
	builder.teams[1] = NULL;
	ASSERT_BOOL_EQ(swapTeams(&builder, swaps, &count), true);
	for (unsigned side = 0; side < 2; ++side) {
		uint8_t *value = NULL;
		ASSERT_BOOL_EQ(memory_readPointer(fixture, side ? FIXTURE_AWAY : FIXTURE_HOME, &value), true);
		ASSERT_BOOL_EQ(value == teams[1], true);
	}
	restoreSwaps(swaps, count);
	for (unsigned side = 0; side < 2; ++side) {
		uint8_t *value = NULL;
		ASSERT_BOOL_EQ(memory_readPointer(fixture, side ? FIXTURE_AWAY : FIXTURE_HOME, &value), true);
		ASSERT_BOOL_EQ(value == teams[side], true);
		ASSERT_BOOL_EQ(memory_readPointer(nextMatch[side], NEXT_MATCH_OPPONENT, &value), true);
		ASSERT_BOOL_EQ(value == teams[1 - side], true);
	}
	for (unsigned i = 0; i < 8; ++i) {
		ASSERT_INT_EQ(memcmp(copies[i], fixture, sizeof fixture), 0);
	}
	expectedBuildTeams[0] = expectedBuildTeams[1] = NULL;
	humanMatchesHolder = NULL;
	failBuild = false;
}

static void appendTestRecord(Serialised *serialised, const char *bytes, const char *path) {
	uint32_t index = trace_findPath(serialised, path);
	TraceRecord record = {
		.offset = (uint32_t)serialised->bytes.length,
		.length = (uint32_t)strlen(bytes),
		.caller = strchr(path, '>') ? 0 : SITE_PART_HOME,
		.path = index,
	};
	ASSERT_BOOL_EQ(index != UINT32_MAX, true);
	ASSERT_BOOL_EQ(buffer_append(&serialised->bytes, bytes, record.length), true);
	ASSERT_BOOL_EQ(trace_appendRecord(serialised, record), true);
}

TEST(copies_either_team_block_over_the_other) {
	Serialised built = {0};
	appendTestRecord(&built, "m", "1ac76fb");
	appendTestRecord(&built, "HH", "1ac77d5>10");
	appendTestRecord(&built, "aaa", "1ac77e8>10");
	appendTestRecord(&built, "x", "1ac77fe");
	ASSERT_BOOL_EQ(mirrorSide(&built, 1), true);
	ASSERT_BOOL_EQ(built.bytes.length == 8 && built.recordCount == 4, true);
	if (built.bytes.length == 8 && built.recordCount == 4) {
		ASSERT_BOOL_EQ(memcmp(built.bytes.data, "maaaaaax", 8) == 0, true);
		ASSERT_BOOL_EQ(recordsTileBytes(&built), true);
		ASSERT_BOOL_EQ(built.records[1].path == 1 && built.records[2].path == 2, true);
	}
	trace_free(&built);
	appendTestRecord(&built, "m", "1ac76fb");
	appendTestRecord(&built, "HH", "1ac77d5>10");
	appendTestRecord(&built, "h", "1ac77d5");
	appendTestRecord(&built, "aaa", "1ac77e8>10");
	appendTestRecord(&built, "x", "1ac77fe");
	ASSERT_BOOL_EQ(mirrorSide(&built, 0), true);
	ASSERT_BOOL_EQ(built.bytes.length == 8 && built.recordCount == 6, true);
	if (built.bytes.length == 8 && built.recordCount == 6) {
		ASSERT_BOOL_EQ(memcmp(built.bytes.data, "mHHhHHhx", 8) == 0, true);
		ASSERT_BOOL_EQ(recordsTileBytes(&built), true);
		ASSERT_INT_EQ((int)built.records[3].path, 3);
		ASSERT_BOOL_EQ(strcmp(built.paths[built.records[4].path], "1ac77e8") == 0, true);
		ASSERT_BOOL_EQ(built.records[4].caller == SITE_PART_AWAY, true);
		ASSERT_BOOL_EQ(built.records[5].path == 4 && built.records[5].offset == 7, true);
		Side side = {.serialised = &built};
		size_t away[2] = {0};
		ASSERT_BOOL_EQ(parseChains(&built, &side.chains), true);
		ASSERT_BOOL_EQ(findPart(&side, SITE_PART_AWAY, away) && away[0] == 3 && away[1] == 5, true);
		freeChains(&side.chains);
	}
	trace_free(&built);
	// Without an away block nothing is copied.
	appendTestRecord(&built, "m", "1ac76fb");
	appendTestRecord(&built, "HH", "1ac77d5>10");
	ASSERT_BOOL_EQ(mirrorSide(&built, 0), false);
	ASSERT_BOOL_EQ(built.bytes.length == 3 && built.recordCount == 2, true);
	trace_free(&built);
}

// A match with a fixture part (its home and away team references) and both team blocks.
static void appendSpliceMatch(Serialised *s, const char *away, const char *awayReference) {
	appendTestRecord(s, "m", "1ac76fb");
	appendTestRecord(s, "f", "1ac77b3");
	appendTestRecord(s, "HR", "1ac77b3>19bedbf>10");
	appendTestRecord(s, awayReference, "1ac77b3>19bedda>10");
	appendTestRecord(s, "g", "1ac77b3");
	appendTestRecord(s, "HH", "1ac77d5>10");
	appendTestRecord(s, away, "1ac77e8>10");
	appendTestRecord(s, "x", "1ac77fe");
}

TEST(splices_one_side_and_its_fixture_reference_into_another_match) {
	Serialised target = {0};
	Serialised source = {0};
	appendSpliceMatch(&target, "aaa", "ar");
	appendTestRecord(&source, "M", "1ac76fb");
	appendTestRecord(&source, "F", "1ac77b3");
	appendTestRecord(&source, "hr", "1ac77b3>19bedbf>10");
	appendTestRecord(&source, "AR", "1ac77b3>19bedda>10");
	appendTestRecord(&source, "X", "1ac77b3>19bedda>20");
	appendTestRecord(&source, "G", "1ac77b3");
	appendTestRecord(&source, "hh", "1ac77d5>10");
	appendTestRecord(&source, "bb", "1ac77e8>10");
	appendTestRecord(&source, "ccc", "1ac77e8>30");
	appendTestRecord(&source, "y", "1ac77fe");
	ASSERT_BOOL_EQ(seedBuilder_spliceSide(&target, &source, 1), true);
	static const char expected[] = "mfHRARXgHHbbcccx";
	ASSERT_BOOL_EQ(target.bytes.length == sizeof expected - 1 && target.recordCount == 10, true);
	if (target.bytes.length == sizeof expected - 1 && target.recordCount == 10) {
		ASSERT_INT_EQ(memcmp(target.bytes.data, expected, sizeof expected - 1), 0);
		ASSERT_BOOL_EQ(recordsTileBytes(&target), true);
		ASSERT_BOOL_EQ(strcmp(target.paths[target.records[4].path], "1ac77b3>19bedda>20") == 0, true);
		ASSERT_BOOL_EQ(strcmp(target.paths[target.records[8].path], "1ac77e8>30") == 0, true);
	}
	// The home side, from a copy of the match itself: nothing changes.
	Serialised copy = {0};
	appendSpliceMatch(&copy, "aaa", "ar");
	trace_free(&source);
	appendSpliceMatch(&source, "aaa", "ar");
	ASSERT_BOOL_EQ(seedBuilder_spliceSide(&copy, &source, 0), true);
	ASSERT_BOOL_EQ(copy.bytes.length == source.bytes.length, true);
	if (copy.bytes.length == source.bytes.length) {
		ASSERT_INT_EQ(memcmp(copy.bytes.data, source.bytes.data, copy.bytes.length), 0);
	}
	// A match without the team's fixture reference is left alone.
	trace_free(&copy);
	appendTestRecord(&copy, "f", "1ac77b3");
	appendTestRecord(&copy, "aaa", "1ac77e8>10");
	ASSERT_BOOL_EQ(seedBuilder_spliceSide(&copy, &source, 1), false);
	ASSERT_BOOL_EQ(copy.bytes.length == 4 && copy.recordCount == 2, true);
	trace_free(&copy);
	trace_free(&source);
	trace_free(&target);
}

TEST(builds_a_team_playing_itself_against_the_fixtures_opponent) {
	uint8_t fixture[FIXTURE_AWAY + sizeof(void *)] = {0};
	uint8_t teams[3] = {0}; // the fixture's home and away teams, and another
	storePointer(fixture, FIXTURE_HOME, &teams[0]);
	storePointer(fixture, FIXTURE_AWAY, &teams[1]);
	const uint8_t *overrides[][2] = {
		{&teams[1], NULL}, {NULL, &teams[0]}, {&teams[2], &teams[2]}, {&teams[2], NULL}, {NULL, NULL}};
	const unsigned sides[] = {1, 0, 0, 2, 2};
	const uint8_t *builds[][2] = {
		{NULL, &teams[1]}, {&teams[0], NULL}, {&teams[2], NULL}, {&teams[2], NULL}, {NULL, NULL}};
	for (unsigned i = 0; i < sizeof sides / sizeof sides[0]; ++i) {
		SeedBuilder builder = {
			.next = {.fixture = fixture}, .teams = {overrides[i][0], overrides[i][1]}};
		SeedBuilder build;
		ASSERT_INT_EQ((int)planBuild(&builder, &build), (int)sides[i]);
		ASSERT_BOOL_EQ(build.teams[0] == builds[i][0] && build.teams[1] == builds[i][1], true);
		ASSERT_BOOL_EQ(build.next.fixture == fixture, true);
	}
}

TEST(writes_both_team_overrides) {
	uint8_t bytes[6] = {0};
	Serialised serialised = {.bytes = {.data = bytes, .length = sizeof bytes}};
	FILE *file = tmpfile();
	ASSERT_BOOL_EQ(file != NULL, true);
	if (!file) {
		return;
	}
	uint32_t teams[2] = {678, 677};
	writeHeader(file, &serialised, "test", teams, false);
	ASSERT_INT_EQ(fflush(file), 0);
	ASSERT_INT_EQ(fseek(file, 0, SEEK_SET), 0);
	char text[512] = {0};
	ASSERT_BOOL_EQ(fread(text, 1, sizeof text - 1, file) > 0, true);
	ASSERT_BOOL_EQ(strstr(text, "\"home_team\": 678") != NULL, true);
	ASSERT_BOOL_EQ(strstr(text, "\"away_team\": 677") != NULL, true);
	ASSERT_INT_EQ(fclose(file), 0);
}

TEST(skips_tracing_unedited_builds) {
	SeedBuilder builder = {0};
	InitializeCriticalSection(&builder.lock);
	ByteBuffer out = {0};
	usedTrace = true;
	ASSERT_BOOL_EQ(seedBuilder_build(&builder, 12345, &out), true);
	ASSERT_BOOL_EQ(usedTrace, false);
	ASSERT_BOOL_EQ(out.length == sizeof(uint32_t), true);
	if (out.length == sizeof(uint32_t)) {
		ASSERT_BOOL_EQ(memory_loadU32(out.data) == 12345, true);
	}
	ASSERT_BOOL_EQ(seedBuilder_build(&builder, UINT32_MAX, &out), true);
	ASSERT_BOOL_EQ(usedTrace, false);
	if (out.length == sizeof(uint32_t)) {
		ASSERT_BOOL_EQ(memory_loadU32(out.data) == UINT32_MAX, true);
	}
	DeleteCriticalSection(&builder.lock);
	buffer_free(&out);
}

TEST(merges_resized_edits_with_the_same_layout) {
	uint8_t inputBytes[] = {'i', 'E', 'D', 'I', 'T', 'z'};
	uint8_t builtBytes[] = {'a', 'b', 'c', 'd'};
	TraceRecord inputRecords[] = {
		{.site = 1, .length = 1},
		{.site = 2, .offset = 1, .length = 4},
		{.site = 3, .offset = 5, .length = 1},
	};
	TraceRecord builtRecords[] = {
		{.site = 1, .length = 1},
		{.site = 2, .offset = 1, .length = 2},
		{.site = 3, .offset = 3, .length = 1},
	};
	bool edited[] = {false, true, false};
	SeedBuilder builder = {
		.input = {.bytes = {.data = inputBytes, .length = sizeof inputBytes},
			.records = inputRecords,
			.recordCount = 3},
		.edited = edited,
		.editCount = 1,
	};
	Serialised built = {.bytes = {.data = builtBytes, .length = sizeof builtBytes},
		.records = builtRecords,
		.recordCount = 3};
	ByteBuffer out = {0};
	ASSERT_BOOL_EQ(mergeEdits(&builder, &built, 7, &out), true);
	ASSERT_BOOL_EQ(out.length == 6, true);
	if (out.length == 6) {
		ASSERT_BOOL_EQ(memcmp(out.data, "aEDITd", 6) == 0, true);
	}
	buffer_free(&out);
}

TEST(rejects_unplaceable_edits) {
	uint8_t inputBytes[] = {10, 20, 30};
	uint8_t builtBytes[] = {11, 40, 50, 31};
	TraceRecord inputRecords[] = {
		{.site = 1, .length = 1},
		{.site = 2, .offset = 1, .length = 1},
		{.site = 3, .offset = 2, .length = 1},
	};
	TraceRecord builtRecords[] = {
		{.site = 1, .length = 1},
		{.site = 4, .offset = 1, .length = 1},
		{.site = 5, .offset = 2, .length = 1},
		{.site = 3, .offset = 3, .length = 1},
	};
	char *paths[] = {""};
	bool edited[] = {false, true, false};
	SeedBuilder builder = {
		.input = {.bytes = {.data = inputBytes, .length = sizeof inputBytes},
			.records = inputRecords,
			.recordCount = 3,
			.paths = paths,
			.pathCount = 1},
		.edited = edited,
		.editCount = 1,
	};
	Serialised built = {.bytes = {.data = builtBytes, .length = sizeof builtBytes},
		.records = builtRecords,
		.recordCount = 4,
		.paths = paths,
		.pathCount = 1};
	ByteBuffer out = {0};
	ASSERT_BOOL_EQ(mergeEdits(&builder, &built, 7, &out), false);
	edited[1] = false;
	edited[2] = true;
	ASSERT_BOOL_EQ(mergeEdits(&builder, &built, 7, &out), true);
	const uint8_t expected[] = {11, 40, 50, 30};
	ASSERT_BOOL_EQ(out.length == sizeof expected, true);
	if (out.length == sizeof expected) {
		ASSERT_BOOL_EQ(memcmp(out.data, expected, sizeof expected) == 0, true);
	}
	buffer_free(&out);
}

typedef struct TestPlayer {
	_Alignas(void *) uint8_t object[PLAYER_STATS + sizeof(void *)];
	uint8_t stats[256];
} TestPlayer;

static void setPointer(uint8_t *bytes, size_t offset, const void *value) {
	memcpy(bytes + offset, &value, sizeof value);
}

static void setPlayer(TestPlayer *player, uint32_t uniqueId, uint8_t goals) {
	*player = (TestPlayer){0};
	memcpy(player->object + PLAYER_UNIQUE_ID, &uniqueId, sizeof uniqueId);
	setPointer(player->object, PLAYER_STATS, player->stats);
	player->stats[STATS_PERSON] = 1;
	uint16_t rating = 700;
	memcpy(player->stats + STATS_RATING, &rating, sizeof rating);
	player->stats[playerValues[V_GOALS].offset] = goals;
	player->stats[playerValues[V_PASSES_COMPLETED].offset] = 30;
}

TEST(keeps_statistics_with_player_identity) {
	TestPlayer players[3];
	setPlayer(&players[0], 10, 1);
	setPlayer(&players[1], 20, 2);
	setPlayer(&players[2], 5, 5);
	_Alignas(void *) uint8_t home[1024] = {0};
	_Alignas(void *) uint8_t away[1024] = {0};
	_Alignas(void *) uint8_t result[160] = {0};
	_Alignas(void *) uint8_t match[MATCH_TEAM_AWAY + sizeof(void *)] = {0};
	home[TEAM_PLAYER_COUNT] = 2;
	setPointer(home, TEAM_PLAYERS, players[0].object);
	setPointer(home, TEAM_PLAYERS + sizeof(void *), players[1].object);
	uint16_t length = 90;
	memcpy(result + RESULT_MATCH_LENGTH, &length, sizeof length);
	setPointer(match, MATCH_RESULT, result);
	setPointer(match, MATCH_TEAM_HOME, home);
	setPointer(match, MATCH_TEAM_AWAY, away);
	MatchStatsTotals totals = {0};
	ASSERT_BOOL_EQ(matchStats_add(&totals, match), true);
	setPlayer(&players[0], 10, 4);
	setPlayer(&players[1], 20, 3);
	home[TEAM_PLAYER_COUNT] = 3;
	setPointer(home, TEAM_PLAYERS, players[1].object);
	setPointer(home, TEAM_PLAYERS + sizeof(void *), players[0].object);
	setPointer(home, TEAM_PLAYERS + 2 * sizeof(void *), players[2].object);
	ASSERT_BOOL_EQ(matchStats_add(&totals, match), true);
	ASSERT_BOOL_EQ(totals.matches == 2 && totals.teams[0].playerCount == 3, true);
	TeamTotals *team = &totals.teams[0];
	if (team->playerCount == 3) {
		ASSERT_BOOL_EQ(team->players[0].uniqueId == 5 && team->players[0].values[V_GOALS] == 5, true);
		ASSERT_BOOL_EQ(team->players[1].uniqueId == 10 && team->players[1].values[V_GOALS] == 5, true);
		ASSERT_BOOL_EQ(team->players[2].uniqueId == 20 && team->players[2].values[V_GOALS] == 5, true);
		ASSERT_BOOL_EQ(team->players[1].appearances == 2 && team->players[0].appearances == 1, true);
		ASSERT_BOOL_EQ(team->values[1] == 200, true);
	}
	for (uint32_t i = 0; i < 2 * MATCH_STATS_MAX_PLAYERS; ++i) {
		ASSERT_BOOL_EQ(findPlayer(team, 1000 + i) != NULL, true);
	}
	ASSERT_BOOL_EQ(team->playerCount == 3 + 2 * MATCH_STATS_MAX_PLAYERS, true);
	matchStats_free(&totals);
	ASSERT_BOOL_EQ(totals.teams[0].players == NULL && totals.matches == 0, true);
}

// The value of `column` in the first line of `path` that starts with `prefix`, or NAN.
static double csvValue(const wchar_t *path, const char *prefix, const char *column) {
	FILE *file = _wfopen(path, L"rb");
	if (!file) {
		return NAN;
	}
	char line[4096];
	int index = -1;
	double value = NAN;
	if (fgets(line, sizeof line, file)) {
		int k = 0;
		for (char *name = strtok(line, ",\r\n"); name; name = strtok(NULL, ",\r\n"), ++k) {
			index = strcmp(name, column) == 0 ? k : index;
		}
	}
	while (index >= 0 && isnan(value) && fgets(line, sizeof line, file)) {
		if (strncmp(line, prefix, strlen(prefix)) != 0) {
			continue;
		}
		char *field = line;
		for (int k = 0; k < index && field; ++k) {
			field = strchr(field, ',');
			field = field ? field + 1 : NULL;
		}
		value = field ? strtod(field, NULL) : NAN;
	}
	(void)fclose(file);
	return value;
}

TEST(records_shootout_kicks) {
	_Alignas(void *) static uint8_t match[MATCH_LAST_TOUCH + sizeof(void *)];
	_Alignas(void *) static uint8_t home[2048];
	_Alignas(void *) static uint8_t away[2048];
	_Alignas(void *) static uint8_t taker[PLAYER_IMPORTANCE + sizeof(int32_t)];
	_Alignas(void *) static uint8_t keeper[PLAYER_IMPORTANCE + sizeof(int32_t)];
	uint8_t *const teams[2] = {home, away};
	taker[PLAYER_UNIQUE_ID] = 7;
	keeper[PLAYER_UNIQUE_ID] = 9;
	setPointer(match, MATCH_TAKER, taker);
	setPointer(match, MATCH_KEEPERS, keeper); // the away side takes
	setPointer(match, MATCH_LAST_TOUCH, keeper);
	setPointer(away, TEAM_TAKERS, taker);
	taker[PLAYER_SIDE] = 1;
	taker[PLAYER_ACTION_DELAY] = 5;
	keeper[PLAYER_ACTION_DELAY] = 5;
	clearDiveDelay(match, 1);
	ASSERT_BOOL_EQ(taker[PLAYER_ACTION_DELAY] == 5 && keeper[PLAYER_ACTION_DELAY] == 0, true);
	away[TEAM_TAKER_COUNT] = 2;
	startTakers(away, true);
	ASSERT_INT_EQ(away[TEAM_TAKER_COUNT], 2);
	startTakers(away, false);
	ASSERT_INT_EQ(away[TEAM_TAKER_COUNT], 1);
	Shootout shootout = {0};
	away[TEAM_KICKS_TAKEN] = 1; // saved
	ASSERT_BOOL_EQ(takeKick(match, teams, 1, &shootout), true);
	away[TEAM_KICKS_TAKEN] = 2; // scored
	away[TEAM_SHOOTOUT_GOALS] = 1;
	away[TEAM_KICKS_SCORED] = 2;
	ASSERT_BOOL_EQ(takeKick(match, teams, 1, &shootout), true);
	const ShootoutKick *kicks = shootout.kicks;
	ASSERT_BOOL_EQ(shootout.count == 2 && kicks[0].side == 1 && kicks[0].number == 1, true);
	ASSERT_BOOL_EQ(kicks[0].saved && !kicks[0].scored && kicks[1].scored && !kicks[1].saved, true);
	ASSERT_BOOL_EQ(kicks[0].taker == 7 && kicks[0].keeper == 9, true);
	away[TEAM_KICKS_SCORED] = 0; // the game's record disagrees
	ASSERT_BOOL_EQ(takeKick(match, teams, 1, &shootout), false);
	away[TEAM_KICKS_SCORED] = 2;
	setPointer(away, TEAM_TAKERS, keeper); // someone else took it
	ASSERT_BOOL_EQ(takeKick(match, teams, 1, &shootout), false);
	setPointer(away, TEAM_TAKERS + sizeof(void *), taker); // the second in turn takes the second
	away[TEAM_TAKER_COUNT] = 2;
	ASSERT_BOOL_EQ(takeKick(match, teams, 1, &shootout), true);
}

TEST(settles_penalties_in_a_match) {
	_Alignas(void *) static uint8_t match[MATCH_LAST_TOUCH + sizeof(void *)];
	_Alignas(void *) static uint8_t taker[PLAYER_STATISTICS + sizeof(void *)];
	_Alignas(void *) static uint8_t keeper[8];
	_Alignas(void *) static uint8_t team[2048];
	static uint8_t statistics[256];
	setPointer(taker, PLAYER_STATISTICS, statistics);
	setPointer(team, TEAM_LINE_UP, taker);
	team[TEAM_LINE_UP_COUNT] = 1;
	setPointer(match, MATCH_KEEPERS, keeper); // the away side takes
	statistics[PENALTIES_TAKEN] = 1;
	ASSERT_BOOL_EQ(penaltyTaker(team) == taker, true);
	clearPenaltyCounts(team);
	ASSERT_BOOL_EQ(penaltyTaker(team) == NULL, true);
	ShootoutKick kick = {.side = 1};
	setPointer(match, MATCH_LAST_TOUCH, taker);
	ASSERT_BOOL_EQ(settlePenalty(match, taker, &kick) || kick.saved, false);
	setPointer(match, MATCH_LAST_TOUCH, keeper);
	ASSERT_BOOL_EQ(settlePenalty(match, taker, &kick), false);
	setPointer(match, MATCH_LAST_TOUCH, taker); // the rebound
	match[MATCH_CLOCK] = SETTLED_AFTER;
	ASSERT_BOOL_EQ(settlePenalty(match, taker, &kick) && kick.saved && !kick.scored, true);
	statistics[PENALTIES_SCORED] = 1; // in off the keeper
	ASSERT_BOOL_EQ(settlePenalty(match, taker, &kick) && !kick.saved && kick.scored, true);
}

TEST(waits_for_the_games_own_foul) {
	_Alignas(void *) static uint8_t match[MATCH_INCIDENT + sizeof(void *)];
	_Alignas(void *) static uint8_t incident[1024];
	setPointer(match, MATCH_INCIDENT, incident);
	const int32_t never = -1;
	memcpy(match + MATCH_WHISTLE_AT, &never, sizeof never);
	match[MATCH_CLOCK] = 10;
	ASSERT_BOOL_EQ(incidentPending(match), false);
	memset(match + MATCH_WHISTLE_AT, 0, sizeof never);
	match[MATCH_WHISTLE_AT] = 9; // awarded already
	ASSERT_BOOL_EQ(incidentPending(match), false);
	match[MATCH_WHISTLE_AT] = 10; // on the next tick to be played
	ASSERT_BOOL_EQ(incidentPending(match), true);
	match[MATCH_WHISTLE_AT] = 9;
	incident[INCIDENT_REVIEW + 1] = 2;
	ASSERT_BOOL_EQ(incidentPending(match), true);
	incident[INCIDENT_REVIEW + 1] = 0;
	setPointer(incident, INCIDENT_FOULER, match); // advantage
	ASSERT_BOOL_EQ(incidentPending(match), true);
}

TEST(per_match_rows_average_to_the_averages) {
	static const float xg[3] = {0.1F, 0.35F, 0.0F}; // not exact in binary: rounding must not drift
	static const uint8_t goals[3] = {1, 0, 2};
	TestPlayer player;
	_Alignas(void *) uint8_t home[1024] = {0};
	_Alignas(void *) uint8_t away[1024] = {0};
	_Alignas(void *) uint8_t result[160] = {0};
	_Alignas(void *) uint8_t match[MATCH_TEAM_AWAY + sizeof(void *)] = {0};
	uint16_t length = 90;
	memcpy(result + RESULT_MATCH_LENGTH, &length, sizeof length);
	setPointer(match, MATCH_RESULT, result);
	setPointer(match, MATCH_TEAM_HOME, home);
	setPointer(match, MATCH_TEAM_AWAY, away);
	home[TEAM_PLAYER_COUNT] = 1;
	wchar_t directory[MAX_PATH] = {0};
	wchar_t output[MAX_PATH] = {0};
	DWORD size = GetTempPathW(MAX_PATH, directory);
	ASSERT_BOOL_EQ(size > 0 && size + 32 < MAX_PATH, true);
	if (!size || size + 32 >= MAX_PATH) {
		return;
	}
	(void)swprintf(output, MAX_PATH, L"%lsfm24-per-match-%lu.csv", directory, GetCurrentProcessId());
	MatchStatsTotals totals = {0};
	MatchStatsRows rows;
	ASSERT_BOOL_EQ(matchStats_openRows(&rows, output), true);
	for (uint32_t seed = 0; seed < 3; ++seed) {
		setPlayer(&player, 10, goals[seed]);
		memcpy(player.stats + playerValues[V_XG].offset, &xg[seed], sizeof xg[seed]);
		setPointer(home, TEAM_PLAYERS, player.object);
		MatchStatsTotals one = {0};
		ASSERT_BOOL_EQ(matchStats_add(&totals, match) && matchStats_add(&one, match), true);
		ASSERT_BOOL_EQ(rows.players == NULL || matchStats_writeRows(&rows, &one, seed), true);
		matchStats_free(&one);
	}
	ASSERT_BOOL_EQ(matchStats_closeRows(&rows), true);
	ASSERT_BOOL_EQ(matchStats_write(&totals, output), true);
	matchStats_free(&totals);
	static const wchar_t *const suffixes[] = {
		L"-players.csv", L"-teams.csv", L"-players-per-match.csv", L"-teams-per-match.csv"};
	wchar_t paths[4][MAX_PATH];
	for (size_t i = 0; i < 4; ++i) {
		ASSERT_BOOL_EQ(matchStats_siblingPath(output, suffixes[i], paths[i], MAX_PATH), true);
	}
	static const char *const columns[] = {"xg", "goals"};
	for (size_t c = 0; c < 2; ++c) {
		double sum = 0;
		double teamSum = 0;
		for (unsigned seed = 0; seed < 3; ++seed) {
			char prefix[16];
			(void)snprintf(prefix, sizeof prefix, "%u,home,", seed);
			sum += csvValue(paths[2], prefix, columns[c]);
			teamSum += csvValue(paths[3], prefix, columns[c]);
		}
		char fromRows[32];
		char fromTeamRows[32];
		char averaged[32];
		char teamAveraged[32];
		(void)snprintf(fromRows, sizeof fromRows, "%.3f", sum / 3);
		(void)snprintf(fromTeamRows, sizeof fromTeamRows, "%.3f", teamSum / 3);
		(void)snprintf(averaged, sizeof averaged, "%.3f", csvValue(paths[0], "home,", columns[c]));
		(void)snprintf(
			teamAveraged, sizeof teamAveraged, "%.3f", csvValue(paths[1], "home,", columns[c])
		);
		ASSERT_BOOL_EQ(strcmp(fromRows, averaged) == 0, true);
		ASSERT_BOOL_EQ(strcmp(fromTeamRows, teamAveraged) == 0, true);
	}
	(void)DeleteFileW(output);
	for (size_t i = 0; i < 4 && !getenv("FM24_KEEP_TEST_FILES"); ++i) {
		(void)DeleteFileW(paths[i]);
	}
}

TEST(rejects_truncated_statistics_paths) {
	wchar_t output[HARNESS_PATH_LENGTH];
	ASSERT_BOOL_EQ(matchStats_siblingPath(L"match.csv", L"-players.csv", output, HARNESS_PATH_LENGTH), true);
	ASSERT_BOOL_EQ(wcscmp(output, L"match-players.csv") == 0, true);
	wchar_t longPath[HARNESS_PATH_LENGTH];
	wmemset(longPath, L'a', HARNESS_PATH_LENGTH - 1);
	longPath[HARNESS_PATH_LENGTH - 1] = 0;
	ASSERT_BOOL_EQ(matchStats_siblingPath(longPath, L"-players.csv", output, HARNESS_PATH_LENGTH), false);
	longPath[300] = 0;
	ASSERT_BOOL_EQ(matchStats_siblingPath(longPath, L"-players.csv", output, HARNESS_PATH_LENGTH), true);
	ASSERT_BOOL_EQ(wcslen(output) == 312, true);
}

TEST(labels_instruction_runs_in_order) {
	TraceRecord records[] = {
		{.site = SITE_TACTIC_TEAM_INSTRUCTIONS},
		{.site = SITE_TACTIC_TEAM_INSTRUCTIONS},
		{.site = SITE_TACTIC_TEAM_INSTRUCTIONS},
		{.site = SITE_TACTIC_MENTALITY},
		{.site = SITE_TACTIC_TEAM_INSTRUCTIONS},
	};
	char *paths[] = {"1ac77d5>1b6f34b>1a8971a"};
	Serialised serialised = {.records = records, .recordCount = 5, .paths = paths, .pathCount = 1};
	PeopleIndex people = {0};
	FieldLabel *labels = labels_compute(&serialised, &people);
	ASSERT_BOOL_EQ(labels != NULL, true);
	if (!labels) {
		return;
	}
	ASSERT_INT_EQ((int)labels[0].flagWord, 0);
	ASSERT_INT_EQ((int)labels[1].flagWord, 1);
	ASSERT_INT_EQ((int)labels[2].flagWord, 2);
	ASSERT_INT_EQ((int)labels[4].flagWord, 0);
	ASSERT_BOOL_EQ(
		strcmp(labels[2].name, "home.manager.tactic.plan[0].team_instructions[2]") == 0, true
	);
	free(labels);
}

TEST(labels_epic_plan_sites) {
	uint64_t role = 1; // goalkeeper
	TraceRecord records[] = {
		{.site = SITE_EPIC_TACTIC_MENTALITY},
		{.site = SITE_EPIC_TACTIC_TEAM_INSTRUCTIONS},
		{.site = SITE_EPIC_TACTIC_SLOT_POSITION},
		{.site = SITE_EPIC_TACTIC_SLOT_ROLE},
		{.site = SITE_EPIC_TACTIC_INSTRUCTIONS_ROLE, .length = 8},
	};
	char *paths[] = {"1ac77d5>1b6f34b>1a8971a"};
	Serialised serialised = {.records = records, .recordCount = 5, .paths = paths, .pathCount = 1};
	serialised.bytes.data = (uint8_t *)&role;
	PeopleIndex people = {0};
	timestamp = GAME_PE_TIMESTAMP_EPIC;
	FieldLabel *labels = labels_compute(&serialised, &people);
	timestamp = GAME_PE_TIMESTAMP_STEAM;
	ASSERT_BOOL_EQ(labels != NULL, true);
	if (!labels) {
		return;
	}
	static const char *const names[] = {
		"home.manager.tactic.plan[0].mentality",
		"home.manager.tactic.plan[0].team_instructions[0]",
		"home.manager.tactic.plan[0].slot[0].position",
		"home.manager.tactic.plan[0].slot[0].role",
		"home.manager.tactic.plan[0].slot[0].player_instructions[goalkeeper]",
	};
	for (size_t i = 0; i < 5; ++i) {
		ASSERT_BOOL_EQ(strcmp(labels[i].name, names[i]) == 0, true);
	}
	free(labels);
}

TEST(labels_staff_attributes_byte_by_byte) {
	uint8_t bytes[4 + STAFF_ATTRIBUTE_COUNT] = {0};
	for (size_t k = 0; k < STAFF_ATTRIBUTE_COUNT; ++k) {
		bytes[4 + k] = (uint8_t)(k + 1);
	}
	TraceRecord records[] = {
		{.site = SITE_BACKROOM_FIRST, .offset = 0, .length = 4},
		{.site = SITE_STAFF_ATTRIBUTES, .offset = 4, .length = STAFF_ATTRIBUTE_COUNT},
	};
	char *paths[] = {"1ac77d5>1b6f51f>1ae992a"};
	Serialised serialised = {
		.bytes = {.data = bytes, .length = sizeof bytes},
		.records = records,
		.recordCount = 2,
		.paths = paths,
		.pathCount = 1,
	};
	PeopleIndex people = {0};
	FieldLabel *labels = labels_compute(&serialised, &people);
	ASSERT_BOOL_EQ(labels != NULL, true);
	if (!labels) {
		return;
	}
	ASSERT_BOOL_EQ(labels[1].staffAttributes, true);
	ASSERT_BOOL_EQ(strcmp(labels[1].name, "home.backroom[0].attributes") == 0, true);
	wchar_t directory[MAX_PATH] = {0};
	wchar_t path[MAX_PATH] = {0};
	DWORD length = GetTempPathW(MAX_PATH, directory);
	ASSERT_BOOL_EQ(length > 0 && length < MAX_PATH, true);
	ASSERT_BOOL_EQ(length && length < MAX_PATH && GetTempFileNameW(directory, L"fma", 0, path), true);
	FILE *file = path[0] ? _wfopen(path, L"w+b") : NULL;
	ASSERT_BOOL_EQ(file != NULL, true);
	if (file) {
		ASSERT_INT_EQ((int)writeField(file, &serialised, labels, 1, SIZE_MAX, false), 1);
		ASSERT_INT_EQ(fseek(file, 0, SEEK_SET), 0);
		char line[256];
		size_t fields = 0;
		while (fgets(line, sizeof line, file)) {
			if (fields == 0) {
				ASSERT_BOOL_EQ(
					strstr(
						line, "\"name\": \"home.backroom[0].attributes.tactical_attacking\", \"u8\": 1}"
					) != NULL,
					true
				);
			}
			if (fields == STAFF_ATTRIBUTE_COUNT - 1) {
				ASSERT_BOOL_EQ(
					strstr(line, ".attributes.coaching_set_pieces\", \"u8\": 52}") != NULL, true
				);
			}
			++fields;
		}
		ASSERT_INT_EQ((int)fields, STAFF_ATTRIBUTE_COUNT);
		(void)fclose(file);
	}
	if (path[0]) {
		(void)DeleteFileW(path);
	}
	free(labels);
}

TEST(labels_weather_and_venue_fields) {
	TraceRecord records[] = {
		{.site = 0x1A7BED3, .path = 0},                      // match header: kickoff weather follows
		{.site = 0x1A7BEE9, .path = 0},                      // MATCH_BASE+0x6b0
		{.site = 0x1A7BEFF, .path = 0},                      // MATCH_BASE+0x6b1
		{.site = 0x1A7BF2B, .path = 0},                      // MATCH_BASE+0x6b3: unknown
		{.site = 0x43CC643, .path = 0},                      // first weather change's type
		{.site = 0x43CC656, .path = 0},                      //   its wind
		{.site = 0x43CC669, .path = 0},                      //   its temperature
		{.site = SITE_WEATHER_CHANGE_TIME, .path = 0},       //   and its time
		{.site = 0x43CC669, .path = 0},                      // second change's temperature
		{.site = 0x1A8EB7E, .path = 1},                      // venue: the pitch length names the block
		{.site = SITE_PITCH_WIDTH, .path = 1},               //
		{.site = 0x1A8EC6C, .path = 1},                      // second landmark coordinate
		{.site = 0x456AA30, .path = 1},                      // fn_456a9d0+0x158
		{.site = 0x456AAAA, .path = 1},                      // fn_456a9d0+0x17c
		{.site = 0x456AABD, .path = 1},                      // fn_456a9d0+0x12
		{.site = 0x45844E1, .path = 1},                      // fn_45844b0+0x7
		{.site = 0x456AC96, .path = 1},                      // fn_456a9d0+0x10c
		{.site = 0x456ADB4, .path = 1},                      // fn_456a9d0+0x140
		{.site = 0x43D0774, .caller = 0x43D0256, .path = 1}, // the unnamed first section array
		{.site = 0x43D0774, .caller = SITE_OCCUPANCY_CALLER, .path = 1},
		{.site = SITE_TEXT, .caller = SITE_STADIUM_NAME_CALLER, .path = 1},
		{.site = 0x11758B46, .path = 2}, // fixture_extra: attendance names the block
		{.site = SITE_FIXTURE_EXTRA_AWAY_FANS, .path = 2},
	};
	char *paths[] = {"1ac76fb", "1ac778c", "1ac77c2"};
	Serialised serialised = {
		.records = records,
		.recordCount = sizeof records / sizeof records[0],
		.paths = paths,
		.pathCount = 3,
	};
	PeopleIndex people = {0};
	FieldLabel *labels = labels_compute(&serialised, &people);
	ASSERT_BOOL_EQ(labels != NULL, true);
	if (!labels) {
		return;
	}
	static const char *const expected[] = {
		"match",
		"match.weather.wind",
		"match.weather.type",
		"",
		"match.weather.change[0].type",
		"match.weather.change[0].wind",
		"match.weather.change[0].temperature",
		"match.weather.change[0].time",
		"match.weather.change[1].temperature",
		"venue",
		"venue.pitch.width",
		"venue.pitch.centre_spot.y",
		"venue.attendance",
		"venue.undersoil_heating",
		"venue.altitude",
		"venue.stand[0].flags",
		"venue.stand[0].model[0]",
		"venue.stand[5].model[1]",
		"",
		"venue.section[1].occupancy",
		"venue.stadium.name",
		"fixture_extra",
		"fixture_extra.away_fans",
	};
	for (size_t i = 0; i < sizeof expected / sizeof expected[0]; ++i) {
		ASSERT_BOOL_EQ(strcmp(labels[i].name, expected[i]) == 0, true);
	}
	ASSERT_INT_EQ((int)labels[15].flags, FLAGS_STAND);
	ASSERT_BOOL_EQ(strcmp(labels_flagName(&labels[15], 3), "tunnel") == 0, true);
	free(labels);
}

TEST(labels_official_ratings) {
	TraceRecord records[] = {
		{.site = SITE_OFFICIAL_ALLOWING_FLOW, .path = 0}, // names the block
		{.site = SITE_OFFICIAL_DISCIPLINE, .path = 0},
		{.site = SITE_OFFICIAL_IMPORTANT_MATCHES, .path = 0},
		{.site = SITE_OFFICIAL_REFEREEING, .path = 0},
		{.site = SITE_OFFICIAL_RUNNING_LINE, .path = 0},
		{.site = SITE_OFFICIAL_TIME_KEEPING, .path = 0},
		{.site = SITE_OFFICIAL_ALLOWING_FLOW, .path = 1},
		{.site = SITE_OFFICIAL_TIME_KEEPING, .path = 1},
	};
	char *paths[] = {"1ac7719", "1ac7775"};
	Serialised serialised = {
		.records = records,
		.recordCount = sizeof records / sizeof records[0],
		.paths = paths,
		.pathCount = 2,
	};
	PeopleIndex people = {0};
	FieldLabel *labels = labels_compute(&serialised, &people);
	ASSERT_BOOL_EQ(labels != NULL, true);
	if (!labels) {
		return;
	}
	static const char *const expected[] = {
		"official[0]",
		"official[0].discipline",
		"official[0].important_matches",
		"official[0].refereeing",
		"official[0].running_line",
		"official[0].time_keeping",
		"referee",
		"referee.time_keeping",
	};
	for (size_t i = 0; i < sizeof expected / sizeof expected[0]; ++i) {
		ASSERT_BOOL_EQ(strcmp(labels[i].name, expected[i]) == 0, true);
	}
	free(labels);
}

TEST(labels_match_focus) {
	TraceRecord records[] = {
		{.site = SITE_BACKROOM_FIRST},
		{.site = SITE_STAFF_FOCUS_COUNT},
		{.site = SITE_STAFF_FOCUS_CODE},
		{.site = SITE_STAFF_FOCUS_CODE},
		{.site = SITE_STAFF_FOCUS_CODE},
	};
	char *paths[] = {"1ac77e8>1b6f34b>1ae992a"};
	Serialised serialised = {
		.records = records,
		.recordCount = sizeof records / sizeof records[0],
		.paths = paths,
		.pathCount = 1,
	};
	PeopleIndex people = {0};
	FieldLabel *labels = labels_compute(&serialised, &people);
	ASSERT_BOOL_EQ(labels != NULL, true);
	if (!labels) {
		return;
	}
	static const char *const expected[] = {
		"away.manager",
		"away.manager.match_focus.count",
		"away.manager.match_focus.code[0]",
		"away.manager.match_focus.code[1]",
		"away.manager.match_focus.code[2]",
	};
	for (size_t i = 0; i < sizeof expected / sizeof expected[0]; ++i) {
		ASSERT_BOOL_EQ(strcmp(labels[i].name, expected[i]) == 0, true);
	}
	free(labels);
}

TEST(labels_set_piece_familiarity) {
	TraceRecord records[] = {
		{.site = SITE_FAMILIARITY_CORNER_DEFEND, .path = 0}, // the unused single routine
		{.site = SITE_FAMILIARITY_CORNER_DEFEND, .path = 1},
		{.site = SITE_FAMILIARITY_CORNER_DEFEND, .path = 1},
		{.site = SITE_FAMILIARITY_CORNER_ATTACK, .path = 2}, // through a .arch thunk
		{.site = SITE_FAMILIARITY_CORNER_ATTACK, .path = 3}, // the other side starts again
		{.site = 0x1A84524, .path = 4},                      // MATCH_STAFF+0x50
		{.site = SITE_FAMILIARITY_CORNER_ATTACK, .path = 5}, // a backroom entry's isn't named
	};
	char *paths[] = {
		"1ac77d5>1b6f34b>1ae9d5f>1a8974b>1ba240f",
		"1ac77d5>1b6f34b>1ae9d5f>1a8974b>1ba24de",
		"1ac77d5>1b6f34b>1ae9d5f>1a8974b>1ba27ac>11dd67d5",
		"1ac77e8>1b6f34b>1ae9d5f>1a8974b>1ba27ac>11dd67d5",
		"1ac77e8>1b6f34b>1ae992a",
		"1ac77e8>1b6f51f>1ae9d5f>1a8974b>1ba27ac>11dd67d5",
	};
	Serialised serialised = {
		.records = records,
		.recordCount = sizeof records / sizeof records[0],
		.paths = paths,
		.pathCount = sizeof paths / sizeof paths[0],
	};
	PeopleIndex people = {0};
	FieldLabel *labels = labels_compute(&serialised, &people);
	ASSERT_BOOL_EQ(labels != NULL, true);
	if (!labels) {
		return;
	}
	static const char *const expected[] = {
		"home.manager.tactic.set_pieces",
		"home.manager.tactic.set_pieces.corner_defend[0].familiarity",
		"home.manager.tactic.set_pieces.corner_defend[1].familiarity",
		"home.manager.tactic.set_pieces.corner_attack[0].familiarity",
		"away.manager.tactic.set_pieces.corner_attack[0].familiarity",
		"away.manager.set_piece_familiarity",
		"away.backroom[-1].tactic.set_pieces",
	};
	for (size_t i = 0; i < sizeof expected / sizeof expected[0]; ++i) {
		ASSERT_BOOL_EQ(strcmp(labels[i].name, expected[i]) == 0, true);
	}
	free(labels);
}

TEST(labels_tactical_familiarity) {
	TraceRecord records[] = {
		{.site = SITE_PLAYER_FIRST},
		{.site = SITE_FAMILIARITY_VERSION},
		{.site = SITE_FAMILIARITY_ROLE_COUNT},
		{.site = SITE_FAMILIARITY_ROLE_KEY},
		{.site = SITE_FAMILIARITY_ROLE_POSITIONS},
		{.site = SITE_FAMILIARITY_ROLE_AMOUNT},
		{.site = SITE_FAMILIARITY_COUNT},
		{.site = SITE_FAMILIARITY_SETTING},
		{.site = SITE_FAMILIARITY_AMOUNT},
		{.site = SITE_FAMILIARITY_SETTING},
		{.site = SITE_FAMILIARITY_AMOUNT},
		{.site = SITE_FAMILIARITY_COUNT},
		{.site = SITE_FAMILIARITY_COUNT},
		{.site = SITE_FAMILIARITY_SETTING},
	};
	char *paths[] = {"1ac77d5>1b6f456>1a808b0"};
	Serialised serialised = {
		.records = records,
		.recordCount = sizeof records / sizeof records[0],
		.paths = paths,
		.pathCount = 1,
	};
	PeopleIndex people = {0};
	FieldLabel *labels = labels_compute(&serialised, &people);
	ASSERT_BOOL_EQ(labels != NULL, true);
	if (!labels) {
		return;
	}
	static const char *const expected[] = {
		"home.player[0]",
		"home.player[0].tactical_familiarity.version",
		"home.player[0].tactical_familiarity.position_role_duty.count",
		"home.player[0].tactical_familiarity.position_role_duty[0].key",
		"home.player[0].tactical_familiarity.position_role_duty[0].positions",
		"home.player[0].tactical_familiarity.position_role_duty[0].amount",
		"home.player[0].tactical_familiarity.mentality.count",
		"home.player[0].tactical_familiarity.mentality[0].setting",
		"home.player[0].tactical_familiarity.mentality[0].amount",
		"home.player[0].tactical_familiarity.mentality[1].setting",
		"home.player[0].tactical_familiarity.mentality[1].amount",
		"home.player[0].tactical_familiarity.passing_style.count",
		"home.player[0].tactical_familiarity.creative_freedom.count",
		"home.player[0].tactical_familiarity.creative_freedom[0].setting",
	};
	for (size_t i = 0; i < sizeof expected / sizeof expected[0]; ++i) {
		ASSERT_BOOL_EQ(strcmp(labels[i].name, expected[i]) == 0, true);
	}
	free(labels);
}

TEST(notes_each_players_starting_slot) {
	uint8_t bytes[24] = {0};
	uint32_t positions[2] = {1, 16 | 1U << 21}; // GK; DC, right of a pair
	uint64_t roles[2] = {1 | 1ULL << 21, 1ULL << 24 | 1ULL << 22};
	memcpy(bytes, &positions[0], 4);
	memcpy(bytes + 4, &roles[0], 8);
	memcpy(bytes + 12, &positions[1], 4);
	memcpy(bytes + 16, &roles[1], 8);
	TraceRecord records[17] = {
		{.site = SITE_TACTIC_MENTALITY, .length = 1},
		{.site = SITE_TACTIC_SLOT_POSITION, .offset = 0, .length = 4},
		{.site = SITE_TACTIC_SLOT_ROLE, .offset = 4, .length = 8},
		{.site = SITE_TACTIC_SLOT_POSITION, .offset = 12, .length = 4},
		{.site = SITE_TACTIC_SLOT_ROLE, .offset = 16, .length = 8},
	};
	for (size_t i = 5; i < 17; ++i) {
		records[i] = (TraceRecord){.site = SITE_PLAYER_FIRST, .path = 1};
	}
	char *paths[] = {"1ac77d5>1b6f34b>1a8971a", "1ac77d5>1b6f456>1a808b0"};
	Serialised serialised = {.bytes = {.data = bytes, .length = sizeof bytes},
		.records = records,
		.recordCount = 17,
		.paths = paths,
		.pathCount = 2};
	PeopleIndex people = {0};
	FieldLabel *labels = labels_compute(&serialised, &people);
	ASSERT_BOOL_EQ(labels != NULL, true);
	if (!labels) {
		return;
	}
	ASSERT_BOOL_EQ(labels[1].slot[0] == 0 && labels[4].slot[0] == 0, true);
	ASSERT_BOOL_EQ(strcmp(labels[5].slot, "GK, goalkeeper, defend") == 0, true);
	ASSERT_BOOL_EQ(strcmp(labels[6].slot, "DC right, ball_playing_defender, support") == 0, true);
	ASSERT_BOOL_EQ(labels[7].slot[0] == 0, true); // slot 2 is not in the plan
	ASSERT_BOOL_EQ(strcmp(labels[16].slot, "sub") == 0, true);
	free(labels);
}

TEST(only_merges_valid_utf8_text) {
	static const char *const valid[] = {
		"text",
		"\xC2\xA0",
		"\xDF\xBF",
		"\xE0\xA0\x80",
		"\xED\x9F\xBF",
		"\xF0\x90\x80\x80",
		"\xF4\x8F\xBF\xBF",
	};
	static const char *const invalid[] = {
		"\x01",
		"\x7F",
		"\x80",
		"\xC0\xAF",
		"\xC1\xBF",
		"\xC2",
		"\xE0\x80\xAF",
		"\xED\xA0\x80",
		"\xF0\x80\x80\xAF",
		"\xF4\x90\x80\x80",
		"\xF5\x80\x80\x80",
		"\xFF",
	};
	for (size_t i = 0; i < sizeof valid / sizeof valid[0]; ++i) {
		ASSERT_BOOL_EQ(isText((const uint8_t *)valid[i], strlen(valid[i])), true);
	}
	for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
		ASSERT_BOOL_EQ(isText((const uint8_t *)invalid[i], strlen(invalid[i])), false);
	}
}

void registerDllTests(void) {
	test_run(
		"DLL reports trace allocation failures and restores its hook",
		test_reports_trace_allocation_failures
	);
	test_run(
		"DLL only traces setup serialisations whose records are used",
		test_only_traces_setup_round_trips
	);
	test_run(
		"DLL drops only the replaced team's edits and reports failures",
		test_drops_only_replaced_team_edits
	);
	test_run(
		"DLL swaps either or both teams and restores game state",
		test_swaps_either_or_both_teams_and_restores_game_state
	);
	test_run(
		"DLL copies either team's block over the other's", test_copies_either_team_block_over_the_other
	);
	test_run(
		"DLL builds a team playing itself against the fixture's opponent",
		test_builds_a_team_playing_itself_against_the_fixtures_opponent
	);
	test_run("DLL writes both team overrides", test_writes_both_team_overrides);
	test_run("DLL interns call chains without repeated text formatting", test_interns_numeric_paths);
	test_run(
		"DLL rejects incomplete or invalid serialisation traces", test_rejects_incomplete_traces
	);
	test_run(
		"DLL skips tracing and alignment for unedited builds", test_skips_tracing_unedited_builds
	);
	test_run(
		"DLL merges resized edits without parsing unchanged layouts",
		test_merges_resized_edits_with_the_same_layout
	);
	test_run("DLL rejects edits that cannot be aligned", test_rejects_unplaceable_edits);
	test_run(
		"DLL statistics follow players across changed line-ups",
		test_keeps_statistics_with_player_identity
	);
	test_run("DLL rejects truncated detailed-report paths", test_rejects_truncated_statistics_paths);
	test_run("DLL numbers instruction runs consistently", test_labels_instruction_runs_in_order);
	test_run("DLL names the Epic build's tactic plan fields", test_labels_epic_plan_sites);
	test_run(
		"DLL exports staff attributes as one named u8 each", test_labels_staff_attributes_byte_by_byte
	);
	test_run("DLL names weather, venue and attendance fields", test_labels_weather_and_venue_fields);
	test_run("DLL names the officials' ratings", test_labels_official_ratings);
	test_run("DLL names the managers' match focus", test_labels_match_focus);
	test_run("DLL names set-piece routine familiarity", test_labels_set_piece_familiarity);
	test_run("DLL names the players' tactical familiarity", test_labels_tactical_familiarity);
	test_run("DLL only exports valid UTF-8 as JSON text", test_only_merges_valid_utf8_text);
	test_run("DLL notes each player's starting slot", test_notes_each_players_starting_slot);
	test_run(
		"DLL splices one side and its fixture reference into another match",
		test_splices_one_side_and_its_fixture_reference_into_another_match
	);
	test_run("DLL records shootout kicks", test_records_shootout_kicks);
	test_run("DLL settles penalties in a match", test_settles_penalties_in_a_match);
	test_run("DLL waits for the game's own foul", test_waits_for_the_games_own_foul);
	test_run("DLL per-match rows average to the averages", test_per_match_rows_average_to_the_averages);
	buffer_free(&engineOutput);
}
