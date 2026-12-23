#ifndef UTAH_TEAPOT_H
#define UTAH_TEAPOT_H
#include <stdint.h>
typedef struct {
    int16_t xy[1024][2];
    int8_t depth[1024];
    uint8_t lines[2][192][40];
} teapot_t;
void teapot_project(teapot_t *t, uint32_t ms);
void teapot_row(const teapot_t *t, int y, uint16_t *pixels);
#endif
