// The home hub (hub/): the one app this firmware has. main/main.c registers it; its screen is the one a swipe up from the
// watch face opens.
#pragma once
#include "figos.h"

extern const fig_app_t HUB_APP;
extern const fig_screen_t FIG_SCREEN_HUB;
