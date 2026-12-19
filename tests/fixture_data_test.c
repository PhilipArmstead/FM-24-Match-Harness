// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "fixture_data.h"
#include "json_reader.h"
#include "match_config.h"
#include "test.h"
#include "tests.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


static const char *baselinePath;

static bool append(ByteBuffer *out, const char *format, ...) {
	char text[2048];
	va_list arguments;
	va_start(arguments, format);
	int length = vsnprintf(text, sizeof text, format, arguments);
	va_end(arguments);
	return length >= 0 && (size_t)length < sizeof text && buffer_append(out, text, (size_t)length);
}

static void makeConfig(
	ByteBuffer *out,
	bool labelled,
	bool swapControl,
	const char *source,
	const FixturePlayerEdits *edits
) {
	ASSERT_BOOL_EQ(
		append(
			out,
			"{\"format\":\"fm24-match-config/1\",\"fields\":["
			"{\"name\":\"fixture\",\"u8\":24},{\"str\":\"Friendly\"},"
			"{\"name\":\"venue\",\"u32\":0},{\"str\":\"Villa Park\"},"
			"{\"name\":\"official[0]\",\"u8\":0},"
			"{\"name\":\"referee\",\"u8\":8},{\"str\":\"Aimee\"},{\"str\":\"Keir\"},"
			"{\"str\":\"Aimee Keir\"}"
		),
		true
	);
	static const unsigned positions[11] = {
		1,
		2097168,
		1048704,
		1048592,
		4,
		4096,
		2113536,
		2097280,
		8,
		1064960,
		2048,
	};
	static const unsigned long long roles[11] = {
		2101248,
		18874368,
		4194320,
		18874368,
		8388612,
		138412032,
		2151677952,
		4194320,
		8388612,
		8390656,
		142606336,
	};
	for (unsigned side = 0; side < 2; ++side) {
		const char *name = side ? "away" : "home";
		ASSERT_BOOL_EQ(
			append(
				out,
				",{\"name\":\"%s.team\",\"u8\":2},{\"str\":\"%s\"},"
				"{\"name\":\"%s.manager\",\"u32\":%u},"
				"{\"name\":\"%s.manager.tactic.plan[0]\",\"u8\":34},{\"str\":\"Custom 4-2-2-2\"},"
				"{\"name\":\"%s.manager.tactic.plan[0].mentality\",\"u8\":6}",
				name,
				side ? "Bristol City" : "Aston Villa",
				name,
				(side == (unsigned)swapControl) ? 135942U : 81920U,
				name,
				name
			),
			true
		);
		for (unsigned i = 0; i < 11; ++i) {
			ASSERT_BOOL_EQ(
				append(
					out,
					",{\"name\":\"%s.manager.tactic.plan[0].slot[%u].position\","
					"\"flags\":[\"deliberately wrong\"],\"u32\":%u},"
					"{\"name\":\"%s.manager.tactic.plan[0].slot[%u].role\",\"u64\":%llu}",
					name,
					i,
					positions[i],
					name,
					i,
					roles[i]
				),
				true
			);
		}
		ASSERT_BOOL_EQ(append(out, ",{\"name\":\"%s.player_count\",\"u8\":12}", name), true);
		for (unsigned i = 0; i < 12; ++i) {
			unsigned flags = edits ? edits->players[side][i] : 0;
			ASSERT_BOOL_EQ(
				append(
					out,
					",{\"name\":\"%s.player[%u]\"%s,\"u8\":255},"
					"{\"name\":\"%s.player[%u].ratings\",\"u8map\":{",
					name,
					i,
					// player[0] has no note; the others are named by it, as after inject-player.
					i ? ",\"player\":\"Injected player\"" : "",
					name,
					i
				),
				true
			);
			for (unsigned rating = 0; rating < 69; ++rating) {
				ASSERT_BOOL_EQ(append(out, "%s\"r%u\":20", rating ? "," : "", rating), true);
			}
			ASSERT_BOOL_EQ(append(out, "}}"), true);
			static const unsigned values[14] = {
				10000,
				5600,
				5650,
				1,
				26,
				255,
				65396,
				0,
				7750,
				7850,
				7000,
				157,
				157,
				15,
			};
			static const char *const types[14] = {
				"u16",
				"u16",
				"u16",
				"u8",
				"u8",
				"u8",
				"u16",
				"u8",
				"u16",
				"u16",
				"u16",
				"u16",
				"u16",
				"u8",
			};
			for (unsigned field = 0; field < 14; ++field) {
				unsigned value = values[field];
				if ((flags & FIXTURE_MAX_CONDITION) &&
						(field == 2 || (!labelled && (field == 0 || field == 1 || field == 6)))) {
					value = field == 6 ? 0 : 10000;
				}
				if (!labelled && field == 13 && (flags & FIXTURE_MAX_HAPPINESS)) {
					value = 20;
				}
				ASSERT_BOOL_EQ(append(out, ",{\"%s\":%u}", types[field], value), true);
			}
			ASSERT_BOOL_EQ(
				append(
					out,
					",{\"str\":\"Emiliano\"},{\"str\":\"Mart\\u00ednez\"},"
					"{\"str\":\"Emiliano Mart\\u00ednez\"}"
				),
				true
			);
			if (labelled) {
				ASSERT_BOOL_EQ(
					append(
						out,
						",{\"name\":\"%s.player[%u].condition\",\"u16\":%u},"
						"{\"name\":\"%s.player[%u].sharpness[0]\",\"u16\":%u},"
						"{\"name\":\"%s.player[%u].morale\",\"u8\":%u},"
						"{\"name\":\"%s.player[%u].fatigue\",\"u16\":%u}",
						name,
						i,
						flags & FIXTURE_MAX_CONDITION ? 10000U : 9876U,
						name,
						i,
						flags & FIXTURE_MAX_CONDITION ? 10000U : 8125U,
						name,
						i,
						flags & FIXTURE_MAX_HAPPINESS ? 20U : 12U,
						name,
						i,
						flags & FIXTURE_MAX_CONDITION ? 0U : 65535U
					),
					true
				);
			}
		}
	}
	ASSERT_BOOL_EQ(append(out, "]"), true);
	if (source) {
		ASSERT_BOOL_EQ(append(out, ",\"source\":\"%s\"", source), true);
	}
	ASSERT_BOOL_EQ(append(out, "}"), true);
}

static void checkConfig(bool labelled, bool swapControl) {
	ByteBuffer json = {0};
	makeConfig(
		&json, labelled, swapControl, "Aston Villa vs Bristol City, 2023 day 186 19:30, seed 42", NULL
	);
	FixtureData *data = malloc(sizeof *data);
	ASSERT_BOOL_EQ(data != NULL, true);
	if (!data) {
		buffer_free(&json);
		return;
	}
	char error[256] = "";
	bool ok = fixtureData_read(buffer_string(&json), json.length, data, error, sizeof error);
	if (!ok) {
		fprintf(stderr, "%s\n", error);
	}
	ASSERT_BOOL_EQ(ok, true);
	ASSERT_INT_EQ(strcmp(data->teams[0].name, "Aston Villa"), 0);
	ASSERT_INT_EQ(strcmp(data->teams[1].name, "Bristol City"), 0);
	ASSERT_INT_EQ(strcmp(data->teams[0].formation, "4-2-2-2"), 0);
	ASSERT_INT_EQ(strcmp(data->teams[0].tactic, "Custom 4-2-2-2"), 0);
	ASSERT_BOOL_EQ(data->teams[0].lineupKnown, !swapControl);
	ASSERT_BOOL_EQ(data->teams[1].lineupKnown, swapControl);
	ASSERT_INT_EQ(strcmp(data->competition, "Friendly"), 0);
	ASSERT_INT_EQ(strcmp(data->matchType, "Friendly"), 0);
	ASSERT_INT_EQ(strcmp(data->venue, "Villa Park"), 0);
	ASSERT_INT_EQ(strcmp(data->officials[4], "Aimee Keir"), 0);
	ASSERT_INT_EQ(data->officials[0][0], 0);
	ASSERT_INT_EQ(strcmp(data->when, "2023-07-05 19:30"), 0);
	ASSERT_INT_EQ(strcmp(data->teams[0].players[0].name, "Emiliano Mart\xC3\xADnez"), 0);
	ASSERT_INT_EQ(strcmp(data->teams[0].players[1].name, "Injected player"), 0);
	ASSERT_BOOL_EQ(data->teams[0].players[0].condition.known, true);
	ASSERT_BOOL_EQ(data->teams[0].players[0].condition.value == (labelled ? 9876U : 10000U), true);
	ASSERT_BOOL_EQ(data->teams[1].players[11].morale.value == (labelled ? 12U : 15U), true);
	ASSERT_BOOL_EQ(data->teams[0].players[0].sharpness[0].value == (labelled ? 8125U : 5600U), true);
	ASSERT_BOOL_EQ(data->teams[0].players[0].sharpness[1].value == 5650, true);
	ASSERT_BOOL_EQ(data->teams[0].players[0].fatigue.value == (labelled ? 65535U : 65396U), true);
	ASSERT_BOOL_EQ(data->teams[0].players[12].present, false);
	free(data);
	buffer_free(&json);
}

