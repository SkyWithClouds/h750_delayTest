#pragma once
#include "instrument.h"
enum { TEXT_W = 26, TEXT_H = 15, LINE = 256, TILE_PIXELS = 320 * 8 };
typedef struct {
    char row[TEXT_H][TEXT_W + 1];
} View;
void view_build(View *view, const Meter *m, const Poll *p);
void draw_tile(uint16_t *pixels, const View *view, unsigned tile);
size_t csv_line(const Meter *m, uint32_t index, char out[LINE]);
size_t status_line(const Meter *m, const Poll *p, char out[LINE]);
