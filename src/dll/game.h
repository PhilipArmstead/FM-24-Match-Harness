// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

// Everything the harness knows about fm.exe (Football Manager 24, build 24.2): code addresses,
// object layouts and the signatures of the game functions it calls. Addresses are RVAs
// (offsets from the module base); the image has no ASLR, so the base is
// always 0x140000000, but nothing here relies on that.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>


// PE timestamps of the builds these addresses are valid for. The Epic Games build is a separate
// link of the same source; `fm24ctl probe` found every function and data address below at the
// same RVA in it.
enum {
	GAME_PE_TIMESTAMP_STEAM = 1744804480,
	GAME_PE_TIMESTAMP_EPIC = 1744804949,
	// An older Steam build (March 2024). Its code sits at other addresses; game.c translates the
	// Steam RVAs used throughout the harness using the shifts `fm24ctl probe` reported for it.
	GAME_PE_TIMESTAMP_STEAM_OLD = 1710868029,
};

// Game functions.
enum GameFunction {
	RVA_GAME_MATCH_CREATE = 0x1A8FAF0,
	RVA_GAME_MATCH_DESERIALIZE = 0x1AC7840,
	RVA_GAME_MATCH_PREPARE = 0x1A92070, // jmp thunk into the relocated (.arch) implementation
	RVA_GAME_MATCH_RUN = 0x1A98930,
	RVA_AWARD_FREE_KICK = 0x1AA9640, // for the foul in the match's incident; a penalty in the area
	RVA_GAME_MATCH_SERIALIZE = 0x1AC76A0,
	RVA_GAME_MATCH_SERIALIZE_END = 0x1AC7837,
	RVA_DATA_BUFFER_CTOR = 0x19253A0,
	RVA_ALLOC_FROM_POOL = 0x34F81D0,
	RVA_MATCH_CTOR = 0x1A8FC30,
	RVA_FIXTURE_PREPARE_TEAMS = 0x34F3610,
	RVA_INIT_FROM_FIXTURE = 0x3AB8350,
	RVA_GAME_MATCH_DTOR = 0x1A90D30,
	RVA_GAME_MATCH_POOL_FREE = 0x34F82E0,
	RVA_TLS_ON_DEMAND_INIT = 0x54E8E38, // TlsCallback_0(0, DLL_THREAD_ATTACH)
	// A player's monthly development: the weeks of training since PLAYER_TRAINING_WEEK, then
	// attribute growth.
	RVA_PLAYER_DEVELOP = 0x4F70400,
	// The daily scheduler's (sub_144F6FC80) two `call RVA_PLAYER_DEVELOP` instructions (E8 rel32):
	// for every player due that day, and for the one person it is handed.
	RVA_DEVELOP_CALL_DAY = 0x4F6FEC1,
	RVA_DEVELOP_CALL_PERSON = 0x4F6FDD4,
	// Weekly training's schedule: the team a player trains with, then its schedule for the week
	// starting at a date. The weekly routine (sub_1438F1890) looks it up once per week trained,
	// with the `call RVA_WEEK_SCHEDULE` (E8 rel32) at RVA_WEEK_SCHEDULE_CALL.
	RVA_TRAINING_TEAM = 0x38C7810,
	RVA_WEEK_SCHEDULE = 0x38FE1D0,
	RVA_WEEK_SCHEDULE_CALL = 0x38F2BBF,
	// The player's INDIVIDUAL_TRAINING_INFO, allocated with no focus if missing (sub_142906AB0).
	RVA_FOCUS_RECORD = 0x2906AB0,
	// (event): returns one of PLAYER_EVENTS to its pool, once the object at its start has released it
	// with vtable slot 2 (sub_142904FB0).
	RVA_EVENT_FREE = 0xA11030,
	// Position/role/duty training (knowledge-base section 16): makes the list's entry of a type for
	// a position and role|duty the active one, adding it if need be; position 0 deactivates them
	// (sub_1449A74B0). The game's setter, sub_143906010, calls it and then trains a week at once.
	RVA_POSITION_TRAINING_SET = 0x49A74B0,
	RVA_POOL_ALLOCATE = 0x18FEF20, // (pool, bytes): what the setter makes a missing list with
	RVA_POSITION_TRAINING_ALLOCATE = 0x1900390, // (pool): what the setter makes an entry with
	// GAME_ACTUAL_PLAYER's vtable slot 664 (sub_144B62B30): brings a player's sharpness, fatigue and
	// condition up to the game's date from PLAYER_FITNESS_DATE (knowledge-base section 21).
	RVA_PLAYER_FITNESS_UPDATE = 0x4B62B30,
	// The weekly training of one player (sub_1438F1890): the weeks since PLAYER_TRAINING_WEEK. The
	// development routine calls it first, with zeros after the player. Its calls of the weekly load
	// (sub_143913940) and of a category's target rating (sub_143919DA0) are the `call` instructions
	// (E8 rel32) at RVA_WEEKLY_LOAD_CALL and RVA_WEEKLY_TARGET_CALL (knowledge-base section 6).
	RVA_WEEKLY_TRAINING = 0x38F1890,
	RVA_WEEKLY_LOAD = 0x3913940,
	RVA_WEEKLY_LOAD_CALL = 0x38F2E79,
	RVA_WEEKLY_TARGET = 0x3919DA0,
	RVA_WEEKLY_TARGET_CALL = 0x38F3E0B,
	// Training talks (knowledge-base section 22): the evaluator sub_144D08770's inputs. A0 and R0
	// (player, manager, 1), the UI's decimal training rating (training manager, player, 0, NULL, 0,
	// 0), the topic count of the last `days` (manager, player, topic, days, 0) and a gesture's T
	// (player, gesture id, manager, 0); each object as TalkObjects says.
	RVA_TALK_BASE_ACCEPT = 0x4F41100,
	RVA_TALK_BASE_RESIST = 0x4F41650,
	RVA_TRAINING_RATING_FLOAT = 0x38CD8B0,
	RVA_TALK_TOPIC_COUNT = 0x33D4FC0,
	RVA_TALK_GESTURE_TONE = 0x3164170,
	// Whether the game offers a talk on a topic now (*RVA_INTERACTION_MANAGER, topic, the manager's
	// person, the player's person, 0, 0, NULL, 0, 0): what shows the training screen's Praise and
	// Criticise buttons (properties "Ptps"/"Ctps", sub_142EB9570).
	RVA_TALK_OFFERED = 0x33B0870,
	RVA_INTERACTION_MANAGER = 0x6376370,
	// Messages to the game's services, as the quick chat panel sends them: build one (message,
	// fourcc, sender, service), write its payload to MESSAGE_OUTPUT, post it, destroy it. The sender
	// is any pointer (it is registered as an address for replies). The game processes posted
	// messages in order on its own thread (sub_141038C10).
	RVA_MESSAGE_CREATE = 0x1050890,
	RVA_MESSAGE_POST = 0x3AD960,
	RVA_MESSAGE_DESTROY = 0xBBF80,
	// A person's conversation with another (interaction object, CONVERSATION_KIND, the other's
	// unique ID, CONVERSATION_SLOT, -1, 0), as the "cprc" handler finds it (sub_143393E20).
	RVA_CONVERSATION_FIND = 0x32B4040,
	// Writes a person to a message's output (person, &MESSAGE_OUTPUT slot, 0), as "cehp" carries
	// the player and the manager (sub_140379160); returns false on a failed write.
	RVA_PERSON_WRITE = 0x2409A00,
	RVA_CONVERSATION_VTABLE =
		0x5C8C998, // CONVERSATION_EDIT_SESSION, what RVA_CONVERSATION_FIND finds
};

