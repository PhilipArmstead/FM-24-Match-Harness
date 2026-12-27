// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "role_ratings.h"

#include "development_format.h"

#include <string.h>


enum { MINIMUM_FAMILIARITY = 15, PERSONALITY_TRAITS = 8 };

// The attributes in database order, then the personality traits: FM-Player-Rater's names and order,
// so that its tables can be copied here as they are.
enum {
	ATTR_CRO,
	ATTR_DRI,
	ATTR_FIN,
	ATTR_HEA,
	ATTR_LON,
	ATTR_MAR,
	ATTR_OTB,
	ATTR_PAS,
	ATTR_PEN,
	ATTR_TCK,
	ATTR_VIS,
	ATTR_HAN,
	ATTR_AER,
	ATTR_CMD,
	ATTR_COM,
	ATTR_KIC,
	ATTR_THR,
	ATTR_ANT,
	ATTR_DEC,
	ATTR_ONE,
	ATTR_POS,
	ATTR_REF,
	ATTR_FIR,
	ATTR_TEC,
	ATTR_LEF,
	ATTR_RIG,
	ATTR_FLA,
	ATTR_COR,
	ATTR_TEA,
	ATTR_WOR,
	ATTR_LTH,
	ATTR_ECC,
	ATTR_TRO,
	ATTR_TTP,
	ATTR_ACC,
	ATTR_FRE,
	ATTR_STR,
	ATTR_STA,
	ATTR_PAC,
	ATTR_JUM,
	ATTR_LDR,
	ATTR_DIR,
	ATTR_BAL,
	ATTR_BRA,
	ATTR_CON,
	ATTR_AGG,
	ATTR_AGI,
	ATTR_IMP,
	ATTR_INJ,
	ATTR_VER,
	ATTR_NAT,
	ATTR_DET,
	ATTR_CMP,
	ATTR_CNT,
	ATTR_ADA,
	ATTR_AMB,
	ATTR_LOY,
	ATTR_PRE,
	ATTR_PRO,
	ATTR_SPO,
	ATTR_TEM,
	ATTR_CNY,
	ATTRIBUTE_COUNT,
};

typedef struct RoleWeight {
	float weight;
	uint8_t attribute;
} RoleWeight;

// Jumping Reach is scored separately from the tables below, because it costs nothing more below 10.
#define ADVANCED_FORWARD_JUMPING_REACH 0.01708f
#define DEFENSIVE_MIDFIELDER_JUMPING_REACH 0.00787f
#define BALL_PLAYING_DEFENDER_JUMPING_REACH 0.01182f
#define FULL_BACK_JUMPING_REACH 0.01185f
#define INSIDE_FORWARD_JUMPING_REACH 0.0184f
#define INSIDE_FORWARD_LOW_JUMPING_REACH 0.0086110f // below 10
#define INSIDE_FORWARD_WEAK_FOOT 0.0014587f
#define INSIDE_FORWARD_PACE_ACCELERATION 0.000123828f
#define ATTACKING_MIDFIELDER_JUMPING_REACH 0.0066372f
#define ATTACKING_MIDFIELDER_WEAK_FOOT 0.0010591f
#define ATTACKING_MIDFIELDER_PACE_ACCELERATION 0.000091048f

static const RoleWeight advancedForwardWeights[] = {
	{0.02415f, ATTR_ACC},
	{0.02120f, ATTR_PAC},
	{0.00671f, ATTR_BAL},
	{0.00656f, ATTR_WOR},
	{0.00580f, ATTR_STR},
	{0.00552f, ATTR_DRI},
	{0.00551f, ATTR_FIN},
	{0.00436f, ATTR_CNT},
	{0.00412f, ATTR_AGI},
	{0.00385f, ATTR_ANT},
	{0.00348f, ATTR_CON},
	{0.00321f, ATTR_STA},
	{0.00221f, ATTR_TCK},
	{0.00206f, ATTR_FIR},
	{0.00196f, ATTR_CMP},
	{0.00172f, ATTR_HEA},
	{0.00146f, ATTR_TEC},
	{0.00140f, ATTR_TEA},
	{0.00137f, ATTR_CRO},
	{0.00131f, ATTR_LON},
	{0.00122f, ATTR_VIS},
	{0.00114f, ATTR_DET},
	{0.00112f, ATTR_NAT},
	{0.00050f, ATTR_BRA},
	{0.00037f, ATTR_PAS},
	{0.00015f, ATTR_OTB},
	{-0.00017f, ATTR_POS},
	{-0.00024f, ATTR_FLA},
	{-0.00031f, ATTR_DEC},
	{-0.00040f, ATTR_DIR},
	{-0.00042f, ATTR_MAR},
	{-0.00049f, ATTR_AGG},
};

