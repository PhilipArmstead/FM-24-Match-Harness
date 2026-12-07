// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

// Job "training_talks": a training talk with every player under contract with a club (U21 and
// U18 players included: their contracts are with the first team). For each it reads the
// evaluator's inputs from the game (the base scores, the decimal training rating, the 30-day topic
// counts, each gesture's tone, five personality values) and picks the talk with trainingTalk_plan.
// Unless it is a dry run, it then holds each talk through the game's own quick chat messages, as
// the panel sends them, and reads the player's reply from the conversation. Only the topics the
// game offers at the time are planned (its Praise/Criticise buttons). Either way it writes a text
// table.

#include "buffer.h"
#include "database.h"
#include "files.h"
#include "freeze.h"
#include "game.h"
#include "job.h"
#include "labels.h"
#include "log.h"
#include "memory.h"
#include "training_talk.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>


enum {
	REPLY_TIMEOUT_MS = 10000,
	REPLY_POLL_MS = 100,
	PAYLOAD_SIZE = 32,
	// The quick chat's messages (sub_143393E20's fourccs).
	FOURCC_START = 0x63656870,   // "cehp": start the conversation (the player, the manager, ...)
	FOURCC_OPEN = 0x69646174,    // "idat": open the conversation
	FOURCC_GESTURE = 0x63707267, // "cprg": the greeting gesture
	FOURCC_LINE = 0x63707263,    // "cprc": say a line
	FOURCC_CLOSE = 0x63726373,   // "crcs": sent after an accepted talk
	FOURCC_END = 0x65636F6E,     // "econ": end the conversation on a topic
	REFERENCE_TAG = 1,           // a reference's first byte, then its u32
};

typedef enum Outcome {
	OUTCOME_NONE,            // not held (dry run, nothing planned)
	OUTCOME_REPLIED,         // `reply` holds the reply
	OUTCOME_NO_CONVERSATION, // the conversation did not start within REPLY_TIMEOUT_MS
	OUTCOME_NO_REPLY,        // no reply line came within REPLY_TIMEOUT_MS
	OUTCOME_FAILED,          // a message could not be sent
} Outcome;

typedef struct Talker {
	uint8_t *player; // the player record
	uint8_t *person; // the person in the people list
	char name[PLAYER_NAME_LENGTH];
	TalkInputs inputs;
	TalkPlan plan;
	bool read; // the inputs were read
	Outcome outcome;
	TalkReply reply;
	unsigned line; // the last reply line
} Talker;

typedef struct Planning {
	uint8_t *manager;       // complete object
	uint8_t *managerPerson; // in the people list
	uint8_t *trainingManager;
	Talker *talkers;
	size_t count;
} Planning;

typedef struct Payload {
	uint8_t bytes[PAYLOAD_SIZE];
	size_t size;
} Payload;

typedef struct Post {
	uint32_t fourcc;
	uint8_t *people[2]; // written before the payload if set
	const Payload *payload;
	bool sent;
} Post;

typedef struct Find {
	const Planning *planning;
	const Talker *talker;
	uint8_t *conversation; // NULL if there is none
} Find;

typedef struct Line {
	uint8_t *line; // the conversation's last line, or NULL
	uint32_t speaker;
	uint32_t id;
} Line;


static const char *const replyNames[] = {"rejected", "overused", "questions*", "positive"};

// Our messages' sender. The game delivers replies to it as to a UI panel, through its vtable
// (sub_14104F2B0 calls +32 and +56), so every slot does nothing and returns 0.
static intptr_t ignoreReply(void) {
	return 0;
}

enum { SENDER_SLOTS = 64 };

static VoidFn senderVtable[SENDER_SLOTS];
static struct {
	const VoidFn *vtable;
	uint8_t fields[256]; // zeros, should the game read a panel's fields
} replyAddress = {.vtable = senderVtable};