// Game data.
enum GameData {
	RVA_GAME_MATCH_VTABLE = 0x56083C8,
	RVA_HUMAN_NON_PLAYER_VTABLE = 0x5A6A388, // db::HUMAN_NON_PLAYER
	RVA_FIXTURE_VTABLE = 0x5A25F58,          // sicomps::FIXTURE
	RVA_TEAM_VTABLE = 0x5A78848,             // db::TEAM
	RVA_PEOPLE_LIST = 0x642ED38,             // [p] + 0x80 -> {start, end}
	RVA_CURRENT_DATE = 0x631D5BC,            // u16 day | time << 9, u16 year
	// [p] + HUMAN_MATCHES -> {start, end} of the matches the human manager attends: each points to
	// a copy of its sicomps::FIXTURE. The match builder gives a team's manager human control
	// (MANAGER_HUMAN_IN_CONTROL, the human's line-up and tactic) only for a fixture whose home and
	// away teams match one of these.
	RVA_HUMAN_MATCHES_HOLDER = 0x6374488,
	RVA_TLS_INDEX = 0x638EEC0,        // fm.exe's _tls_index
	RVA_TRAINING_MANAGER = 0x63651C8, // [p] + TRAINING_MANAGER_WEEK
	RVA_PLAYER_MANAGER = 0x642DD60,   // [p]: GAME_ACTUAL_PLAYER, the fitness update's `this`
	// A position training key's parts to the tactic's bits (sub_1449A8600): u32 position bits by
	// position code + 15 (26), u64 role bit by role code + 31 (47), u64 duty bit by duty code + 3
	// (6).
	RVA_POSITION_CODE_BITS = 0x5C8081C,
	RVA_ROLE_CODE_BITS = 0x5A13F28,
	RVA_DUTY_CODE_BITS = 0x5C80958,
	RVA_POSITION_TRAINING_POOL = 0x63634E8,    // [p]: the lists' pool; NULL until one is made
	RVA_POSITION_TRAINING_ENTRIES = 0x642C058, // the entries' own pool, made with the first entry
};