void fixtureTest_config(ByteBuffer *out) {
	makeConfig(out, true, false, "preserve annotations", NULL);
}

TEST(reads_export_dates) {
	static const struct {
		const char *source;
		const char *when;
	} cases[] = {
		{"2024 day 133 08:00", "2024-05-12 08:00"},
		{"2024 day 60 00:00", "2024-02-29 00:00"},
		{"2023 day 60 06:00", "2023-03-01 06:00"},
		{"2024 day 256 23:45", "2024-09-12 23:45"},
		{"2024 day 366 19:30, seed 42", "2024-12-31 19:30"},
		{"2000 day 60 08:00", "2000-02-29 08:00"},
		{"2100 day 60 08:00", "2100-03-01 08:00"},
		{"2023 day 366 08:00", "Invalid export date/time"},
		{"2024 day 0 08:00", "Invalid export date/time"},
		{"0000 day 1 08:00", "Invalid export date/time"},
		{"2024 day 133 24:00", "Invalid export date/time"},
		{"2024 day 133 08:60", "Invalid export date/time"},
		{"2024 day 133 08:00 trailing", "Invalid export date/time"},
		{"2024 day 133 no time", "Invalid export date/time"},
		{"12345 day 133 08:00", "Invalid export date/time"},
		{"2024 day 1 0:0", "2024-01-01 00:00"},
		{"2024 day 999 08:00", "Invalid export date/time"},
		{"2024 day 1000 08:00", "Invalid export date/time"},
		{"2024 day -1 08:00", "Invalid export date/time"},
		{"2024 day +1 08:00", "Invalid export date/time"},
		{"2024 day 1 +1:00", "Invalid export date/time"},
		{"2024 day 1 08:-0", "Invalid export date/time"},
		{"2024 day 1 008:00", "Invalid export date/time"},
		{"2024 day 1 08:000", "Invalid export date/time"},
		{"2024 day 1 08:", "Invalid export date/time"},
		{"2024 day 1 ", "Invalid export date/time"},
		{"2024 day ", "Invalid export date/time"},
		{"Decoded binary fixture (date annotation unavailable)", ""},
		{NULL, ""},
	};
	FixtureData *data = malloc(sizeof *data);
	ASSERT_BOOL_EQ(data != NULL, true);
	if (!data) {
		return;
	}
	for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
		ByteBuffer json = {0};
		makeConfig(&json, false, false, cases[i].source, NULL);
		char error[256] = "";
		ASSERT_BOOL_EQ(
			fixtureData_read(buffer_string(&json), json.length, data, error, sizeof error), true
		);
		ASSERT_INT_EQ(strcmp(data->when, cases[i].when), 0);
		buffer_free(&json);
	}
	free(data);
}

TEST(decodes_tactic_masks) {
	char text[32];
	fixtureData_position(1048704, text, sizeof text);
	ASSERT_INT_EQ(strcmp(text, "DMCL"), 0);
	fixtureData_position(2097168, text, sizeof text);
	ASSERT_INT_EQ(strcmp(text, "DCR"), 0);
	fixtureData_position(0, text, sizeof text);
	ASSERT_INT_EQ(strcmp(text, "Unknown"), 0);
	fixtureData_position(3145744, text, sizeof text);
	ASSERT_INT_EQ(strcmp(text, "Unknown"), 0);
	ASSERT_INT_EQ(strcmp(fixtureData_role(2151677952ULL), "pressing_forward"), 0);
	ASSERT_INT_EQ(strcmp(fixtureData_duty(2151677952ULL), "Support"), 0);
	ASSERT_INT_EQ(strcmp(fixtureData_role((1ULL << 50) | (1ULL << 23)), "segundo_volante"), 0);
	ASSERT_INT_EQ(strcmp(fixtureData_duty((1ULL << 2) | (1ULL << 34)), "Automatic"), 0);
	ASSERT_INT_EQ(strcmp(fixtureData_role(3), "Unknown"), 0);
	ASSERT_INT_EQ(strcmp(fixtureData_duty((1ULL << 21) | (1ULL << 22)), "Unknown"), 0);
}

TEST(rejects_invalid_configs) {
	static const char *const invalid[] = {
		"{}",
		"{\"format\":\"other\",\"fields\":[]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"u8\":256}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"u64\":18446744073709551616}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"u8\":1,\"u16\":1}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[]} trailing",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"str\":\"\\uD800\"}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"str\":\"\\uDC00\"}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"str\":\"raw\nnewline\"}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"u8\":+1}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"u8\":01}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"annotation\":1e}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"annotation\":1.}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"annotation\":1e+}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"annotation\":.5}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"annotation\":-}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"annotation\":00}",
		"{\"format\":0,\"fields\":[]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"source\":}",
		"{\"format\":\"fm24-match-config/1\\u0000suffix\",\"fields\":[]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"u8\\u0000junk\":1}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"hex\":\"+1\"}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"hex\":\"-0\"}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"hex\":\" f\"}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"hex\":\"\\u0000f\"}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"hex\":\"abc\"}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"fields\":[]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"away_team\":4294967296}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"away_team\":-1}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"away_team\":1.0}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"away_team\":1",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"home_team\":4294967296}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"home_team\":-1}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[],\"home_team\":1.0}",
	};
	FixtureData *data = malloc(sizeof *data);
	ASSERT_BOOL_EQ(data != NULL, true);
	if (!data) {
		return;
	}
	for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
		char error[256] = "";
		ByteBuffer bytes = {0};
		ASSERT_BOOL_EQ(
			matchConfig_encode(invalid[i], strlen(invalid[i]), &bytes, NULL, error, sizeof error), false
		);
		ASSERT_BOOL_EQ(error[0], true);
		buffer_free(&bytes);
		error[0] = 0;
		ASSERT_BOOL_EQ(
			fixtureData_read(invalid[i], strlen(invalid[i]), data, error, sizeof error), false
		);
		ASSERT_BOOL_EQ(error[0], true);
	}
	free(data);
}

typedef struct Visited {
	ByteBuffer bytes;
	bool ok;
} Visited;

static void collect(void *context, const ConfigField *field) {
	Visited *visited = context;
	visited->ok = visited->ok && buffer_append(&visited->bytes, field->bytes, field->length);
}

TEST(encodes_and_visits_config_fields) {
	static const char json[] =
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"hex\":\"\"},"
		"{\"u8\":255},{\"u16\":4660},{\"u32\":2309737967},{\"u64\":18446744073709551615},"
		"{\"hex\":\"00ff\"},{\"u8map\":{\"a\":1,\"b\":2}},{\"str\":\"Z\\u00e9\"}],"
		"\"annotation\":[-1,1.25,1e+3,0.5,-0,0e0,-2.5E-3,null,true,false]}";
	static const uint8_t expected[] = {
		255,
		0x34,
		0x12,
		0xef,
		0xcd,
		0xab,
		0x89,
		255,
		255,
		255,
		255,
		255,
		255,
		255,
		255,
		0,
		255,
		1,
		2,
		3,
		0,
		0,
		0,
		'Z',
		0xc3,
		0xa9,
	};
	ByteBuffer bytes = {0};
	char error[256] = "";
	ASSERT_BOOL_EQ(
		matchConfig_encode(json, sizeof json - 1, &bytes, NULL, error, sizeof error), true
	);
	ASSERT_BOOL_EQ(bytes.length == sizeof expected, true);
	if (bytes.length == sizeof expected) {
		ASSERT_INT_EQ(memcmp(bytes.data, expected, sizeof expected), 0);
	}
	Visited visited = {.ok = true};
	ConfigVisitor visitor = {.context = &visited, .field = collect};
	ASSERT_BOOL_EQ(matchConfig_visit(json, sizeof json - 1, &visitor, error, sizeof error), true);
	ASSERT_BOOL_EQ(visited.ok, true);
	ASSERT_BOOL_EQ(visited.bytes.length == bytes.length, true);
	if (bytes.length && visited.bytes.length == bytes.length) {
		ASSERT_INT_EQ(memcmp(visited.bytes.data, bytes.data, bytes.length), 0);
	}
	buffer_free(&bytes);
	buffer_free(&visited.bytes);
}

