#pragma once
#include <cstdint>
#include "gamestate.h"
#include "offsets.h"

struct CachedAddresses {
    uintptr_t ammo = 0;
    uintptr_t health = 0;
    uintptr_t spread = 0;
    uintptr_t overheat = 0;
    uintptr_t maxBalance = 0;
    uintptr_t balance = 0;
    uintptr_t speed = 0;
	uintptr_t ignorePlayer = 0;
    unsigned long lastRefreshTime = 0;
};

void RefreshAddresses(uintptr_t unityPlayerBase, CachedAddresses& cached);
void ApplyHacks(uintptr_t unityPlayerBase, GameState& state, CachedAddresses& cached);