// GAME_MATCH layout.
enum MatchLayout {
	MATCH_SEED = 32,         // u32
	MATCH_CLOCK = 2536,      // u32, 4 ticks per second
	MATCH_FLAGS = 2724,      // u32, bit 2 = finished
	MATCH_TEAM_HOME = 52728, // MATCH_TEAM *
	MATCH_TEAM_AWAY = 52736, // MATCH_TEAM *
	MATCH_RNG_STATE = 58320, // u64
	// byte MatchBuilder_Create clears after the constructor: GAME_MATCH's own (its pool element is
	// 58944 bytes; the base MATCH ends here, at 58928)
	MATCH_BUILD_FLAG = 58928,
	MATCH_TEAM_GOALS = 0x248, // u8 in MATCH_TEAM
};

// A team's manager and its control flags.
enum ManagerLayout {
	// MATCH_TEAM: the manager (its tactic etc.; "<side>.manager" in a config).
	MATCH_TEAM_MANAGER = 312,
	// u32 in the manager: the first field of "<side>.manager".
	MANAGER_FLAGS = 7600,
	// A human makes the team's in-match changes (substitutions etc.).
	MANAGER_HUMAN_IN_CONTROL = 0x1,
	// Set on AI-managed teams' managers, never on a human's.
	MANAGER_AI_MANAGED = 0x14000,
	// A human manager's flags at kick-off with no match plan chosen at the pre-match screen (the
	// screen clears MANAGER_HUMAN_IN_CONTROL; choosing a plan clears 0x100).
	MANAGER_HUMAN_NO_PLAN = 0x21306,
};

