// glideprobe's sections (glideprobe.cpp), by the file they are in.
#pragma once
#include "glidecall.h"

struct Section {
    int number;
    const char* name;
    void (*run)();
    int seconds;  // what it takes at most, about: after six times that it is stopped
    int glides;   // 1: Glide 2.1, 2: 2.x, 4: 3
};
extern const Section kApiSections[];
extern const Section kChipSections[];
extern const Section kTextureSections[];
extern const Section kThreeSections[];
