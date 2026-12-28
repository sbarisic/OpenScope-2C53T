#pragma once
#include "bench.h"
struct graphics {
    scene scene;
    secondary voxel;
    packet lines[2];
    uint16_t tex[TEX_WORDS],actual[320],ref[320];
    uint16_t repeat[2][640];
};