// Database layouts.
enum DatabaseLayout {
	PERSON_ROW_ID = 0x08, // u32: the person's database row; sets the development day
	PERSON_UNIQUE_ID = 0x0C,
	PERSON_FORENAME = 0x58,    // doubly indirect string
	PERSON_SURNAME = 0x60,     // doubly indirect string
	PERSON_COMMON_NAME = 0x68, // doubly indirect string; absent for most people
	PERSON_CONTRACT = 0xC8,
	PERSON_DATE_OF_BIRTH = 0x44, // u16 day of year, u16 year
	PERSON_NATION = 0x70,        // NATION *
	PERSON_PERSONALITY = 0x78,   // 8 u8 (1-20): adaptability, ambition, loyalty, pressure,
															 // professionalism, sportsmanship, temperament, controversy
	PERSON_TRAITS = 0xF0,        // u64, one bit per player trait
	// PERSON_RELATIONSHIPS -> {vector<RELATIONSHIP_SIZE-byte record>, vector<8 bytes>}; a record has
	// a u16 type at RELATIONSHIP_TYPE (knowledge-base training note, section 13).
	PERSON_RELATIONSHIPS = 0x80,
	RELATIONSHIP_SIZE = 16,
	RELATIONSHIP_TYPE = 0x0A,
	RELATIONSHIP_TRAINING_HAPPINESS = 0x4700, // s8 (-100 to 100) at +0x0C; s16 last change at +0x08
	NATION_UNIQUE_ID = 0x0C,
	// Player record (database_playerRecord) members copied into a match (docs/FIXTURE.md).
	PLAYER_WEIGHT = 0x14C,             // u8, kilograms
	PLAYER_HEIGHT = 0x14E,             // u16, centimetres
	PLAYER_LAST_TRANSFER_FEE = 0x1E0,  // u32
	PLAYER_SHARPNESS = 0x1F4,          // u16, 0-10000
	PLAYER_FATIGUE = 0x1F6,            // u16 holding a signed value, 0 is fresh
	PLAYER_CONDITION = 0x1F8,          // u16, 0-10000
	PLAYER_HOME_REPUTATION = 0x1FA,    // u16, then current and world reputation
	PLAYER_CURRENT_ABILITY = 0x200,    // u16
	PLAYER_RATINGS = 0x208,            // PLAYER_RATING_COUNT u8: positions, then attributes
	PLAYER_MORALE = 0x25F,             // u8
	PLAYER_ABILITY_CAP_TIER = 0x263,   // u8: 1-4 soft-cap CA at 70/75/85/95% PA, 5 none, 0 unrolled
	PLAYER_PREFERRED_POSITION = 0x266, // u8
	// Training (knowledge-base/FM24 Training — Attribute Growth.md).
	// INDIVIDUAL_TRAINING_INFO *, NULL until the first daily training after loading a save.
	PLAYER_FOCUS_RECORD = 0x170,
	// vector<POSITION_TRAINING *> * ({begin, end, capacity}), NULL until the game makes one. The
	// training role is the first entry of type 0 with progress above 0; none is the playing position.
	PLAYER_POSITION_TRAINING = 0x178,
	POSITION_TRAINING_KEY = 0x00,      // u16: signed position (bits 0-5), role (6-12), duty (13-15)
	POSITION_TRAINING_PROGRESS = 0x0A, // s16: above 0 while active; grows with weekly training
	POSITION_TRAINING_TYPE = 0x17,     // u8: 0 position/role/duty training
	POSITION_TRAINING_SIZE = 24,       // each entry (pool "POSITION_TRAINING")
	PLAYER_FITNESS_DATE = 0x150,       // date the fitness update last ran (RVA_PLAYER_FITNESS_UPDATE)
	PLAYER_FITNESS_STATE = 0x16A,      // 6 bytes it keeps with it: u16 state, then flag bytes
	// vector<INJURY *> *: begin, end, capacity. The game drops an injury once it has healed.
	PLAYER_INJURIES = 0xF8,
	INJURY_START = 0x20, // date: u16 day of year (from 1) | other bits, u16 year
	INJURY_DAYS = 0x28,  // u16: length in days; bit 15 marks another form (sub_142741D60)
	INJURY_TYPE = 0x30,  // u8: 1 and 2 seen; the weekly training treats 4 apart (sub_1438F1890)
	INJURY_WEEKS = 0x33, // s8: if 0 or more, its length in weeks, whatever the date
	// vector<u16> *: attribute (rating index) | signed amount << 8; negative ones make the injury
	// recovery focuses available (sub_1439242B0).
	PLAYER_ATTRIBUTE_CHANGES = 0x188,
	// vector<PLAYER_PROGRESS_OBSERVATION *> * (begin, end, capacity), or NULL: dated events. The
	// monthly routine drops those 90 to 180 days old (sub_1429050D0).
	PLAYER_EVENTS = 0x180,
	EVENT_DATE = 0x10,                 // date, as INJURY_START
	FOCUS_ID = 6,                      // u8 in it: the additional focus, 255 none
	PLAYER_TRAINING_WEEK = 0x198,      // s32: TRAINING_MANAGER_WEEK when last trained, 0 never
	PLAYER_TRAINING_INTENSITY = 0x1C2, // u8: 0/1 normal, 2 double, 254 half, 255 the team's
	PLAYER_TRAINING_PROGRESS = 0x1C3,  // TRAINING_CATEGORY_COUNT s8, -100..50
	PLAYER_DEVELOPMENT_GAINS = 0x1A8,  // 2 s16: rating points from the last development's two paths
	PLAYER_WEAK_FOOT_PROGRESS = 0x1AC, // u16: weaker foot +1 above 10 * weaker + 500
	PLAYER_DEVELOPMENT_PERIOD =
		0x1AE, // u16 total, s16 last total, then u8 last count at +0x1BA, count +0x1BB
	PLAYER_RATING_PROGRESS = 0x1B2,      // 2 u16: Important Matches, Determination +1 accumulators
	PLAYER_PERSONALITY_PROGRESS = 0x1B6, // 2 u16: Pressure, Professionalism +1 accumulators
	PLAYER_PLAYED_LEVEL = 0x1BC,      // u8 best league rep / 10 with 11+ league apps, u8 apps (0-120)
	PLAYER_DEVELOPMENT_FLAGS = 0x1BE, // u16: 0x40 late developer, 0x200 late growth due, 0x100 had it
	PLAYER_TRAINING_RATING = 0x1C0,   // u8, 1-20
	PLAYER_ABILITY_CARRY = 0x1E8,     // f32: CA growth carried to the next development
	PLAYER_POTENTIAL_ABILITY = 0x202, // u16
	PLAYER_PERSON = 0x278,            // the person within a db::ACTUAL_PLAYER
	PLAYER_RECORD_SIZE = 1000,        // db::ACTUAL_PLAYER (its pool's element size)
	TRAINING_MANAGER_WEEK = 24,       // s32: training weeks so far
	CONTRACT_TEAM = 0x10,
	TEAM_UNIQUE_ID = 0x0C,
	TEAM_CLUB = 0x30,
	TEAM_IN_GAME_DATA = 0xA0, // TEAM_IN_GAME_DATA *
	// TEAM_IN_GAME_DATA: the team's next match (competition +0x28, the team, its opponent, the date
	// +0x40).
	NEXT_MATCH_OPPONENT = 0x38,
	// TEAM_IN_GAME_DATA: TEAM_TRAINING_INFO *, 22 u8: each category's coaching rating (0-100, best
	// coach + training facilities - 10), then each one's coach workload (0-100). Set by
	// sub_144F42720, read by the weekly training (knowledge-base section 18).
	TEAM_TRAINING_INFO = 0xD0,
	CLUB_TEAMS = 0x18,           // vector<TEAM *> {start, end}: the first team, then B, youth etc.
	CLUB_NAME_SHORT = 0xC8,      // singly indirect string
	CLUB_FACILITIES = 0x100,     // pointer
	FACILITIES_TRAINING = 0x120, // u8 1-20, the club's own (sub_142215070 may use an affiliate's)
	FIXTURE_HOME = 0x08,
	FIXTURE_AWAY = 0x10,
	FIXTURE_DATE = 0x4C, // u16 day | time << 9, u16 year
	PEOPLE_LIST_HOLDER = 0x80,
	HUMAN_MATCHES = 0x130,
};