static void initSender(void) {
	for (size_t i = 0; i < SENDER_SLOTS; ++i) {
		senderVtable[i] = (VoidFn)ignoreReply;
	}
}

// The virtual base at `slot` of the object's vbtable, as the evaluator passes it, or NULL.
static uint8_t *vbase(uint8_t *object, int slot) {
	uint8_t *table = NULL;
	int32_t offset = 0;
	if (!object || !memory_readPointer(object, VBTABLE, &table) ||
			!memory_read(table + slot, &offset, sizeof offset)) {
		return NULL;
	}
	return object + VBTABLE + offset;
}

static VoidFn virtualFunction(uint8_t *object, unsigned slot) {
	uint8_t *vtable = NULL;
	uint8_t *function = NULL;
	(void)memory_readPointer(object, 0, &vtable);
	(void)memory_readPointer(vtable, slot, &function);
	return game_functionAt(function);
}

static int personality(uint8_t *object, unsigned slot) {
	return ((PersonalityGetterFn)virtualFunction(object, slot))(object);
}

static bool readInputs(const Planning *planning, Talker *talker) {
	uint8_t *player = talker->player;
	uint8_t *player8 = vbase(player, VBASE_SLOT_8);
	uint8_t *manager8 = vbase(planning->manager, VBASE_SLOT_8);
	uint8_t *player4 = vbase(player, VBASE_SLOT_4);
	uint8_t *tonePlayer = vbase(player8, VBASE_SLOT_4);
	uint8_t *toneManager = vbase(manager8, VBASE_SLOT_4);
	if (!player8 || !manager8 || !player4 || !tonePlayer || !toneManager) {
		return false;
	}
	TalkInputs *in = &talker->inputs;
	in->baseAccept = ((TalkBaseFn)game_function(RVA_TALK_BASE_ACCEPT))(player8, manager8, 1);
	in->baseResist = ((TalkBaseFn)game_function(RVA_TALK_BASE_RESIST))(player8, manager8, 1);
	in->rating = ((TrainingRatingFloatFn)game_function(RVA_TRAINING_RATING_FLOAT))(
		planning->trainingManager, player, 0, NULL, 0, 0
	);
	in->trainingRating = player[PLAYER_TRAINING_RATING];
	static const int16_t topics[TALK_TOPICS] = {TALK_TOPIC_PRAISE, TALK_TOPIC_CRITICISE};
	TalkTopicCountFn count = (TalkTopicCountFn)game_function(RVA_TALK_TOPIC_COUNT);
	for (unsigned topic = 0; topic < TALK_TOPICS; ++topic) {
		in->recent[topic] = count(manager8, player4, topics[topic], TALK_OVERUSE_DAYS, 0);
		in->unavailable[topic] = !((TalkOfferedFn)game_function(RVA_TALK_OFFERED))(
			*(void **)game_address(RVA_INTERACTION_MANAGER),
			(uint16_t)topics[topic],
			planning->managerPerson,
			talker->person,
			NULL,
			NULL,
			NULL,
			0,
			0
		);
		for (unsigned gesture = 1; gesture < TALK_GESTURES; ++gesture) {
			// NOLINTNEXTLINE(bugprone-signed-char-misuse): the tone is signed (-10..10).
			in->tone[topic][gesture] = ((TalkGestureToneFn)game_function(RVA_TALK_GESTURE_TONE))(
				tonePlayer, trainingTalk_gestureIds[topic][gesture], toneManager, 0
			);
		}
	}
	in->ambition = personality(tonePlayer, TALK_VF_AMBITION);
	in->controversy = personality(tonePlayer, TALK_VF_CONTROVERSY);
	in->loyalty = personality(tonePlayer, TALK_VF_LOYALTY);
	in->professionalism = personality(tonePlayer, TALK_VF_PROFESSIONALISM);
	in->temperament = personality(tonePlayer, TALK_VF_TEMPERAMENT);
	return true;
}