static const RoleWeight defensiveMidfielderWeights[] = {
	{0.01733f, ATTR_PAC},
	{0.01655f, ATTR_ACC},
	{0.00461f, ATTR_DRI},
	{0.00412f, ATTR_AGI},
	{0.00401f, ATTR_STA},
	{0.00352f, ATTR_LON},
	{0.00298f, ATTR_ANT},
	{0.00289f, ATTR_BAL},
	{0.00272f, ATTR_PAS},
	{0.00267f, ATTR_CON},
	{0.00262f, ATTR_CMP},
	{0.00259f, ATTR_WOR},
	{0.00256f, ATTR_CNT},
	{0.00142f, ATTR_STR},
	{0.00137f, ATTR_DEC},
	{0.00117f, ATTR_DET},
	{0.00095f, ATTR_FIR},
	{0.00076f, ATTR_NAT},
	{0.00049f, ATTR_TEA},
	{0.00046f, ATTR_POS},
	{0.00043f, ATTR_CRO},
	{0.00041f, ATTR_TCK},
	{0.00029f, ATTR_MAR},
	{0.00018f, ATTR_TEC},
	{-0.00009f, ATTR_FIN},
	{-0.00022f, ATTR_FLA},
	{-0.00025f, ATTR_BRA},
	{-0.00035f, ATTR_OTB},
	{-0.00059f, ATTR_VIS},
	{-0.00089f, ATTR_HEA},
	{-0.00139f, ATTR_AGG},
	{-0.00156f, ATTR_DIR},
};

static const RoleWeight sweeperKeeperWeights[] = {
	{0.03746f, ATTR_AGI},
	{0.03426f, ATTR_REF},
	{0.01233f, ATTR_ACC},
	{0.01075f, ATTR_AER},
	{0.00440f, ATTR_CNT},
	{0.00394f, ATTR_DET},
	{0.00346f, ATTR_PAC},
	{0.00305f, ATTR_HAN},
	{0.00251f, ATTR_CON},
	{0.00231f, ATTR_CMD},
	{0.00118f, ATTR_FIR},
	{0.00092f, ATTR_ANT},
	{0.00083f, ATTR_DEC},
	{0.00081f, ATTR_ONE},
	{0.00077f, ATTR_BRA},
	{0.00066f, ATTR_AGG},
	{0.00066f, ATTR_WOR},
	{0.00061f, ATTR_TEA},
	{0.00051f, ATTR_TEC},
	{0.00039f, ATTR_THR},
	{0.00030f, ATTR_PAS},
	{0.00016f, ATTR_CMP},
	{0.00014f, ATTR_KIC},
	{0.00014f, ATTR_COM},
	{0.00005f, ATTR_VIS},
};

static const RoleWeight ballPlayingDefenderWeights[] = {
	{0.01414f, ATTR_PAC},
	{0.01286f, ATTR_ACC},
	{0.00530f, ATTR_DRI},
	{0.00425f, ATTR_BAL},
	{0.00327f, ATTR_CNT},
	{0.00317f, ATTR_ANT},
	{0.00313f, ATTR_STR},
	{0.00253f, ATTR_WOR},
	{0.00232f, ATTR_AGI},
	{0.00205f, ATTR_CON},
	{0.00180f, ATTR_TCK},
	{0.00169f, ATTR_DET},
	{0.00149f, ATTR_HEA},
	{0.00132f, ATTR_PAS},
	{0.00131f, ATTR_POS},
	{0.00129f, ATTR_CMP},
	{0.00124f, ATTR_STA},
	{0.00113f, ATTR_AGG},
	{0.00090f, ATTR_FIR},
	{0.00073f, ATTR_BRA},
	{0.00068f, ATTR_VIS},
	{0.00047f, ATTR_DEC},
	{0.00023f, ATTR_TEC},
	{0.00019f, ATTR_MAR},
	{0.00004f, ATTR_CRO},
	{-0.00008f, ATTR_LON},
	{-0.00013f, ATTR_FIN},
	{-0.00015f, ATTR_TEA},
	{-0.00024f, ATTR_FLA},
	{-0.00032f, ATTR_DIR},
	{-0.00040f, ATTR_OTB},
};