TEST(encodes_signed_fields) {
	static const char json[] = "{\"format\":\"fm24-match-config/1\",\"fields\":[{\"s8\":-61},"
														 "{\"s8\":50},{\"s8\":-128},{\"s8\":-0},{\"s16\":-1},{\"s16\":32767}]}";
	static const uint8_t expected[] = {0xC3, 0x32, 0x80, 0x00, 0xFF, 0xFF, 0xFF, 0x7F};
	ByteBuffer bytes = {0};
	char error[256] = "";
	ASSERT_BOOL_EQ(
		matchConfig_encode(json, sizeof json - 1, &bytes, NULL, error, sizeof error), true
	);
	ASSERT_BOOL_EQ(bytes.length == sizeof expected, true);
	if (bytes.length == sizeof expected) {
		ASSERT_INT_EQ(memcmp(bytes.data, expected, sizeof expected), 0);
	}
	buffer_free(&bytes);
	static const char *const invalid[] = {"128", "-129", "1.5", "- 1", "-", "\"1\""};
	for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
		char text[128];
		(void)snprintf(
			text, sizeof text, "{\"format\":\"fm24-match-config/1\",\"fields\":[{\"s8\":%s}]}", invalid[i]
		);
		ByteBuffer rejected = {0};
		ASSERT_BOOL_EQ(
			matchConfig_encode(text, strlen(text), &rejected, NULL, error, sizeof error), false
		);
		buffer_free(&rejected);
	}
}

TEST(ignores_slot_notes_when_encoding) {
	static const char plain[] = "{\"format\":\"fm24-match-config/1\",\"fields\":["
															"{\"name\":\"home.player[0]\",\"player\":\"Keeper\",\"u8\":255},"
															"{\"u16\":7}]}";
	static const char noted[] = "{\"format\":\"fm24-match-config/1\",\"fields\":["
															"{\"name\":\"home.player[0]\",\"player\":\"Keeper\","
															"\"slot\":\"GK, goalkeeper, defend\",\"u8\":255},"
															"{\"u16\":7}]}";
	ByteBuffer a = {0};
	ByteBuffer b = {0};
	char error[256] = "";
	ASSERT_BOOL_EQ(matchConfig_encode(plain, sizeof plain - 1, &a, NULL, error, sizeof error), true);
	ASSERT_BOOL_EQ(matchConfig_encode(noted, sizeof noted - 1, &b, NULL, error, sizeof error), true);
	ASSERT_BOOL_EQ(a.length == 3 && b.length == a.length, true);
	if (a.length == b.length) {
		ASSERT_INT_EQ(memcmp(a.data, b.data, a.length), 0);
	}
	buffer_free(&a);
	buffer_free(&b);
}

TEST(validates_json_strings_and_skipped_values) {
	static const char *const invalid[] = {
		"\"\\u+041\"",
		"\"\\u 041\"",
		"\"\\u-000\"",
		"\"\\u000g\"",
		"\"\\uD800\\u0041\"",
		"\"\\q\"",
		"\"truncated\\",
		"\"\x80\"",
		"\"\xC0\x80\"",
		"\"\xC1\xBF\"",
		"\"\xE0\x80\x80\"",
		"\"\xED\xA0\x80\"",
		"\"\xF0\x80\x80\x80\"",
		"\"\xF4\x90\x80\x80\"",
		"\"\xF5\x80\x80\x80\"",
		"\"\xE2\x82\"",
		"\"\xC2!\"",
	};
	for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
		JsonReader reader;
		ByteBuffer text = {0};
		jsonReader_init(&reader, invalid[i], strlen(invalid[i]));
		ASSERT_BOOL_EQ(jsonReader_readString(&reader, &text), false);
		ASSERT_BOOL_EQ(reader.error[0] != 0, true);
		jsonReader_init(&reader, invalid[i], strlen(invalid[i]));
		ASSERT_BOOL_EQ(jsonReader_skipValue(&reader), false);
		ASSERT_BOOL_EQ(reader.error[0] != 0, true);
		buffer_free(&text);
	}
	static const char json[] = "\"plain\\n\\u0000\\u00e9\\uD83D\\uDE00\xF4\x8F\xBF\xBF\"";
	static const uint8_t expected[] = {
		'p',
		'l',
		'a',
		'i',
		'n',
		'\n',
		0,
		0xc3,
		0xa9,
		0xf0,
		0x9f,
		0x98,
		0x80,
		0xf4,
		0x8f,
		0xbf,
		0xbf,
	};
	JsonReader reader;
	ByteBuffer text = {0};
	jsonReader_init(&reader, json, sizeof json - 1);
	ASSERT_BOOL_EQ(jsonReader_readString(&reader, &text), true);
	ASSERT_BOOL_EQ(text.length == sizeof expected, true);
	if (text.length == sizeof expected) {
		ASSERT_INT_EQ(memcmp(text.data, expected, sizeof expected), 0);
	}
	buffer_free(&text);
	static const char annotation[] =
		"{\"ignored\":[18446744073709551616,"
		"12345678901234567890123456789012345678901234567890123456789012345678901234567890,"
		"-123456789012345678901234567890.5e+1234567890,{\"\\u0000\":\"skip\\uD83D\\uDE00\"}]}";
	jsonReader_init(&reader, annotation, sizeof annotation - 1);
	ASSERT_BOOL_EQ(jsonReader_skipValue(&reader), true);
	ASSERT_BOOL_EQ(reader.position == reader.end, true);
	for (size_t i = 0; i < sizeof json - 2; ++i) {
		jsonReader_init(&reader, json, i);
		ASSERT_BOOL_EQ(jsonReader_readString(&reader, NULL), false);
	}
}

TEST(reads_replacement_metadata_during_encoding) {
	static const char *const configs[] = {
		"{\"format\":\"fm24-match-config/1\",\"away_team\":677,\"fields\":[{\"u8\":42}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"u8\":42}],\"away_team\":4294967295}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"u8\":42}]}",
		"{\"format\":\"fm24-match-config/1\",\"home_team\":678,\"fields\":[{\"u8\":42}]}",
		"{\"format\":\"fm24-match-config/"
		"1\",\"home_team\":678,\"fields\":[{\"u8\":42}],\"away_team\":677}",
	};
	static const uint32_t expected[][2] = {{0, 677}, {0, UINT32_MAX}, {0, 0}, {678, 0}, {678, 677}};
	for (size_t i = 0; i < sizeof configs / sizeof configs[0]; ++i) {
		ByteBuffer bytes = {0};
		char error[256] = "";
		uint32_t teams[2] = {123, 456};
		ASSERT_BOOL_EQ(
			matchConfig_encode(configs[i], strlen(configs[i]), &bytes, teams, error, sizeof error), true
		);
		ASSERT_BOOL_EQ(teams[0] == expected[i][0] && teams[1] == expected[i][1], true);
		ASSERT_BOOL_EQ(bytes.length == 1 && bytes.data[0] == 42, true);
		buffer_free(&bytes);
	}
	ByteBuffer bytes = {0};
	char error[256] = "";
	uint32_t teams[2] = {123, 456};
	const char invalid[] = "{\"format\":\"fm24-match-config/1\",\"home_team\":678,\"away_team\":-1}";
	ASSERT_BOOL_EQ(
		matchConfig_encode(invalid, sizeof invalid - 1, &bytes, teams, error, sizeof error), false
	);
	ASSERT_BOOL_EQ(teams[0] == 0 && teams[1] == 0 && error[0] != 0, true);
	buffer_free(&bytes);
}