// Runs on freeze_run's worker thread while the game's own threads are paused.
static void planAll(void *context) {
	Planning *planning = context;
	game_initThread();
	for (size_t i = 0; i < planning->count; ++i) {
		Talker *talker = &planning->talkers[i];
		talker->read = readInputs(planning, talker);
		if (talker->read) {
			talker->plan = trainingTalk_plan(&talker->inputs);
		}
	}
}

// Builds and posts one message, as the quick chat panel does (sub_140EC32B0); frozen.
static void postMessage(void *context) {
	Post *post = context;
	game_initThread();
	_Alignas(16) uint8_t message[MESSAGE_SIZE] = {0};
	((MessageCreateFn)game_function(RVA_MESSAGE_CREATE))(
		message, post->fourcc, &replyAddress, INTERACTION_SERVICE
	);
	uint8_t *stream = NULL;
	uint32_t error = 1;
	bool written = true;
	for (size_t i = 0; i < 2 && post->people[i]; ++i) {
		written &= ((PersonWriteFn)game_function(RVA_PERSON_WRITE))(
			post->people[i], message + MESSAGE_OUTPUT, NULL
		);
	}
	if (written && memory_readPointer(message, MESSAGE_OUTPUT, &stream) && stream) {
		((MessageWriteFn)virtualFunction(stream, MESSAGE_WRITE_SLOT))(
			stream, post->payload->bytes, (int64_t)post->payload->size
		);
		(void)memory_read(stream + MESSAGE_WRITE_ERROR, &error, sizeof error);
	}
	post->sent = error == 0;
	if (post->sent) {
		((MessageFn)game_function(RVA_MESSAGE_POST))(message);
	}
	((MessageFn)game_function(RVA_MESSAGE_DESTROY))(message);
}

static bool send(uint32_t fourcc, const Payload *payload) {
	Post post = {.fourcc = fourcc, .payload = payload};
	return freeze_run(postMessage, &post) == FREEZE_OK && post.sent;
}

static void put(Payload *p, const void *bytes, size_t size) {
	memcpy(p->bytes + p->size, bytes, size);
	p->size += size;
}

static uint32_t personReference(const uint8_t *person) {
	uint32_t row = 0;
	(void)memory_read(person + PERSON_ROW_ID, &row, sizeof row);
	return PERSON_REFERENCE | row;
}

static void putReference(Payload *p, const uint8_t *person) {
	uint8_t tag = REFERENCE_TAG;
	uint32_t reference = personReference(person);
	put(p, &tag, 1);
	put(p, &reference, sizeof reference);
}

// The two people and the slot, which every message starts with but "cprc".
static Payload participants(const Planning *planning, const Talker *talker) {
	Payload p = {0};
	uint8_t slot = CONVERSATION_SLOT;
	putReference(&p, planning->managerPerson);
	putReference(&p, talker->person);
	put(&p, &slot, 1);
	return p;
}

static bool sendLine(const Planning *planning, const Talker *talker, int32_t line) {
	Payload p = {0};
	uint8_t slot = CONVERSATION_SLOT;
	uint8_t flags[2] = {0, 0}; // the panel's bytes at +705 and +672, 0 in every captured talk
	int32_t none = -1;
	put(&p, &slot, 1);
	put(&p, &line, sizeof line);
	put(&p, flags, sizeof flags);
	putReference(&p, planning->managerPerson);
	putReference(&p, talker->person);
	put(&p, &none, sizeof none);
	return send(FOURCC_LINE, &p);
}

// The player's quick chat conversation, as the "cprc" handler finds it; frozen.
static void findConversation(void *context) {
	Find *find = context;
	game_initThread();
	uint8_t *person = find->planning->managerPerson;
	uint8_t *interaction = ((InteractionFn)virtualFunction(person, PERSON_VF_INTERACTION))(person);
	uint32_t uniqueId = 0;
	(void)memory_read(find->talker->person + PERSON_UNIQUE_ID, &uniqueId, sizeof uniqueId);
	find->conversation = interaction
												 ? ((ConversationFindFn)game_function(RVA_CONVERSATION_FIND))(
														 interaction, CONVERSATION_KIND, uniqueId, CONVERSATION_SLOT, -1, 0
													 )
												 : NULL;
}

