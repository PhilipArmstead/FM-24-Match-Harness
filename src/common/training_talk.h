// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

// How a player reacts to the manager praising (topic 1007) or criticising (1001) his training, as
// the game's evaluator sub_144D08770 decides it, and the talk to give each player
// (knowledge-base/FM24 Training — Attribute Growth.md, section 22). The DLL reads the inputs from
// the game; the decision is here so it can be tested without it.
#pragma once

#include <stdbool.h>
#include <stdint.h>


typedef enum TalkTopic { TALK_PRAISE, TALK_CRITICISE, TALK_TOPICS } TalkTopic;

// The training quick chat's three greeting gestures, which depend on the topic
// (trainingTalk_gestureIds); TALK_NO_GESTURE adds nothing.
typedef enum TalkGesture {
	TALK_NO_GESTURE,
	TALK_GESTURE_1,
	TALK_GESTURE_2,
	TALK_GESTURE_3,
	TALK_GESTURES,
} TalkGesture;

typedef enum TalkReply {
	TALK_REJECTED,   // pushes back (reason 345); backing down may still end it positively
	TALK_OVERUSED,   // pushes back as overused (reason 457)
	TALK_QUESTIONED, // accepts but questions it (1758/1263); its effect has not been measured
	TALK_POSITIVE,
} TalkReply;

enum {
	TALK_TOPIC_PRAISE = 1007,
	TALK_TOPIC_CRITICISE = 1001,
	TALK_OVERUSE_DAYS = 30, // sub_1429E97A0's window for both topics
	TALK_OVERUSE_CAP = 3,
	// The manager's lines (the conversation's line ids, as the quick chat sends them).
	TALK_LINE_PRAISE = 1750,
	TALK_LINE_CRITICISE = 1250,
	TALK_LINE_BACK_DOWN = 1795, // seen after a praise push-back
};

// The game's ids of each topic's gestures (0: none): praise offers put arm around, pat on shoulder
// and handshake; criticism offers point finger, beckon with hand and put arm around.
extern const uint8_t trainingTalk_gestureIds[TALK_TOPICS][TALK_GESTURES];
extern const char *const trainingTalk_gestureNames[TALK_TOPICS][TALK_GESTURES];

typedef struct TalkInputs {
	int baseAccept;     // A0, sub_144F41100
	int baseResist;     // R0, sub_144F41650
	float rating;       // the UI's decimal training rating (sub_1438CD8B0); 0 if it has none yet
	int trainingRating; // the u8 rating, used when `rating` is 0
	int professionalism, ambition, loyalty, temperament, controversy; // 1-20
	int recent[TALK_TOPICS];              // talks on the topic in the last 30 days (sub_1433D4FC0)
	int tone[TALK_TOPICS][TALK_GESTURES]; // each gesture's T (-10..10, sub_143164170); [t][0] is 0
	bool unavailable[TALK_TOPICS];        // the game doesn't offer the topic now (sub_1433B0870)
} TalkInputs;

typedef struct TalkResult {
	int accept, resist;             // after the bonus and gesture: the reply compares these
	int storedAccept, storedResist; // as a follow-up starts from them (before the bonus and gesture)
	bool disagrees;                 // the player thinks the opposite of the talk (reason 345)
	bool overused;                  // reason 457
	TalkReply reply;
} TalkResult;

typedef struct TalkPlan {
	bool talk; // false: nothing is predicted to be accepted
	TalkTopic topic;
	TalkGesture gesture;
	bool backDown;     // push-back expected: back down (the top option) to end positively
	TalkResult result; // the reply that ends the talk (after backing down, if any)
} TalkPlan;

TalkResult trainingTalk_evaluate(const TalkInputs *inputs, TalkTopic topic, TalkGesture gesture);

// The reply after a push-back to `first` when the manager backs down (context 327).
TalkResult trainingTalk_backDown(
	const TalkInputs *inputs,
	TalkTopic topic,
	TalkGesture gesture,
	const TalkResult *first
);

// The best talk the game offers: a positive reply, else praise then back down, else a questioned
// acceptance.
// Within each, no gesture unless one changes the reply, then the widest margin.
TalkPlan trainingTalk_plan(const TalkInputs *inputs);

// What the player's reply line means; false for a line not seen yet.
bool trainingTalk_replyOf(unsigned line, TalkReply *reply);