TEST(reads_baseline_fixture) {
	FILE *file = fopen(baselinePath, "rb");
	ASSERT_BOOL_EQ(file != NULL, true);
	if (!file) {
		return;
	}
	ByteBuffer json = {0};
	char chunk[16384];
	while (!feof(file) && !ferror(file)) {
		size_t length = fread(chunk, 1, sizeof chunk, file);
		ASSERT_BOOL_EQ(buffer_append(&json, chunk, length), true);
	}
	ASSERT_INT_EQ(ferror(file), 0);
	ASSERT_INT_EQ(fclose(file), 0);
	FixtureData *data = malloc(sizeof *data);
	ASSERT_BOOL_EQ(data != NULL, true);
	if (!data) {
		buffer_free(&json);
		return;
	}
	char error[256] = "";
	bool ok = fixtureData_read(buffer_string(&json), json.length, data, error, sizeof error);
	if (!ok) {
		fprintf(stderr, "%s\n", error);
	}
	ASSERT_BOOL_EQ(ok, true);
	ASSERT_INT_EQ(strcmp(data->teams[0].name, "Aston Villa"), 0);
	ASSERT_INT_EQ(strcmp(data->teams[1].name, "Bristol City"), 0);
	ASSERT_BOOL_EQ(data->teams[0].playerCount.value == 26, true);
	ASSERT_BOOL_EQ(data->teams[1].playerCount.value == 21, true);
	ASSERT_BOOL_EQ(data->teams[0].lineupKnown && !data->teams[1].lineupKnown, true);
	ASSERT_INT_EQ(strcmp(data->teams[0].formation, "4-2-2-2"), 0);
	ASSERT_INT_EQ(strcmp(data->teams[1].formation, "4-2-3-1"), 0);
	ASSERT_INT_EQ(strcmp(data->teams[1].tactic, "4-2-3-1 DM AM Wide"), 0);
	ASSERT_INT_EQ(strcmp(data->teams[0].players[9].name, "Moussa Diaby"), 0);
	ASSERT_INT_EQ(strcmp(data->teams[0].players[25].name, "Travis Patterson"), 0);
	ASSERT_BOOL_EQ(data->teams[0].players[0].morale.value == 15, true);
	ASSERT_BOOL_EQ(data->teams[0].players[0].condition.value == 10000, true);
	ASSERT_BOOL_EQ(data->teams[0].players[0].sharpness[0].value == 5600, true);
	ASSERT_BOOL_EQ(data->teams[0].players[0].fatigue.value == 65396, true);
	ASSERT_INT_EQ(strcmp(data->officials[4], "Aimee Keir"), 0);
	ASSERT_INT_EQ(strcmp(data->when, "2023-07-05 19:30"), 0);
	printf(
		"baseline: %s [%s] vs %s [%s], %llu players\n",
		data->teams[0].name,
		data->teams[0].formation,
		data->teams[1].name,
		data->teams[1].formation,
		(unsigned long long)(data->teams[0].playerCount.value + data->teams[1].playerCount.value)
	);
	free(data);
	buffer_free(&json);
}

TEST(reads_unlabelled_config) {
	checkConfig(false, false);
}

TEST(reads_labelled_config) {
	checkConfig(true, false);
}

TEST(reads_swapped_control) {
	checkConfig(true, true);
}

static const char *const venueNames[VENUE_FIELD_COUNT] = {
	"venue.pitch.width",
	"venue",
	"venue.city_longitude",
	"venue.city_latitude",
	"venue.capacity",
	"venue.seating_capacity",
	"venue.home_fans",
	"venue.away_fans",
	"venue.season_ticket_holders",
	"venue.surface",
	"venue.pitch_condition",
};
static const char *const venuePoints[] = {
	"centre_spot",
	"end[0].goal",
	"end[0].post[0]",
	"end[0].post[1]",
	"end[0].corner[0]",
	"end[0].corner[1]",
	"end[0].penalty_spot",
	"end[1].goal",
	"end[1].post[0]",
	"end[1].post[1]",
	"end[1].corner[0]",
	"end[1].corner[1]",
	"end[1].penalty_spot",
};
static const char *const attendanceNames[] = {
	"venue.used_capacity",
	"venue.attendance",
	"fixture.attendance",
	"fixture.away_fans",
	"fixture_extra",
	"fixture_extra.home_fans",
	"fixture_extra.away_fans",
};

static void makeVenue(ByteBuffer *json) {
	ASSERT_BOOL_EQ(
		append(
			json, "{\"format\":\"fm24-match-config/1\",\"home_team\":678,\"away_team\":677,\"fields\":["
		),
		true
	);
	const uint32_t values[] = {
		1116156723,
		1121071923,
		3211914117,
		1112666544,
		42777,
		42000,
		30000,
		2000,
		30000,
		8,
		200,
	};
	for (unsigned i = 0; i < VENUE_FIELD_COUNT; ++i) {
		ASSERT_BOOL_EQ(
			append(
				json,
				"%s{\"u%u\": %u,\"name\":\"%s\",\"note\":\"preserve me\"}",
				i ? "," : "",
				i == VENUE_SURFACE     ? 8
				: i == VENUE_CONDITION ? 16
															 : 32,
				values[i],
				venueNames[i]
			),
			true
		);
	}
	static const char *const fractions[] = {
		"half_width", "half_length", "quarter_width", "quarter_length"};
	for (unsigned i = 0; i < 4; ++i) {
		ASSERT_BOOL_EQ(append(json, ",{\"name\":\"venue.pitch.%s\",\"u32\":123}", fractions[i]), true);
	}
	for (unsigned p = 0; p < 13; ++p) {
		for (unsigned axis = 0; axis < 3; ++axis) {
			ASSERT_BOOL_EQ(
				append(json, ",{\"name\":\"venue.pitch.%s.%c\",\"u32\":123}", venuePoints[p], "xyz"[axis]),
				true
			);
		}
	}
	for (unsigned i = 0; i < 7; ++i) {
		ASSERT_BOOL_EQ(append(json, ",{\"name\":\"%s\",\"u32\":123}", attendanceNames[i]), true);
	}
	for (unsigned side = 0; side < 2; ++side) {
		const char *team = side ? "away" : "home";
		ASSERT_BOOL_EQ(
			append(
				json,
				",{\"name\":\"%s.team\",\"u8\":0},{\"str\":\"Test team\"},"
				"{\"name\":\"%s.player_count\",\"u8\":11}",
				team,
				team
			),
			true
		);
		for (unsigned player = 0; player < 11; ++player) {
			ASSERT_BOOL_EQ(append(json, ",{\"name\":\"%s.player[%u]\",\"u8\":0}", team, player), true);
		}
	}
	ASSERT_BOOL_EQ(
		append(
			json,
			",{\"u32\": 987654321, \"name\":\"unrelated\", \"strange\":{\"keep\":[true,null]}}"
			"],\"source\":\"unchanged source annotation\"}"
		),
		true
	);
}

typedef struct VenueCheck {
	unsigned checked;
} VenueCheck;

static void checkVenueField(void *context, const ConfigField *field) {
	VenueCheck *check = context;
	uint32_t bits = 0;
	if (field->kind != CONFIG_U32) {
		return;
	}
	for (unsigned i = 0; i < 4; ++i) {
		bits |= (uint32_t)field->bytes[i] << (8 * i);
	}
	static const float points[13][3] = {
		{0, 0, 0},
		{0, -55.125f, 0},
		{3.66f, -55.125f, 0},
		{-3.66f, -55.125f, 0},
		{-36.25f, -55.125f, 0},
		{36.25f, -55.125f, 0},
		{0, -(55.125f - 10.97f), 0},
		{0, 55.125f, 0},
		{-3.66f, 55.125f, 0},
		{3.66f, 55.125f, 0},
		{36.25f, 55.125f, 0},
		{-36.25f, 55.125f, 0},
		{0, 55.125f - 10.97f, 0},
	};
	for (unsigned p = 0; p < 13; ++p) {
		for (unsigned axis = 0; axis < 3; ++axis) {
			char name[80];
			(void)snprintf(name, sizeof name, "venue.pitch.%s.%c", venuePoints[p], "xyz"[axis]);
			if (strcmp(name, field->name) == 0) {
				ASSERT_BOOL_EQ(bits == fixtureData_fromFloat(points[p][axis]), true);
				++check->checked;
			}
		}
	}
	static const char *const fractions[] = {"venue.pitch.half_width",
		"venue.pitch.half_length",
		"venue.pitch.quarter_width",
		"venue.pitch.quarter_length"};
	static const float sizes[] = {36.25f, 55.125f, 18.125f, 27.5625f};
	for (unsigned i = 0; i < 4; ++i) {
		if (strcmp(fractions[i], field->name) == 0) {
			ASSERT_BOOL_EQ(bits == fixtureData_fromFloat(sizes[i]), true);
			++check->checked;
		}
	}
	static const uint32_t attendance[] = {42000, 42000, 42000, 2000, 42000, 40000, 2000};
	for (unsigned i = 0; i < 7; ++i) {
		if (strcmp(attendanceNames[i], field->name) == 0) {
			ASSERT_BOOL_EQ(bits == attendance[i], true);
			++check->checked;
		}
	}
}