// Waits for the conversation "cehp" starts.
static uint8_t *awaitConversation(const Planning *planning, const Talker *talker) {
	for (int waited = 0; waited < REPLY_TIMEOUT_MS; waited += REPLY_POLL_MS) {
		Sleep(REPLY_POLL_MS);
		Find find = {.planning = planning, .talker = talker};
		if (freeze_run(findConversation, &find) == FREEZE_OK && find.conversation) {
			return find.conversation;
		}
	}
	return NULL;
}

// The conversation's lines (begin, end), or false. The game drops the conversation from the
// manager's list once the talk has its final reply, so this reads the object found earlier, while
// it is still the conversation (its vtable).
static bool conversationLines(const uint8_t *conversation, uint8_t **lines[2]) {
	uint8_t *vtable = NULL;
	return memory_readPointer(conversation, 0, &vtable) &&
				 vtable == game_address(RVA_CONVERSATION_VTABLE) &&
				 memory_read(conversation + CONVERSATION_LINES, lines, 2 * sizeof *lines) &&
				 lines[1] >= lines[0];
}

static Line readLine(uint8_t *line) {
	Line l = {.line = line};
	(void)memory_read(line + LINE_SPEAKER, &l.speaker, sizeof l.speaker);
	(void)memory_read(line + LINE_ID, &l.id, sizeof l.id);
	return l;
}

// The conversation's last line, or one with a NULL line.
static Line lastLine(const uint8_t *conversation) {
	uint8_t **lines[2] = {NULL, NULL};
	uint8_t *line = NULL;
	if (conversationLines(conversation, lines) && lines[1] > lines[0] &&
			memory_readPointer(lines[1] - 1, 0, &line)) {
		return readLine(line);
	}
	return (Line){0};
}

// Waits for the player's reply after `before` (the last line when the manager spoke): his first
// reply line after it (an accepted talk adds a closing line after the reply).
static bool awaitReply(const uint8_t *conversation, Talker *talker, const uint8_t *before) {
	uint32_t player = personReference(talker->person);
	for (int waited = 0; waited < REPLY_TIMEOUT_MS; waited += REPLY_POLL_MS) {
		Sleep(REPLY_POLL_MS);
		uint8_t **lines[2] = {NULL, NULL};
		if (!conversationLines(conversation, lines)) {
			continue;
		}
		bool after = before == NULL;
		for (uint8_t **l = lines[0]; l < lines[1]; ++l) {
			uint8_t *pointer = NULL;
			if (!memory_readPointer(l, 0, &pointer)) {
				break;
			}
			Line line = readLine(pointer);
			if (!after) {
				after = pointer == before;
			} else if (line.speaker == player) {
				talker->line = line.id;
				if (trainingTalk_replyOf(line.id, &talker->reply)) {
					return true;
				}
			}
		}
	}
	log_message(
		"training_talks: no reply from %s: conversation %p, last player line %u",
		talker->name,
		(const void *)conversation,
		talker->line
	);
	return false;
}

static int16_t topicId(TalkTopic topic) {
	return topic == TALK_PRAISE ? TALK_TOPIC_PRAISE : TALK_TOPIC_CRITICISE;
}