static const RoleWeight fullBackWeights[] = {
	{0.03107f, ATTR_PAC},
	{0.02468f, ATTR_ACC},
	{0.00753f, ATTR_STA},
	{0.00685f, ATTR_DRI},
	{0.00596f, ATTR_AGI},
	{0.00461f, ATTR_DET},
	{0.00399f, ATTR_WOR},
	{0.00371f, ATTR_ANT},
	{0.00342f, ATTR_CNT},
	{0.00303f, ATTR_BAL},
	{0.00283f, ATTR_CON},
	{0.00252f, ATTR_STR},
	{0.00217f, ATTR_LON},
	{0.00215f, ATTR_FIN},
	{0.00192f, ATTR_HEA},
	{0.00182f, ATTR_DEC},
	{0.00154f, ATTR_CRO},
	{0.00140f, ATTR_MAR},
	{0.00122f, ATTR_FIR},
	{0.00117f, ATTR_POS},
	{0.00067f, ATTR_AGG},
	{0.00049f, ATTR_LTH},
	{0.00033f, ATTR_PAS},
	{0.00012f, ATTR_TCK},
	{0.00009f, ATTR_TEA},
};

// FM27's WM / W weights on straight lines, per point from 10 (see insideForward)
static const RoleWeight insideForwardWeights[] = {
	{0.0199364f, ATTR_PAC},
	{0.0163132f, ATTR_ACC},
	{0.0092227f, ATTR_STA},
	{0.0068700f, ATTR_DRI},
	{0.0066818f, ATTR_ANT},
	{0.0055525f, ATTR_STR},
	{0.0052231f, ATTR_CNT},
	{0.0048937f, ATTR_FIN},
	{0.0035762f, ATTR_BAL},
	{0.0035762f, ATTR_LON},
	{0.0033409f, ATTR_PRE},
	{0.0025410f, ATTR_CON},
	{0.0022586f, ATTR_AGI},
	{0.0019292f, ATTR_WOR},
	{0.0015058f, ATTR_PRO},
	{0.0009882f, ATTR_VIS},
	{0.0007999f, ATTR_SPO},
};

// FM27's AM weights on straight lines, per point from 10 (see attackingMidfielder)
static const RoleWeight attackingMidfielderWeights[] = {
	{0.0136702f, ATTR_PAC},
	{0.0128229f, ATTR_ACC},
	{0.0064960f, ATTR_STA},
	{0.0046602f, ATTR_ANT},
	{0.0044130f, ATTR_DRI},
	{0.0043424f, ATTR_STR},
	{0.0035657f, ATTR_CNT},
	{0.0034951f, ATTR_FIN},
	{0.0026478f, ATTR_BAL},
	{0.0025419f, ATTR_LON},
	{0.0025066f, ATTR_PRE},
	{0.0021183f, ATTR_AGI},
	{0.0019064f, ATTR_CON},
	{0.0014828f, ATTR_WOR},
	{0.0011297f, ATTR_PRO},
	{0.0009885f, ATTR_VIS},
	{0.0006002f, ATTR_SPO},
};

#define WEIGHTED(attributes, weights)                                                              \
	weighted(attributes, weights, sizeof(weights) / sizeof *(weights))

// An attribute's points above 10 on the 1-20 scale.
static float points(const uint8_t *attributes, unsigned attribute) {
	return (float)attributes[attribute] / 5.f - 10.f;
}

static float weakFoot(const uint8_t *attributes) {
	float left = points(attributes, ATTR_LEF);
	float right = points(attributes, ATTR_RIG);
	return left < right ? left : right;
}

// Jumping Reach's points; below 10 it costs nothing more.
static float leap(const uint8_t *attributes) {
	float jumping = points(attributes, ATTR_JUM);
	return jumping > 0.f ? jumping : 0.f;
}

static float weighted(const uint8_t *attributes, const RoleWeight *weights, size_t count) {
	float score = 0.f;
	for (size_t i = 0; i < count; ++i) {
		score += weights[i].weight * points(attributes, weights[i].attribute);
	}
	return score;
}

static float sweeperKeeper(const uint8_t *attributes) {
	return 0.00021f * weakFoot(attributes) + WEIGHTED(attributes, sweeperKeeperWeights);
}