TEST(edits_venue_and_recomputes_geometry_and_attendance) {
	ByteBuffer json = {0}, edited = {0}, encoded = {0};
	makeVenue(&json);
	FixtureData *data = malloc(sizeof *data);
	ASSERT_BOOL_EQ(data != NULL, true);
	if (!data) {
		buffer_free(&json);
		return;
	}
	char error[256] = "";
	ASSERT_BOOL_EQ(
		fixtureData_read(buffer_string(&json), json.length, data, error, sizeof error), true
	);
	for (unsigned i = 0; i < VENUE_FIELD_COUNT; ++i) {
		ASSERT_BOOL_EQ(data->venueValues[i].known, true);
	}
	ASSERT_BOOL_EQ(
		fixtureData_toFloat((uint32_t)data->venueValues[VENUE_WIDTH].value) == 67.6f, true
	);
	ASSERT_BOOL_EQ(
		fixtureData_toFloat((uint32_t)data->venueValues[VENUE_LENGTH].value) == 105.1f, true
	);
	FixtureNumber *values = data->venueValues;
	values[VENUE_WIDTH].value = fixtureData_fromFloat(72.5f);
	values[VENUE_LENGTH].value = fixtureData_fromFloat(110.25f);
	values[VENUE_LONGITUDE].value = fixtureData_fromFloat(-1.89f);
	values[VENUE_LATITUDE].value = fixtureData_fromFloat(52.486f);
	values[VENUE_CAPACITY].value = 42000;
	values[VENUE_HOME_FANS].value = 40000;
	values[VENUE_SURFACE].value = 1;
	values[VENUE_CONDITION].value = 255;
	ASSERT_BOOL_EQ(
		fixtureData_writeVenue(buffer_string(&json), json.length, values, &edited, error, sizeof error),
		true
	);
	ASSERT_BOOL_EQ(
		strstr(
			buffer_string(&edited),
			"{\"u32\": 987654321, \"name\":\"unrelated\", \"strange\":{\"keep\":[true,null]}}"
		) != NULL,
		true
	);
	ASSERT_BOOL_EQ(strstr(buffer_string(&edited), "\"note\":\"preserve me\"") != NULL, true);
	ASSERT_BOOL_EQ(
		strstr(buffer_string(&edited), "\"source\":\"unchanged source annotation\"") != NULL, true
	);
	VenueCheck check = {0};
	ConfigVisitor visitor = {.context = &check, .field = checkVenueField};
	ASSERT_BOOL_EQ(
		matchConfig_visit(buffer_string(&edited), edited.length, &visitor, error, sizeof error), true
	);
	ASSERT_INT_EQ((int)check.checked, 50);
	ASSERT_BOOL_EQ(
		fixtureData_read(buffer_string(&edited), edited.length, data, error, sizeof error), true
	);
	ASSERT_BOOL_EQ(fixtureData_toFloat((uint32_t)values[VENUE_LONGITUDE].value) == -1.89f, true);
	ASSERT_BOOL_EQ(fixtureData_toFloat((uint32_t)values[VENUE_LATITUDE].value) == 52.486f, true);
	ASSERT_BOOL_EQ(values[VENUE_SURFACE].value == 1 && values[VENUE_CONDITION].value == 255, true);
	uint32_t teams[2];
	ASSERT_BOOL_EQ(
		matchConfig_encode(buffer_string(&edited), edited.length, &encoded, teams, error, sizeof error),
		true
	);
	ASSERT_BOOL_EQ(teams[0] == 678 && teams[1] == 677, true);
	ByteBuffer repeated = {0};
	ASSERT_BOOL_EQ(
		fixtureData_writeVenue(
			buffer_string(&edited), edited.length, values, &repeated, error, sizeof error
		),
		true
	);
	ASSERT_BOOL_EQ(repeated.length == edited.length, true);
	if (repeated.length == edited.length) {
		ASSERT_INT_EQ(memcmp(repeated.data, edited.data, edited.length), 0);
	}
	buffer_free(&repeated);
	free(data);
	buffer_free(&json);
	buffer_free(&edited);
	buffer_free(&encoded);
}

TEST(validates_venue_constraints_and_patch_failures) {
	FixtureNumber values[VENUE_FIELD_COUNT] = {0};
	char error[256] = "";
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), true);
	values[VENUE_CAPACITY] = (FixtureNumber){.value = UINT32_MAX, .known = true};
	values[VENUE_HOME_FANS] = (FixtureNumber){.value = UINT32_MAX, .known = true};
	values[VENUE_AWAY_FANS] = (FixtureNumber){.value = 1, .known = true};
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), false);
	values[VENUE_AWAY_FANS].value = 0;
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), true);
	values[VENUE_CAPACITY].value = 100;
	values[VENUE_HOME_FANS].value = 90;
	values[VENUE_AWAY_FANS].value = 11;
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), false);
	values[VENUE_AWAY_FANS].value = 10;
	values[VENUE_SEATS] = (FixtureNumber){.value = 101, .known = true};
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), false);
	values[VENUE_SEATS].value = 100;
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), true);
	values[VENUE_SURFACE] = (FixtureNumber){.value = 2, .known = true};
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), false);
	values[VENUE_SURFACE].value = 8;
	values[VENUE_CONDITION] = (FixtureNumber){.value = 256, .known = true};
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), false);
	values[VENUE_CONDITION].value = 0;
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), true);
	const float invalid[] = {0, -1, INFINITY, NAN};
	for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
		values[VENUE_WIDTH] =
			(FixtureNumber){.value = fixtureData_fromFloat(invalid[i]), .known = true};
		ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), false);
	}
	values[VENUE_WIDTH].value = fixtureData_fromFloat(68);
	values[VENUE_LONGITUDE] = (FixtureNumber){.value = fixtureData_fromFloat(-180), .known = true};
	values[VENUE_LATITUDE] = (FixtureNumber){.value = fixtureData_fromFloat(90), .known = true};
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), true);
	values[VENUE_LATITUDE].value = fixtureData_fromFloat(90.01f);
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), false);
	values[VENUE_LATITUDE].value = fixtureData_fromFloat(-90);
	values[VENUE_LONGITUDE].value = fixtureData_fromFloat(-180.01f);
	ASSERT_BOOL_EQ(fixtureData_validateVenue(values, error, sizeof error), false);

	memset(values, 0, sizeof values);
	values[VENUE_WIDTH] = (FixtureNumber){.value = fixtureData_fromFloat(68), .known = true};
	static const char *const bad[] = {
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"name\":\"venue.pitch.width\",\"u16\":1}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"u32\":1}]}",
		"{\"format\":\"fm24-match-config/1\",\"fields\":[{\"name\":\"venue.pitch.width\",\"u32\":1}],",
	};
	ByteBuffer out = {0};
	for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
		error[0] = 0;
		ASSERT_BOOL_EQ(
			fixtureData_writeVenue(bad[i], strlen(bad[i]), values, &out, error, sizeof error), false
		);
		ASSERT_BOOL_EQ(out.length == 0 && error[0] != 0, true);
	}
	buffer_free(&out);
}