// "cehp" as the quick chat sends it when it opens on a topic: the player, the manager, no objects,
// the topic, flag 1, 0 (captured from the game for praise).
static bool startConversation(const Planning *planning, const Talker *talker) {
	static const uint8_t noObjects[] = {0xFF, 0xFF};
	static const uint8_t flags[] = {1, 0, 0};
	int16_t topic = topicId(talker->plan.topic);
	Payload p = {0};
	put(&p, noObjects, sizeof noObjects);
	put(&p, &topic, sizeof topic);
	put(&p, flags, sizeof flags);
	Post post = {
		.fourcc = FOURCC_START,
		.people = {talker->person, planning->managerPerson},
		.payload = &p,
	};
	return freeze_run(postMessage, &post) == FREEZE_OK && post.sent;
}

// Starts the chat, greets, says the opener, backs down if the plan says so and ends the chat.
static Outcome holdTalk(const Planning *planning, Talker *talker) {
	const TalkPlan *plan = &talker->plan;
	Payload opening = participants(planning, talker);
	if (!startConversation(planning, talker) || !send(FOURCC_OPEN, &opening)) {
		return OUTCOME_FAILED;
	}
	uint8_t *conversation = awaitConversation(planning, talker);
	if (!conversation) {
		return OUTCOME_NO_CONVERSATION;
	}
	if (plan->gesture != TALK_NO_GESTURE) {
		Payload greeting = participants(planning, talker);
		put(&greeting, &trainingTalk_gestureIds[plan->topic][plan->gesture], 1);
		if (!send(FOURCC_GESTURE, &greeting)) {
			return OUTCOME_FAILED;
		}
	}
	int32_t opener = plan->topic == TALK_PRAISE ? TALK_LINE_PRAISE : TALK_LINE_CRITICISE;
	uint8_t *before = lastLine(conversation).line;
	if (!sendLine(planning, talker, opener)) {
		return OUTCOME_FAILED;
	}
	Outcome outcome = awaitReply(conversation, talker, before) ? OUTCOME_REPLIED : OUTCOME_NO_REPLY;
	if (outcome == OUTCOME_REPLIED && plan->backDown &&
			(talker->reply == TALK_REJECTED || talker->reply == TALK_OVERUSED)) {
		before = lastLine(conversation).line;
		if (!sendLine(planning, talker, TALK_LINE_BACK_DOWN)) {
			return OUTCOME_FAILED;
		}
		outcome = awaitReply(conversation, talker, before) ? OUTCOME_REPLIED : OUTCOME_NO_REPLY;
	}
	bool accepted = outcome == OUTCOME_REPLIED &&
									(talker->reply == TALK_POSITIVE || talker->reply == TALK_QUESTIONED);
	Payload closing = participants(planning, talker);
	Payload ending = participants(planning, talker);
	int16_t topic = topicId(plan->topic);
	put(&ending, &topic, sizeof topic);
	if ((accepted && !send(FOURCC_CLOSE, &closing)) || !send(FOURCC_END, &ending)) {
		return OUTCOME_FAILED;
	}
	return outcome;
}

// The club's players, in the order of the people list.
static bool collectPlayers(const uint8_t *club, Planning *planning) {
	PeopleIndex people;
	if (!database_loadPeople(&people)) {
		return false;
	}
	bool ok = true;
	size_t capacity = 0;
	for (size_t i = 0; ok && i < people.count; ++i) {
		uint8_t *person = people.people[i].address;
		uint8_t *player = database_playerRecord(person);
		uint8_t *contract = NULL;
		uint8_t *team = NULL;
		uint8_t *teamClub = NULL;
		if (!player || !memory_readPointer(person, PERSON_CONTRACT, &contract) ||
				!memory_readPointer(contract, CONTRACT_TEAM, &team) ||
				!memory_readPointer(team, TEAM_CLUB, &teamClub) || teamClub != club) {
			continue;
		}
		if (planning->count == capacity) {
			capacity = capacity ? capacity * 2 : 64;
			Talker *grown = realloc(planning->talkers, capacity * sizeof *grown);
			if (!grown) {
				ok = false;
				break;
			}
			planning->talkers = grown;
		}
		Talker *talker = &planning->talkers[planning->count++];
		*talker = (Talker){.player = player, .person = person};
		if (!database_personName(person, talker->name, sizeof talker->name)) {
			(void)snprintf(talker->name, sizeof talker->name, "(UID %u)", people.people[i].uniqueId);
		}
	}
	database_freePeople(&people);
	return ok;
}