static float fullBack(const uint8_t *attributes) {
	return WEIGHTED(attributes, fullBackWeights) + FULL_BACK_JUMPING_REACH * leap(attributes);
}

// One who stays back at corners.
static float ballPlayingDefender(const uint8_t *attributes) {
	float jumping = BALL_PLAYING_DEFENDER_JUMPING_REACH - 0.00045f * points(attributes, ATTR_HEA);
	return -0.00033f * weakFoot(attributes) + WEIGHTED(attributes, ballPlayingDefenderWeights) +
				 jumping * leap(attributes);
}

static float defensiveMidfielder(const uint8_t *attributes) {
	return 0.00088f * weakFoot(attributes) + WEIGHTED(attributes, defensiveMidfielderWeights) +
				 DEFENSIVE_MIDFIELDER_JUMPING_REACH * leap(attributes);
}

static float attackingMidfielder(const uint8_t *attributes) {
	return ATTACKING_MIDFIELDER_WEAK_FOOT * weakFoot(attributes) +
				 ATTACKING_MIDFIELDER_JUMPING_REACH * points(attributes, ATTR_JUM) +
				 WEIGHTED(attributes, attackingMidfielderWeights) +
				 ATTACKING_MIDFIELDER_PACE_ACCELERATION * points(attributes, ATTR_PAC) *
					 points(attributes, ATTR_ACC);
}

static float insideForward(const uint8_t *attributes) {
	float jumping = points(attributes, ATTR_JUM);
	return INSIDE_FORWARD_WEAK_FOOT * weakFoot(attributes) +
				 (jumping > 0.f ? INSIDE_FORWARD_JUMPING_REACH : INSIDE_FORWARD_LOW_JUMPING_REACH) *
					 jumping +
				 WEIGHTED(attributes, insideForwardWeights) +
				 INSIDE_FORWARD_PACE_ACCELERATION * points(attributes, ATTR_PAC) *
					 points(attributes, ATTR_ACC);
}

// In a good player (a positive score), acceleration, pace and Jumping Reach pay more.
static float advancedForward(const uint8_t *attributes) {
	float jumping = leap(attributes);
	float score =
		0.00253f * weakFoot(attributes) + WEIGHTED(attributes, advancedForwardWeights) +
		jumping * (ADVANCED_FORWARD_JUMPING_REACH + 0.00110f * points(attributes, ATTR_HEA));
	if (score <= 0.f) {
		return score;
	}
	float speed = 0.02415f * points(attributes, ATTR_ACC) + 0.02120f * points(attributes, ATTR_PAC) +
								ADVANCED_FORWARD_JUMPING_REACH * jumping;
	return score + 0.191f * speed * score;
}

// Each role's name and formula, and the positions (indexes into the ratings) it is played in.
static const struct {
	const char *name;
	float (*score)(const uint8_t *attributes);
	uint8_t positions[2];
} roles[ROLE_RATING_COUNT] = {
	{"sweeper_keeper", sweeperKeeper, {0, 0}},
	{"full_back", fullBack, {2, 4}}, // DL, DR
	{"ball_playing_defender", ballPlayingDefender, {3, 3}},
	{"defensive_midfielder", defensiveMidfielder, {5, 5}},
	{"attacking_midfielder", attackingMidfielder, {10, 10}},
	{"inside_forward", insideForward, {9, 11}}, // AML, AMR
	{"advanced_forward", advancedForward, {12, 12}},
};

const char *roleRatings_name(size_t role) {
	return roles[role].name;
}

void roleRatings_score(
	const uint8_t *ratings,
	const uint8_t *personality,
	float out[ROLE_RATING_COUNT]
) {
	uint8_t attributes[ATTRIBUTE_COUNT];
	memcpy(attributes, ratings + DEVELOPMENT_POSITION_COUNT, ATTR_ADA);
	for (size_t i = 0; i < PERSONALITY_TRAITS; ++i) {
		attributes[ATTR_ADA + i] = (uint8_t)(personality[i] * 5); // 1-20, like the attributes' 1-100
	}
	for (size_t role = 0; role < ROLE_RATING_COUNT; ++role) {
		out[role] = roles[role].score(attributes);
	}
}

bool roleRatings_playable(size_t role, const double *positions) {
	return positions[roles[role].positions[0]] >= MINIMUM_FAMILIARITY ||
				 positions[roles[role].positions[1]] >= MINIMUM_FAMILIARITY;
}
