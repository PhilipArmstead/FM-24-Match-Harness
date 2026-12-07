// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "training_talk.h"

#include <stddef.h>


enum {
	PRAISE_BONUS = 25,
	OVERUSED_PRAISE_BONUS = 12,
	TONE_WEIGHT = 2, // k for topics 1000-1106
	NOT_PLANNED = 0,
	PLAN_QUESTIONED = 1,
	PLAN_BACK_DOWN = 2,
	PLAN_POSITIVE = 3,
};

const uint8_t trainingTalk_gestureIds[TALK_TOPICS][TALK_GESTURES] = {{0, 12, 11, 26},
	{0, 2, 13, 12}};
const char *const trainingTalk_gestureNames[TALK_TOPICS][TALK_GESTURES] = {
	{"none", "arm around", "pat on shoulder", "handshake"},
	{"none", "point finger", "beckon", "arm around"},
};

// Reply lines seen (knowledge base, section 22): the topics' replies, then back-down follow-ups.
static const struct {
	uint16_t first, last;
	TalkReply reply;
} replies[] = {
	{1755, 1757, TALK_POSITIVE},
	{1758, 1758, TALK_QUESTIONED},
	{1760, 1762, TALK_REJECTED},
	{1764, 1764, TALK_OVERUSED},
	{1260, 1262, TALK_POSITIVE},
	{1263, 1263, TALK_QUESTIONED},
	{1265, 1267, TALK_REJECTED},
	{1255, 1255, TALK_OVERUSED},
	{1840, 1840, TALK_POSITIVE},
	{1842, 1842, TALK_POSITIVE},
	{1847, 1847, TALK_REJECTED},
};

// S: how far the rating supports the talk (positive) or contradicts it (negative).
static int judgement(const TalkInputs *inputs, TalkTopic topic) {
	int base = inputs->rating != 0.0f ? (int)((inputs->rating - 7.0f) * 100.0f / 1.5f)
																		: (100 * inputs->trainingRating - 1000) / 5;
	float p = (float)(inputs->professionalism + inputs->ambition) / 40.0f;
	return topic == TALK_PRAISE ? base - (int)(20.0f * p) : -((int)(50.0f * (1.0f - p)) + base);
}

// The praise bonus and the gesture, then the reply.
static void finish(const TalkInputs *inputs, TalkTopic topic, TalkGesture gesture, TalkResult *r) {
	r->accept = r->storedAccept;
	r->resist = r->storedResist;
	int tone = TONE_WEIGHT * inputs->tone[topic][gesture];
	if (tone < 0) {
		r->resist -= tone;
	}
	if (topic == TALK_PRAISE) {
		r->accept += r->overused ? OVERUSED_PRAISE_BONUS : PRAISE_BONUS;
	}
	if (tone > 0) {
		r->accept += tone;
	}
	if (r->accept >= r->resist) {
		r->reply = r->disagrees ? TALK_QUESTIONED : TALK_POSITIVE;
	} else {
		r->reply = r->overused ? TALK_OVERUSED : TALK_REJECTED;
	}
}

TalkResult trainingTalk_evaluate(const TalkInputs *inputs, TalkTopic topic, TalkGesture gesture) {
	TalkResult r = {.storedAccept = inputs->baseAccept, .storedResist = inputs->baseResist};
	int s = judgement(inputs, topic);
	if (s >= 0) {
		r.storedAccept += s;
	} else {
		r.storedResist -= s;
		r.disagrees = true;
	}
	int n = inputs->recent[topic] < TALK_OVERUSE_CAP ? inputs->recent[topic] : TALK_OVERUSE_CAP;
	if (n > 0) {
		float rate = (float)(inputs->controversy - inputs->professionalism + 21) * 0.015f + 0.4f;
		int added = (int)(rate * 100.0f) * n / 3;
		r.overused = added > r.storedResist - r.storedAccept;
		r.storedResist += added;
	}
	finish(inputs, topic, gesture, &r);
	return r;
}

TalkResult trainingTalk_backDown(
	const TalkInputs *inputs,
	TalkTopic topic,
	TalkGesture gesture,
	const TalkResult *first
) {
	// A follow-up skips the judgement and overuse, so the reason and disagreement are gone.
	int sum = inputs->professionalism + inputs->loyalty + inputs->temperament;
	TalkResult r = {
		.storedAccept = first->storedAccept + 100 * sum / 60,
		.storedResist = first->storedResist,
	};
	finish(inputs, topic, gesture, &r);
	return r;
}

static int rank(const TalkPlan *plan) {
	if (!plan->talk) {
		return NOT_PLANNED;
	}
	if (plan->result.reply == TALK_QUESTIONED) {
		return PLAN_QUESTIONED;
	}
	return plan->backDown ? PLAN_BACK_DOWN : PLAN_POSITIVE;
}

static bool better(const TalkPlan *candidate, const TalkPlan *best) {
	int a = rank(candidate);
	int b = rank(best);
	if (a != b) {
		return a > b;
	}
	if ((candidate->gesture == TALK_NO_GESTURE) != (best->gesture == TALK_NO_GESTURE)) {
		return candidate->gesture == TALK_NO_GESTURE; // a gesture only adds risk
	}
	return candidate->result.accept - candidate->result.resist >
				 best->result.accept - best->result.resist;
}

TalkPlan trainingTalk_plan(const TalkInputs *inputs) {
	TalkPlan best = {0};
	for (int topic = 0; topic < TALK_TOPICS; ++topic) {
		for (int gesture = 0; gesture < TALK_GESTURES && !inputs->unavailable[topic]; ++gesture) {
			TalkPlan candidate = {
				.talk = true,
				.topic = (TalkTopic)topic,
				.gesture = (TalkGesture)gesture,
				.result = trainingTalk_evaluate(inputs, (TalkTopic)topic, (TalkGesture)gesture),
			};
			TalkReply reply = candidate.result.reply;
			if (topic == TALK_PRAISE && (reply == TALK_REJECTED || reply == TALK_OVERUSED)) {
				candidate.backDown = true;
				candidate.result =
					trainingTalk_backDown(inputs, (TalkTopic)topic, (TalkGesture)gesture, &candidate.result);
			}
			reply = candidate.result.reply;
			candidate.talk = reply == TALK_POSITIVE || reply == TALK_QUESTIONED;
			if (candidate.talk && better(&candidate, &best)) {
				best = candidate;
			}
		}
	}
	return best;
}

bool trainingTalk_replyOf(unsigned line, TalkReply *reply) {
	for (size_t i = 0; i < sizeof replies / sizeof replies[0]; ++i) {
		if (line >= replies[i].first && line <= replies[i].last) {
			*reply = replies[i].reply;
			return true;
		}
	}
	return false;
}