static int compareTalkers(const void *a, const void *b) {
	const Talker *x = a;
	const Talker *y = b;
	return strcmp(x->name, y->name);
}

static bool appendLine(ByteBuffer *out, const char *format, ...)
	__attribute__((format(gnu_printf, 2, 3)));

static bool appendLine(ByteBuffer *out, const char *format, ...) {
	char line[512];
	va_list args;
	va_start(args, format);
	int length = vsnprintf(line, sizeof line, format, args);
	va_end(args);
	return length > 0 && (size_t)length < sizeof line && buffer_append(out, line, (size_t)length);
}

// What happened when the talk was held ("" in a dry run).
static void describeOutcome(const Talker *t, char *out, size_t size) {
	switch (t->outcome) {
		case OUTCOME_NONE: out[0] = 0; break;
		case OUTCOME_REPLIED:
			(void)snprintf(out, size, "%s (line %u)", replyNames[t->reply], t->line);
			break;
		case OUTCOME_NO_CONVERSATION: (void)snprintf(out, size, "the chat did not start"); break;
		case OUTCOME_NO_REPLY: (void)snprintf(out, size, "no reply (last line %u)", t->line); break;
		case OUTCOME_FAILED: (void)snprintf(out, size, "failed to send"); break;
	}
}

static bool formatTable(const Planning *planning, bool dryRun, ByteBuffer *out, size_t *planned) {
	*planned = 0;
	bool ok = appendLine(
		out,
		"%-30s %6s  %-9s %-15s %-9s %-10s %-13s %s\n",
		"Player",
		"Rating",
		"Talk",
		"Gesture",
		"Back down",
		"Reply",
		"Accept/resist",
		dryRun ? "" : "Held"
	);
	for (size_t i = 0; ok && i < planning->count; ++i) {
		const Talker *t = &planning->talkers[i];
		const TalkPlan *plan = &t->plan;
		char held[64];
		describeOutcome(t, held, sizeof held);
		if (!t->read) {
			ok = appendLine(out, "%-30s cannot read the player's inputs\n", t->name);
		} else if (!plan->talk) {
			bool offered = !t->inputs.unavailable[TALK_PRAISE] || !t->inputs.unavailable[TALK_CRITICISE];
			ok = appendLine(
				out,
				"%-30s %6.2f  %-9s %s\n",
				t->name,
				(double)t->inputs.rating,
				"none",
				offered ? "" : "(the game offers no training talk now)"
			);
		} else {
			++*planned;
			char scores[16];
			(void)snprintf(scores, sizeof scores, "%d/%d", plan->result.accept, plan->result.resist);
			ok = appendLine(
				out,
				"%-30s %6.2f  %-9s %-15s %-9s %-10s %-13s %s\n",
				t->name,
				(double)t->inputs.rating,
				plan->topic == TALK_PRAISE ? "praise" : "criticise",
				trainingTalk_gestureNames[plan->topic][plan->gesture],
				plan->backDown ? "yes" : "no",
				replyNames[plan->result.reply],
				scores,
				held
			);
		}
	}
	return ok && appendLine(
								 out,
								 "\nBack down: when he pushes back, pick the top option.\n"
								 "* accepts but questions it: what this does to morale isn't known yet.\n"
							 );
}