// Thread-local PCG32 the pre-match setup uses when no RNG is passed in.
enum ThreadRngLayout {
	TLS_INIT_FLAG = 60, // u8, set once the thread's TLS is initialised
	TLS_PCG = 352,      // object: +8 state, +16 increment
};

enum { PLAYER_RATING_COUNT = 69, STAFF_ATTRIBUTE_COUNT = 52, TRAINING_CATEGORY_COUNT = 11 };
enum {
	SCHEDULE_DAYS = 7,
	SCHEDULE_SLOTS = 3,
	SCHEDULE_SESSIONS = SCHEDULE_DAYS * SCHEDULE_SLOTS,
	SCHEDULE_DAY_SIZE = 10,
	SCHEDULE_SESSIONS_AT = 4,
};

// Second argument of GAME_MATCH__init_from_fixture, as laid out on MatchBuilder_Create's stack.
typedef struct InitArgs {
	uint8_t *fixture;
	uint32_t seed;
	uint32_t padding0;
	void *scratch; // 16 bytes filled by fixture_prepare_teams
	uint8_t mode;
	uint8_t padding1[7];
	uint64_t zero1;
	uint64_t zero2;
	uint8_t zero3;
	uint8_t padding2[7];
} InitArgs;

typedef uint8_t *(*MatchCreateFn)(void);
typedef char (*MatchStreamFn)(uint8_t *match, void **streamHandle, unsigned flags);
typedef void (*MatchPrepareFn)(uint8_t *match, char unknown);
typedef int (*MatchRunFn)(uint8_t *match, unsigned mode, int untilTick);
typedef void (*MatchAwardFn)(uint8_t *match, char advantage);
typedef void (*MatchFn)(uint8_t *match);
typedef void (*MatchDeleteFn)(uint8_t *match, int flags);
typedef void (*FixturePrepareFn)(uint8_t *fixture, void *scratch);
typedef void (*MatchInitFn)(uint8_t *match, InitArgs *args, uint8_t *flags);
typedef void *(*DataBufferCtorFn)(void *self);
typedef void (*VoidFn)(void);
// `lastDay`: the scheduler ran on day -1; `flag` is always 1 in the game's calls.
typedef void (*PlayerDevelopFn)(uint8_t *player, bool lastDay, uint8_t flag);
typedef uint8_t *(*TrainingTeamFn)(uint8_t *manager, uint8_t *player);
typedef uint8_t *(*FocusRecordFn)(uint8_t **record);
typedef void (*EventReleaseFn)(void *owner, void **event);
typedef void (*EventFreeFn)(void **event);
// `type` 0 is position/role/duty training; `zero` (0) keeps the entry's own +0x12.
typedef char (*PositionTrainingSetFn)(
	uint8_t *list,
	uint8_t *player,
	int32_t *position,
	uint64_t roles,
	uint8_t type,
	uint16_t zero
);
typedef uint8_t *(*PoolAllocateFn)(void *pool, size_t size);
typedef uint8_t *(*EntryAllocateFn)(void *pool);
// `flags` is 1 in the development routine's calls.
typedef void (*PlayerFitnessUpdateFn)(uint8_t *manager, uint8_t *player, uint16_t flags);
typedef void (*WeeklyTrainingFn)(
	uint8_t *manager,
	uint8_t *player,
	int a3,
	char a4,
	int a5,
	int64_t a6
);
// Fills `loads` (11 floats, by category) from the week's schedule for a player of training unit
// `unit` (0 offensive, 1 defensive, 2 goalkeeping). `roles` and `rest` are the weekly routine's.
typedef char (*WeeklyLoadFn)(
	uint8_t *manager,
	uint8_t *player,
	float *loads,
	uint8_t *schedule,
	uint8_t unit,
	uint64_t *roles,
	uint8_t *rest
);
// A category's target rating (s8): its load (0-25), the team's coaching rating, the form input, 50,
// the floor, the condition factor, the player and the category.
typedef char (*WeeklyTargetFn)(
	char load,
	char coaching,
	char form,
	char ceiling,
	char floor,
	float condition,
	uint8_t *player,
	uint8_t category
);
// A schedule: SCHEDULE_DAYS records of SCHEDULE_DAY_SIZE bytes, each holding SCHEDULE_SLOTS u16
// session IDs from SCHEDULE_SESSIONS_AT (the training_sessions.jsb IDs; 11 is Team Rest).
typedef uint8_t *(*WeekScheduleFn)(uint8_t *manager, uint8_t *team, const uint32_t *weekStart);
// Training talks (RVA_TALK_*). The evaluator passes each object as a virtual base of the player
// record or the manager's complete object: `obj + 8 + vbtable[slot]`, with the vbtable at +8.
typedef int (*TalkBaseFn)(uint8_t *player, uint8_t *manager, char one);
typedef float (*TrainingRatingFloatFn)(
	uint8_t *trainingManager,
	uint8_t *player,
	int64_t zero1,
	int *null,
	int64_t zero2,
	int64_t zero3
);
typedef int16_t (*TalkTopicCountFn)(
	uint8_t *manager,
	uint8_t *player,
	int16_t topic,
	unsigned days,
	int16_t zero
);
typedef int8_t (*TalkGestureToneFn)(
	uint8_t *player,
	unsigned gesture,
	uint8_t *manager,
	unsigned zero
);
enum TalkLayout {
	VBTABLE = 8,      // the vbtable pointer in a player record or manager object
	VBASE_SLOT_4 = 4, // the vbtable entries the evaluator uses
	VBASE_SLOT_8 = 8,
	// The personality getters on the gesture's player object (sub_143164170): 1-20 each.
	TALK_VF_AMBITION = 1472,
	TALK_VF_CONTROVERSY = 1480,
	TALK_VF_LOYALTY = 1496,
	TALK_VF_PROFESSIONALISM = 1512,
	TALK_VF_TEMPERAMENT = 1528,
};
typedef char (*PersonalityGetterFn)(uint8_t *person);
// Quick chat messages (RVA_MESSAGE_*) and conversations (RVA_CONVERSATION_FIND).
typedef void *(*MessageCreateFn)(uint8_t *message, uint32_t fourcc, void *sender, int service);
typedef void (*MessageFn)(uint8_t *message);
typedef void (*MessageWriteFn)(void *stream, const void *bytes, int64_t size);
typedef uint8_t *(*ConversationFindFn)(
	uint8_t *interaction,
	int kind,
	uint32_t uniqueId,
	int slot,
	int minusOne,
	char zero
);
typedef uint8_t *(*InteractionFn)(uint8_t *person);
typedef bool (*PersonWriteFn)(uint8_t *person, uint8_t *output, void *zero);
typedef bool (*TalkOfferedFn)(
	void *interactionManager,
	uint32_t topic,
	uint8_t *managerPerson,
	uint8_t *playerPerson,
	void *zero1,
	void *zero2,
	void *zero3,
	int16_t zero4,
	char zero5
);
enum ConversationLayout {
	MESSAGE_SIZE = 96,        // sinetwork::MESSAGE
	MESSAGE_OUTPUT = 24,      // its output stream
	MESSAGE_WRITE_SLOT = 40,  // the stream's write(bytes, size)
	MESSAGE_WRITE_ERROR = 16, // u32 in the stream: non-zero after a failed write
	INTERACTION_SERVICE = 2045,
	PERSON_VF_INTERACTION = 1752, // a person's interaction object (the conversation finder's first)
	CONVERSATION_KIND = 38,
	CONVERSATION_SLOT = 1,         // the quick chat's slot byte in every message
	CONVERSATION_LINES = 16,       // vector<LINE *>: the lines said so far
	LINE_SPEAKER = 0x08,           // u32 reference: table << 24 | the speaker's PERSON_ROW_ID
	LINE_ID = 0xB0,                // u32: the line (the interaction XML's response id)
	PERSON_REFERENCE = 0x01000000, // a person's reference: this | PERSON_ROW_ID
};

// Finds fm.exe in this process and checks it is the expected build; logs the reason if not.
bool game_init(void);

uintptr_t game_base(void);

// The loaded fm.exe's PE timestamp (one of GAME_PE_TIMESTAMP_*, once game_init succeeded).
uint32_t game_timestamp(void);

// The address of an RVA in the loaded image. RVAs, here and in game_rva, are those of the Steam
// build; the older build's are translated.
void *game_address(uint32_t rva);

// A game function at an RVA, as a generic function pointer; cast it to the function's type.
VoidFn game_function(uint32_t rva);

// The same conversion for a code address read from memory (e.g. a vtable slot).
VoidFn game_functionAt(const void *address);

// The RVA of an address inside fm.exe, or 0 if it is outside the image.
uint32_t game_rva(const void *address);

// Runs the calling thread's thread_local constructors in fm.exe if the game has not done so yet
// (every thread that calls into the engine needs them); returns the thread's TLS block.
uint8_t *game_initThread(void);

// `size` bytes of executable memory below fm.exe, within rel32 reach of its code (for redirected
// calls), or NULL. Kept for the life of the process.
uint8_t *game_allocateNear(size_t size);
