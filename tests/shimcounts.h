// ShimCounts' answer (lossshim.cpp, for glidetest.cpp).
#pragma once
#include <windows.h>

struct Counts {
    LONG devicesMade, resets, resetsRefused, resetsFailed;
    LONG devicesRefused;  // devices not made for the adapter gone (ShimGone)
    LONG devicesEx;       // of devicesMade, the 9Ex ones
};
