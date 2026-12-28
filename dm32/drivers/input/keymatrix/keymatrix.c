// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Key matrix decoding (keymatrix.h)
#include <stddef.h>
#include "keymatrix.h"

uint32_t keymatrix_decode(const keymatrix_t *m, uint8_t idle_low, const uint8_t *row_low)
{
	uint32_t keys = 0;
	for (uint8_t c = 0; c < m->cols && c < KEYMATRIX_MAX_COLS; c++) {
		uint8_t bit = (uint8_t)(1u << c);
		if (idle_low & bit) {
			if (m->direct != NULL && m->direct[c] != KEYMATRIX_NONE) {
				keys |= 1u << m->direct[c];
			}
			continue;	// held low by a direct key: its matrix keys can't be told apart
		}
		for (uint8_t r = 0; r < m->rows; r++) {
			uint8_t k = m->map[r * m->cols + c];
			if ((row_low[r] & bit) && k != KEYMATRIX_NONE) {
				keys |= 1u << k;
			}
		}
	}
	return keys;
}

uint32_t keymatrix_held(const keymatrix_t *m, uint8_t idle_low, const uint8_t *row_low, uint8_t col_low, uint8_t rows_low, uint32_t sure)
{
	uint8_t low = idle_low | col_low;	// a column that a pressed key ties to the held one belongs to it
	uint32_t keys = keymatrix_decode(m, low, row_low);
	uint32_t tied = 0, can = 0;		// the keys that would tie a low row to a low column; all that can be down
	uint8_t explained = 0;

	for (uint8_t c = 0; c < m->cols; c++) {
		bool held = (low & (1u << c)) != 0;
		if (held && m->direct != NULL && m->direct[c] != KEYMATRIX_NONE) {
			can |= 1u << m->direct[c];
		}
		for (uint8_t r = 0; r < m->rows; r++) {
			uint8_t k = m->map[r * m->cols + c];
			if (k == KEYMATRIX_NONE) {
				continue;
			}
			if (held && (rows_low & (1u << r))) {
				tied |= 1u << k;
				explained |= (uint8_t)(1u << r);
			} else if (!held && (row_low[r] & (1u << c))) {
				can |= 1u << k;
			}
		}
	}
	if (rows_low == 0 || explained != rows_low) {
		return keys;
	}
	if ((low & (low - 1u)) != 0) {
		return sure & (can | tied);
	}
	return keys | tied;
}
