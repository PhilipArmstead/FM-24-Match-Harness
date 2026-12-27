// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

// Arithmetic on the game's dates (u16 day of year from 1 | time << 9, u16 year), and the days its
// player development and weekly training fall on.
#pragma once

#include <stdint.h>

// Moves a date by `days`, keeping the bits above the day.
void calendar_addDays(uint8_t *date, int days);

// Days from `date` to the next development day of the player with this PERSON_ROW_ID: day
// (id % 28) + 1 of a month (sub_144F6FC80). On that day itself, the game has already run it.
unsigned calendar_daysToDevelopment(const uint8_t *date, uint32_t id);

// How many times the game's weekly training runs in the `days` days after `date`: on days 1, 8,
// 15 ... of each year (sub_1438CFCC0), the last being day 365.
unsigned calendar_trainingWeeks(const uint8_t *date, unsigned days);