TEST(edits_only_selected_players_losslessly) {
	FixturePlayerEdits edits = {0};
	ASSERT_BOOL_EQ(fixtureData_hasPlayerEdits(NULL), false);
	ASSERT_BOOL_EQ(fixtureData_hasPlayerEdits(&edits), false);
	edits.players[0][0] = FIXTURE_MAX_HAPPINESS;
	edits.players[0][11] = FIXTURE_MAX_CONDITION;
	edits.players[1][3] = FIXTURE_MAX_HAPPINESS | FIXTURE_MAX_CONDITION;
	ASSERT_BOOL_EQ(fixtureData_hasPlayerEdits(&edits), true);
	for (unsigned labelled = 0; labelled < 2; ++labelled) {
		ByteBuffer json = {0}, expected = {0}, edited = {0}, again = {0}, binary = {0};
		makeConfig(&json, labelled != 0, true, "preserve all annotations", NULL);
		makeConfig(&expected, labelled != 0, true, "preserve all annotations", &edits);
		--json.length;
		--expected.length;
		ASSERT_BOOL_EQ(append(&json, ",\"home_team\":678,\"away_team\":677}\n"), true);
		ASSERT_BOOL_EQ(append(&expected, ",\"home_team\":678,\"away_team\":677}\n"), true);
		char error[256] = "";
		bool ok = fixtureData_writePlayers(
			buffer_string(&json), json.length, &edits, &edited, error, sizeof error
		);
		ASSERT_BOOL_EQ(ok, true);
		ASSERT_BOOL_EQ(edited.length == expected.length, true);
		if (ok && edited.length == expected.length) {
			ASSERT_INT_EQ(memcmp(edited.data, expected.data, edited.length), 0);
		}
		ASSERT_BOOL_EQ(
			fixtureData_writePlayers(
				buffer_string(&edited), edited.length, &edits, &again, error, sizeof error
			),
			true
		);
		ASSERT_BOOL_EQ(again.length == edited.length, true);
		if (again.length == edited.length) {
			ASSERT_INT_EQ(memcmp(again.data, edited.data, edited.length), 0);
		}
		uint32_t teams[2] = {0};
		ASSERT_BOOL_EQ(
			matchConfig_encode(
				buffer_string(&edited), edited.length, &binary, teams, error, sizeof error
			),
			true
		);
		ASSERT_BOOL_EQ(teams[0] == 678 && teams[1] == 677, true);
		FixturePlayerEdits invalid = {0};
		invalid.players[0][12] = FIXTURE_MAX_HAPPINESS;
		ASSERT_BOOL_EQ(
			fixtureData_writePlayers(
				buffer_string(&json), json.length, &invalid, &edited, error, sizeof error
			),
			false
		);
		ASSERT_BOOL_EQ(edited.length == 0 && error[0] != 0, true);
		invalid.players[0][12] = 0;
		invalid.players[0][0] = 128;
		ASSERT_BOOL_EQ(
			fixtureData_writePlayers(
				buffer_string(&json), json.length, &invalid, &edited, error, sizeof error
			),
			false
		);
		if (!labelled) {
			char *ratings = strstr(buffer_string(&json), "home.player[0].ratings");
			char *condition = ratings ? strstr(ratings, "\"u16\":10000") : NULL;
			ASSERT_BOOL_EQ(condition != NULL, true);
			if (condition) {
				condition[2] = '3';
				condition[3] = '2';
				ASSERT_BOOL_EQ(
					fixtureData_writePlayers(
						buffer_string(&json), json.length, &edits, &edited, error, sizeof error
					),
					false
				);
				ASSERT_BOOL_EQ(edited.length == 0 && strstr(error, "Missing") != NULL, true);
			}
		}
		buffer_free(&binary);
		buffer_free(&again);
		buffer_free(&edited);
		buffer_free(&expected);
		buffer_free(&json);
	}
}

// Settings the game's own sub_141BF1030 built for variations of a real plan: team instruction words,
// plan byte +0x18, mentality, then the seven settings.
static const struct {
	uint32_t words[3];
	unsigned byte18;
	unsigned mentality;
	int settings[FIXTURE_FAMILIARITY_CATEGORIES];
} settingVectors[] = {
	{{131072U, 268468736U, 0U}, 2, 6, {16, 10, 5, 0, 5, 15, 8}},
	{{4U, 0U, 0U}, 4, 2, {3, 15, 20, 10, 5, 10, 8}},
	{{65538U, 268468736U, 0U}, 1, 7, {20, 20, 10, 0, 5, 19, 8}},
	{{65536U, 8192U, 64U}, 1, 4, {10, 10, 10, 10, 0, 10, 15}},
	{{131076U, 268502016U, 0U}, 1, 5, {13, 15, 1, 0, 5, 13, 5}},
	{{8U, 268468224U, 0U}, 1, 6, {16, 5, 5, 0, 5, 10, 8}},
	{{65536U, 268470272U, 32U}, 3, 2, {3, 10, 20, 0, 10, 7, 8}},
	{{131072U, 16896U, 32U}, 0, 5, {13, 10, 1, 10, 10, 15, 12}},
	{{131072U, 8704U, 0U}, 1, 2, {3, 10, 1, 10, 5, 15, 15}},
	{{2U, 34816U, 0U}, 3, 7, {20, 20, 15, 10, 5, 8, 8}},
	{{65536U, 69632U, 64U}, 0, 1, {1, 10, 5, 10, 0, 5, 5}},
	{{0U, 268501504U, 0U}, 1, 7, {20, 10, 5, 0, 5, 15, 5}},
	{{65544U, 16896U, 64U}, 3, 1, {1, 5, 20, 10, 0, 15, 12}},
	{{65538U, 268436480U, 64U}, 1, 5, {13, 20, 10, 0, 0, 15, 12}},
	{{131074U, 10240U, 32U}, 1, 7, {20, 20, 1, 10, 10, 8, 16}},
	{{2U, 268503040U, 0U}, 0, 6, {16, 20, 1, 0, 5, 8, 5}},
	{{8U, 67141632U, 64U}, 0, 5, {13, 5, 1, 20, 0, 10, 8}},
	{{2U, 65536U, 64U}, 0, 1, {1, 20, 1, 10, 0, 15, 5}},
	{{8U, 134217728U, 32U}, 0, 4, {10, 5, 1, 10, 10, 10, 10}},
	{{65552U, 134254592U, 0U}, 3, 6, {16, 0, 20, 10, 5, 5, 8}},
	{{65544U, 0U, 64U}, 1, 3, {7, 5, 10, 10, 0, 7, 10}},
	{{65552U, 2048U, 0U}, 2, 1, {1, 0, 15, 10, 5, 5, 6}},
	{{0U, 268500992U, 0U}, 4, 2, {3, 10, 20, 0, 5, 7, 5}},
	{{131072U, 33280U, 0U}, 3, 5, {13, 10, 10, 10, 5, 15, 8}},
	{{16U, 67110912U, 64U}, 3, 1, {1, 0, 15, 20, 0, 5, 6}},
	{{131080U, 134287360U, 0U}, 0, 7, {20, 5, 1, 10, 5, 5, 5}},
	{{131072U, 268502016U, 0U}, 1, 4, {10, 10, 1, 0, 5, 12, 5}},
	{{131088U, 8704U, 0U}, 0, 7, {20, 0, 1, 10, 5, 15, 16}},
	{{2U, 67109888U, 0U}, 2, 2, {3, 20, 10, 20, 5, 15, 8}},
	{{131080U, 134219776U, 64U}, 0, 1, {1, 5, 1, 10, 0, 7, 6}},
	{{65536U, 268472320U, 64U}, 1, 4, {10, 10, 10, 0, 0, 5, 8}},
	{{131080U, 134287360U, 64U}, 3, 3, {7, 5, 10, 10, 0, 5, 5}},
	{{2U, 34816U, 0U}, 3, 4, {10, 20, 15, 10, 5, 8, 8}},
	{{16U, 34816U, 64U}, 1, 4, {10, 0, 5, 10, 0, 5, 8}},
	{{0U, 134234624U, 0U}, 2, 6, {16, 10, 10, 10, 5, 15, 14}},
	{{2U, 67176448U, 64U}, 2, 2, {3, 20, 10, 20, 0, 8, 5}},
	{{131072U, 4096U, 64U}, 4, 1, {1, 10, 15, 10, 0, 5, 6}},
	{{0U, 0U, 64U}, 2, 5, {13, 10, 10, 10, 0, 13, 12}},
	{{131088U, 67125248U, 32U}, 4, 1, {1, 0, 15, 20, 10, 5, 12}},
	{{0U, 67143680U, 0U}, 3, 6, {16, 10, 15, 20, 5, 8, 8}},
	{{2U, 134252544U, 64U}, 4, 4, {10, 20, 20, 10, 0, 8, 8}},
	{{131074U, 67112960U, 0U}, 3, 3, {7, 20, 10, 20, 5, 5, 10}},
	{{2U, 65536U, 0U}, 4, 5, {13, 20, 20, 10, 5, 15, 5}},
	{{131088U, 268435456U, 0U}, 4, 4, {10, 0, 15, 0, 5, 5, 10}},
	{{8U, 4096U, 32U}, 0, 7, {20, 5, 1, 10, 10, 5, 16}},
	{{65544U, 8192U, 0U}, 1, 5, {13, 5, 10, 10, 5, 10, 15}},
	{{65536U, 67108864U, 64U}, 2, 2, {3, 10, 15, 20, 0, 7, 8}},
	{{0U, 512U, 64U}, 3, 3, {7, 10, 15, 10, 0, 15, 10}},
	{{0U, 67110912U, 0U}, 0, 4, {10, 10, 1, 20, 5, 8, 10}},
	{{131072U, 268468736U, 0U}, 0, 3, {7, 10, 1, 0, 5, 15, 8}},
	{{65536U, 512U, 0U}, 4, 7, {20, 10, 20, 10, 5, 15, 16}},
	{{65538U, 4096U, 32U}, 1, 4, {10, 20, 10, 10, 10, 5, 10}},
	{{4U, 134217728U, 64U}, 2, 1, {1, 15, 10, 10, 0, 10, 6}},
	{{0U, 0U, 32U}, 4, 2, {3, 10, 20, 10, 10, 7, 8}},
	{{65536U, 10240U, 0U}, 3, 2, {3, 10, 20, 10, 5, 7, 15}},
	{{0U, 67141632U, 0U}, 0, 6, {16, 10, 1, 20, 5, 15, 8}},
	{{0U, 134234112U, 0U}, 1, 6, {16, 10, 5, 10, 5, 15, 14}},
	{{131080U, 8192U, 0U}, 0, 7, {20, 5, 1, 10, 5, 10, 16}},
	{{0U, 134234112U, 32U}, 4, 7, {20, 10, 20, 10, 10, 15, 16}},
	{{131074U, 67117056U, 0U}, 2, 2, {3, 20, 5, 20, 5, 15, 15}},
	{{131076U, 67112960U, 64U}, 2, 4, {10, 15, 5, 20, 0, 5, 10}},
	{{65536U, 8704U, 0U}, 1, 2, {3, 10, 10, 10, 5, 15, 15}},
	{{131088U, 33792U, 0U}, 1, 3, {7, 0, 1, 10, 5, 12, 8}},
	{{131072U, 4096U, 32U}, 3, 5, {13, 10, 10, 10, 10, 5, 12}},
	{{65536U, 134251520U, 0U}, 0, 7, {20, 10, 5, 10, 5, 15, 8}},
	{{8U, 134219776U, 64U}, 0, 2, {3, 5, 1, 10, 0, 7, 8}},
	{{2U, 8192U, 32U}, 1, 2, {3, 20, 5, 10, 10, 15, 15}},
	{{65536U, 134217728U, 64U}, 3, 3, {7, 10, 20, 10, 0, 7, 10}},
	{{0U, 268503040U, 32U}, 4, 4, {10, 10, 20, 0, 10, 8, 5}},
	{{131080U, 67109376U, 32U}, 3, 5, {13, 5, 10, 20, 10, 15, 12}},
	{{8U, 134218240U, 0U}, 4, 6, {16, 5, 20, 10, 5, 15, 14}},
	{{131072U, 134284288U, 64U}, 0, 4, {10, 10, 1, 10, 0, 12, 5}},
	{{8U, 134219776U, 32U}, 0, 2, {3, 5, 1, 10, 10, 7, 8}},
	{{131088U, 67109888U, 0U}, 1, 5, {13, 0, 1, 20, 5, 12, 12}},
	{{8U, 268437504U, 0U}, 2, 3, {7, 5, 10, 0, 5, 7, 10}},
	{{16U, 0U, 32U}, 3, 1, {1, 0, 15, 10, 10, 5, 6}},
	{{131088U, 67142656U, 32U}, 0, 2, {3, 0, 1, 20, 10, 12, 8}},
	{{131072U, 268451840U, 64U}, 4, 4, {10, 10, 15, 0, 0, 10, 12}},
	{{0U, 67126272U, 64U}, 4, 1, {1, 10, 20, 20, 0, 12, 12}},
	{{8U, 67145728U, 32U}, 1, 6, {16, 5, 5, 20, 10, 5, 8}},
};

