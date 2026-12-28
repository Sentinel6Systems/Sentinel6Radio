// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Key matrix decoding, independent of the board's pins. The board drives one row at a time and
// reads the columns (active low); keys wired from a column straight to ground (no row) show up as columns that are
// already low before any row is driven. Those columns can't be scanned while held, so their matrix keys are ignored
// then (side keys wired that way: docs/spec/hardware-dm32.md 6.1, 6.2), unless the board can read its rows (S6, keymatrix_held).
#ifndef KEYMATRIX_H
#define KEYMATRIX_H

#include <stdint.h>
#include <stdbool.h>

#define KEYMATRIX_NONE	0xFFu
#define KEYMATRIX_MAX_COLS	8u

typedef struct {
	uint8_t rows, cols;
	const uint8_t *map;		// rows x cols key bit numbers (row major), KEYMATRIX_NONE for no key
	const uint8_t *direct;		// cols entries: key bit of a column-to-ground key, KEYMATRIX_NONE for none
} keymatrix_t;

// idle_low: column bits low with no row driven. row_low[r]: column bits low while row r was driven.
// Returns the bit mask of keys down
uint32_t keymatrix_decode(const keymatrix_t *m, uint8_t idle_low, const uint8_t *row_low);

// S6: the same with the matrix read from its rows too, while a column-to-ground key holds its column: a key of that column
// connects its row to it, so a row that nothing drives goes low. rows_low: row bits low with no row driven, col_low: the
// columns low at that moment (both 0: not read). sure: the keys of the caller's last debounced answer.
// A row and more than one column low together can be more than one set of keys: of the sure ones those stay that can still be
// down, and no key is added until they part. A low row without a key in a low column: the rows can't be read, none counts
uint32_t keymatrix_held(const keymatrix_t *m, uint8_t idle_low, const uint8_t *row_low, uint8_t col_low, uint8_t rows_low, uint32_t sure);

#endif
