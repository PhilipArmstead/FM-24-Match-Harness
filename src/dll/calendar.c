// SPDX-FileCopyrightText: © 2026 Phil Armstead <philarmstead@mailbox.org>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "calendar.h"

#include "memory.h"

#include <stdbool.h>
#include <string.h>


enum { DAY_MASK = 0x1FF, DAYS_PER_WEEK = 7 };

static bool isLeap(int year) {
	return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

void calendar_addDays(uint8_t *date, int days) {
	uint16_t field = memory_loadU16(date);
	int year = memory_loadU16(date + 2);
	int day = (field & DAY_MASK) + days;
	while (day < 1) {
		--year;
		day += isLeap(year) ? 366 : 365;
	}
	while (day > (isLeap(year) ? 366 : 365)) {
		day -= isLeap(year) ? 366 : 365;
		++year;
	}
	field = (uint16_t)((field & ~DAY_MASK) | day);
	uint16_t year16 = (uint16_t)year;
	memcpy(date, &field, sizeof field);
	memcpy(date + 2, &year16, sizeof year16);
}

unsigned calendar_daysToDevelopment(const uint8_t *date, uint32_t id) {
	static const int monthLengths[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
	int year = memory_loadU16(date + 2);
	// The field counts from 1 (191 = 10 July 2023, as the game shows).
	int day = (memory_loadU16(date) & DAY_MASK) - 1;
	int month = 0;
	int length = monthLengths[0];
	while (month < 11 && day >= length) {
		day -= length;
		++month;
		length = monthLengths[month] + (month == 1 && isLeap(year));
	}
	int target = (int)(id % 28); // day of the month, from 0
	return (unsigned)(day < target ? target - day : length - day + target);
}

unsigned calendar_trainingWeeks(const uint8_t *date, unsigned days) {
	uint8_t day[4];
	memcpy(day, date, sizeof day);
	unsigned weeks = 0;
	for (unsigned i = 0; i < days; ++i) {
		calendar_addDays(day, 1);
		weeks += ((memory_loadU16(day) & DAY_MASK) - 1) % DAYS_PER_WEEK == 0;
	}
	return weeks;
}