TEST(works_out_familiarity_settings_as_the_game) {
	FixtureTeam *team = calloc(1, sizeof *team);
	ASSERT_BOOL_EQ(team != NULL, true);
	if (!team) {
		return;
	}
	int settings[FIXTURE_FAMILIARITY_CATEGORIES];
	ASSERT_BOOL_EQ(fixtureData_familiaritySettings(team, settings), false);
	for (size_t i = 0; i < sizeof settingVectors / sizeof settingVectors[0]; ++i) {
		for (unsigned word = 0; word < 3; ++word) {
			team->instructions[word] = (FixtureNumber){settingVectors[i].words[word], true};
		}
		team->planByte18 = (FixtureNumber){settingVectors[i].byte18, true};
		team->mentality = (FixtureNumber){settingVectors[i].mentality, true};
		ASSERT_BOOL_EQ(fixtureData_familiaritySettings(team, settings), true);
		for (unsigned k = 0; k < FIXTURE_FAMILIARITY_CATEGORIES; ++k) {
			ASSERT_INT_EQ(settings[k], settingVectors[i].settings[k]);
		}
	}
	free(team);
}

// Two Aston Villa players' {setting, amount} entries, read from the game, and the values its tactic
// familiarity panel showed for them against a tactic with settings {16, 5, 10, 20, 10, 15, 5}.
static const struct {
	unsigned count[FIXTURE_FAMILIARITY_CATEGORIES];
	unsigned entries[FIXTURE_FAMILIARITY_CATEGORIES][3][2];
	unsigned shown[FIXTURE_FAMILIARITY_CATEGORIES];
} familiarityPlayers[] = {
	{{2, 2, 2, 2, 1, 2, 2},
		{{{10, 8200}, {12, 8200}},
			{{9, 8200}, {8, 8200}},
			{{9, 8200}, {8, 8200}},
			{{10, 8200}, {15, 8200}},
			{{0, 8300}},
			{{10, 8500}, {13, 8500}},
			{{0, 8500}, {14, 8500}}},
		{4200, 5200, 7200, 3200, 1500, 6500, 3500}},
	{{3, 3, 3, 3, 2, 3, 3},
		{{{10, 10000}, {15, 10000}, {12, 8000}},
			{{9, 10000}, {3, 10000}, {8, 9000}},
			{{8, 10000}, {7, 10000}, {9, 9000}},
			{{9, 10000}, {15, 10000}, {10, 9000}},
			{{20, 10000}, {0, 1500}},
			{{10, 10000}, {3, 10000}, {13, 7000}},
			{{0, 10000}, {7, 10000}, {14, 3000}}},
		{9000, 8000, 8000, 5000, 1500, 5000, 8000}},
};

// Puts `text` before the first `marker` in `json`.
static bool insertBefore(ByteBuffer *json, const char *marker, const ByteBuffer *text) {
	const char *found = strstr(buffer_string(json), marker);
	if (!found) {
		return false;
	}
	size_t at = (size_t)(found - (const char *)json->data);
	ByteBuffer out = {0};
	bool ok = buffer_append(&out, json->data, at) && buffer_append(&out, text->data, text->length) &&
						buffer_append(&out, json->data + at, json->length - at);
	if (ok) {
		buffer_free(json);
		*json = out;
	} else {
		buffer_free(&out);
	}
	return ok;
}

// Appends player `player`'s familiarity fields from familiarityPlayers[p].
static void appendFamiliarity(ByteBuffer *text, unsigned player, unsigned p) {
	static const char *const categories[] = {
		"mentality", "passing_style", "creative_freedom", "trigger_press", "marking", "tempo", "width"};
	for (unsigned k = 0; k < FIXTURE_FAMILIARITY_CATEGORIES; ++k) {
		ASSERT_BOOL_EQ(
			append(
				text,
				",{\"name\":\"home.player[%u].tactical_familiarity.%s.count\",\"u32\":%u}",
				player,
				categories[k],
				familiarityPlayers[p].count[k]
			),
			true
		);
		for (unsigned e = 0; e < familiarityPlayers[p].count[k]; ++e) {
			ASSERT_BOOL_EQ(
				append(
					text,
					",{\"name\":\"home.player[%u].tactical_familiarity.%s[%u].setting\",\"u8\":%u},"
					"{\"name\":\"home.player[%u].tactical_familiarity.%s[%u].amount\",\"u32\":%u}",
					player,
					categories[k],
					e,
					familiarityPlayers[p].entries[k][e][0],
					player,
					categories[k],
					e,
					familiarityPlayers[p].entries[k][e][1]
				),
				true
			);
		}
	}
}