static void logInputs(const Talker *t) {
	const TalkInputs *in = &t->inputs;
	log_message(
		"training_talks: %s: A0 %d R0 %d f %.4f (%d) Prof %d Amb %d Loy %d Temp %d Contr %d "
		"recent %d/%d tone %d/%d/%d %d/%d/%d",
		t->name,
		in->baseAccept,
		in->baseResist,
		(double)in->rating,
		in->trainingRating,
		in->professionalism,
		in->ambition,
		in->loyalty,
		in->temperament,
		in->controversy,
		in->recent[TALK_PRAISE],
		in->recent[TALK_CRITICISE],
		in->tone[TALK_PRAISE][1],
		in->tone[TALK_PRAISE][2],
		in->tone[TALK_PRAISE][3],
		in->tone[TALK_CRITICISE][1],
		in->tone[TALK_CRITICISE][2],
		in->tone[TALK_CRITICISE][3]
	);
}

// Holds the planned talks in table order; returns how many got a reply.
static size_t holdAll(Planning *planning) {
	size_t replied = 0;
	for (size_t i = 0; i < planning->count; ++i) {
		Talker *t = &planning->talkers[i];
		if (!t->read || !t->plan.talk) {
			continue;
		}
		t->outcome = holdTalk(planning, t);
		replied += t->outcome == OUTCOME_REPLIED;
		log_message("training_talks: %s: outcome %d, line %u", t->name, (int)t->outcome, t->line);
		if (t->outcome >= OUTCOME_NO_CONVERSATION) {
			break; // the game isn't answering: don't open 70 more chats that hang the same way
		}
	}
	return replied;
}

void jobs_trainingTalks(const Job *job) {
	uint8_t *team = NULL;
	uint8_t *club = NULL;
	char error[256] = "";
	if (!database_findTeam(job->team, &team, error, sizeof error)) {
		job_writeResult("error: %s", error);
		return;
	}
	uint8_t *managerTeam = NULL;
	uint8_t *managerClub = NULL;
	Planning planning = {
		.manager = database_findHumanManager(&managerTeam),
		.managerPerson = database_findHumanPerson(),
	};
	if (!memory_readPointer(team, TEAM_CLUB, &club) ||
			!memory_readPointer(game_address(RVA_TRAINING_MANAGER), 0, &planning.trainingManager) ||
			!planning.trainingManager || !planning.manager || !planning.managerPerson ||
			!memory_readPointer(managerTeam, TEAM_CLUB, &managerClub)) {
		job_writeResult("error: cannot read the club or the manager; is a save loaded?");
		return;
	}
	if (managerClub != club) {
		job_writeResult("error: you can only talk to your own club's players");
		return;
	}
	ByteBuffer text = {0};
	size_t planned = 0;
	size_t replied = 0;
	if (!collectPlayers(club, &planning)) {
		job_writeResult("error: out of memory listing the club's players");
	} else if (planning.count == 0) {
		job_writeResult("error: the club has no players");
	} else {
		FreezeResult frozen = freeze_run(planAll, &planning);
		qsort(planning.talkers, planning.count, sizeof *planning.talkers, compareTalkers);
		for (size_t i = 0; frozen == FREEZE_OK && i < planning.count; ++i) {
			logInputs(&planning.talkers[i]);
		}
		if (frozen == FREEZE_OK && !job->dryRun) {
			initSender();
			replied = holdAll(&planning);
		}
		if (frozen == FREEZE_NOT_PAUSED) {
			job_writeResult("error: cannot pause the game's threads; is the game idle? See harness.log");
		} else if (frozen == FREEZE_TIMED_OUT) {
			job_writeResult("error: the planning outlasted the watchdog; restart FM24. See harness.log");
		} else if (!formatTable(&planning, job->dryRun, &text, &planned)) {
			job_writeResult("error: out of memory writing the plan");
		} else if (!files_write(job->output, text.data, text.length)) {
			job_writeResult("error: cannot write the plan; see harness.log");
		} else if (job->dryRun) {
			job_writeResult("ok: %zu players, %zu talks planned", planning.count, planned);
		} else {
			job_writeResult(
				"ok: %zu players, %zu talks planned, %zu replied", planning.count, planned, replied
			);
		}
	}
	buffer_free(&text);
	free(planning.talkers);
}