// A config whose home plan gives settings {16, 5, 10, 20, 10, 15, 5} (the game's, for this plan)
// and whose home players 1 and 2 carry familiarityPlayers[0] and [1].
static bool makeFamiliarityConfig(ByteBuffer *json, bool swapControl) {
	ByteBuffer text = {0};
	makeConfig(json, false, swapControl, "familiarity", NULL);
	bool ok = append(
							&text,
							"{\"name\":\"home.manager.tactic.plan[0].team_instructions[0]\",\"u32\":%u},"
							"{\"name\":\"home.manager.tactic.plan[0].team_instructions[1]\",\"u32\":%u},"
							"{\"name\":\"home.manager.tactic.plan[0].team_instructions[2]\",\"u32\":%u},"
							"{\"u8\":2},",
							0x100C0C28U,
							0x44230280U,
							0x1032CU
						) &&
						insertBefore(json, "{\"name\":\"home.manager.tactic.plan[0].mentality\"", &text);
	for (unsigned p = 0; ok && p < 2; ++p) {
		buffer_clear(&text);
		appendFamiliarity(&text, p + 1, p);
		char marker[64];
		(void)snprintf(marker, sizeof marker, ",{\"name\":\"home.player[%u]\"", p + 2);
		ok = insertBefore(json, marker, &text);
	}
	buffer_free(&text);
	return ok;
}

// Checks home players 1 and 2's values; player 1's are `first` if not 0.
static void checkFamiliarity(const FixtureData *data, unsigned first) {
	for (unsigned p = 0; p < 2; ++p) {
		for (unsigned k = 0; k < FIXTURE_FAMILIARITY_CATEGORIES; ++k) {
			unsigned value = 0;
			ASSERT_BOOL_EQ(
				fixtureData_familiarity(&data->teams[0], &data->teams[0].players[p + 1], k, &value), true
			);
			ASSERT_INT_EQ((int)value, (int)(p == 0 && first ? first : familiarityPlayers[p].shown[k]));
		}
	}
}

TEST(reads_and_maximises_tactical_familiarity) {
	ByteBuffer json = {0};
	ByteBuffer edited = {0};
	FixtureData *data = malloc(sizeof *data);
	char error[256] = "";
	bool ok = data && makeFamiliarityConfig(&json, false) &&
						fixtureData_read(buffer_string(&json), json.length, data, error, sizeof error);
	ASSERT_BOOL_EQ(ok, true);
	if (!ok) {
		free(data);
		buffer_free(&json);
		return;
	}
	checkFamiliarity(data, 0);
	unsigned value = 0;
	ASSERT_BOOL_EQ(fixtureData_familiarity(&data->teams[0], &data->teams[0].players[3], 0, &value), false);
	FixturePlayerEdits edits = {0};
	edits.players[0][1] = FIXTURE_MAX_FAMILIARITY;
	ok = fixtureData_writePlayers(buffer_string(&json), json.length, &edits, &edited, error, sizeof error) &&
			 fixtureData_read(buffer_string(&edited), edited.length, data, error, sizeof error);
	ASSERT_BOOL_EQ(ok, true);
	if (ok) {
		checkFamiliarity(data, 10000);
		// Only each category's first entry changes.
		const FixtureFamiliarity *mentality = &data->teams[0].players[1].familiarity[0];
		ASSERT_BOOL_EQ(
			mentality->setting[0] == 16 && mentality->setting[1] == 12 && mentality->amount[1] == 8200,
			true
		);
	}
	// A player without familiarity fields (an older export) can't be maximised.
	edits.players[0][1] = 0;
	edits.players[0][3] = FIXTURE_MAX_FAMILIARITY;
	ASSERT_BOOL_EQ(
		fixtureData_writePlayers(buffer_string(&json), json.length, &edits, &edited, error, sizeof error),
		false
	);
	ASSERT_BOOL_EQ(strstr(error, "Missing familiarity") != NULL, true);
	free(data);
	buffer_free(&edited);
	buffer_free(&json);
}

// The set-piece fields both sides carry, before and after maximising.
static bool insertSetPieces(ByteBuffer *json, const char *side, const unsigned values[3]) {
	ByteBuffer text = {0};
	char marker[64];
	(void)snprintf(marker, sizeof marker, "{\"name\":\"%s.player_count\"", side);
	bool ok = append(
							&text,
							"{\"name\":\"%s.manager.set_piece_familiarity\",\"u8\":%u},"
							"{\"name\":\"%s.manager.tactic.set_pieces.corner_attack[0].familiarity\",\"u8\":%u},"
							"{\"name\":\"%s.manager.tactic.set_pieces.corner_attack[1].familiarity\",\"u8\":%u},"
							"{\"name\":\"%s.manager.tactic.set_pieces\",\"u8\":7},",
							side,
							values[0],
							side,
							values[1],
							side,
							values[2],
							side
						) &&
						insertBefore(json, marker, &text);
	buffer_free(&text);
	return ok;
}

TEST(maximises_set_piece_familiarity_of_the_edited_side) {
	static const struct {
		bool aiHome;
		unsigned flags;
		unsigned before[3];
		unsigned after[3];
	} cases[] = {
		{false, FIXTURE_MAX_FAMILIARITY, {75, 31, 0}, {75, 100, 100}}, // human: routines only
		{true, FIXTURE_MAX_FAMILIARITY, {93, 0, 0}, {100, 100, 100}},	 // AI: the manager's too
		{true, FIXTURE_MAX_FAMILIARITY, {115, 0, 0}, {115, 100, 100}}, // never lowered
		{true, FIXTURE_MAX_HAPPINESS, {93, 0, 0}, {93, 0, 0}},
	};
	static const unsigned away[3] = {80, 12, 13};
	for (size_t c = 0; c < sizeof cases / sizeof cases[0]; ++c) {
		ByteBuffer json = {0}, expected = {0}, edited = {0}, wanted = {0};
		char error[256] = "";
		FixturePlayerEdits edits = {0};
		edits.players[0][1] = (uint8_t)cases[c].flags;
		// `expected` gets the player edits alone, then the set-piece values they should bring.
		ByteBuffer plain = {0};
		bool ok = makeFamiliarityConfig(&json, cases[c].aiHome) &&
							makeFamiliarityConfig(&plain, cases[c].aiHome) &&
							fixtureData_writePlayers(
								buffer_string(&plain), plain.length, &edits, &wanted, error, sizeof error
							) &&
							buffer_append(&expected, wanted.data, wanted.length) &&
							insertSetPieces(&json, "home", cases[c].before) && insertSetPieces(&json, "away", away) &&
							insertSetPieces(&expected, "home", cases[c].after) &&
							insertSetPieces(&expected, "away", away) &&
							fixtureData_writePlayers(
								buffer_string(&json), json.length, &edits, &edited, error, sizeof error
							);
		ASSERT_BOOL_EQ(ok, true);
		ASSERT_BOOL_EQ(
			ok && edited.length == expected.length &&
				memcmp(edited.data, expected.data, edited.length) == 0,
			true
		);
		buffer_free(&plain);
		buffer_free(&wanted);
		buffer_free(&edited);
		buffer_free(&expected);
		buffer_free(&json);
	}
}

void registerFixtureDataTests(void) {
	test_run("fixture data reads unlabelled configs", test_reads_unlabelled_config);
	test_run("fixture data reads labelled configs", test_reads_labelled_config);
	test_run("fixture data identifies the controlled side", test_reads_swapped_control);
	test_run("fixture data reads export dates", test_reads_export_dates);
	test_run("fixture data decodes tactic masks", test_decodes_tactic_masks);
	test_run(
		"fixture data works out familiarity settings as the game does",
		test_works_out_familiarity_settings_as_the_game
	);
	test_run(
		"fixture data reads and maximises tactical familiarity",
		test_reads_and_maximises_tactical_familiarity
	);
	test_run(
		"fixture data maximises the edited side's set-piece familiarity",
		test_maximises_set_piece_familiarity_of_the_edited_side
	);
	test_run("fixture data rejects invalid configs", test_rejects_invalid_configs);
	test_run("fixture data encodes and visits config fields", test_encodes_and_visits_config_fields);
	test_run("fixture data encodes s8/s16 fields and rejects bad ones", test_encodes_signed_fields);
	test_run("fixture data ignores slot notes when encoding", test_ignores_slot_notes_when_encoding);
	test_run(
		"JSON validates decoded and skipped strings", test_validates_json_strings_and_skipped_values
	);
	test_run(
		"config encoding reads replacement metadata once",
		test_reads_replacement_metadata_during_encoding
	);
	test_run(
		"venue edits recompute all pitch geometry and attendance copies",
		test_edits_venue_and_recomputes_geometry_and_attendance
	);
	test_run(
		"venue validation rejects invalid values and incomplete edits",
		test_validates_venue_constraints_and_patch_failures
	);
	test_run(
		"player edits change only selected numeric tokens", test_edits_only_selected_players_losslessly
	);
}

void registerFixtureBaselineTests(const char *path) {
	baselinePath = path;
	test_run("fixture data reads the baseline fixture", test_reads_baseline_fixture);
}
