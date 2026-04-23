#include "pch.h"
#include "hacks.h"
#include "mem.h"

void RefreshAddresses(uintptr_t unityPlayerBase, CachedAddresses& cached)
{
    unsigned long now = GetTickCount();
    if (now - cached.lastRefreshTime < 500) return;

    cached.ammo = mem::findDMAAddy(unityPlayerBase + Offsets::BASE, Offsets::AMMO);
    cached.health = mem::findDMAAddy(unityPlayerBase + Offsets::BASE, Offsets::HEALTH);
    cached.spread = mem::findDMAAddy(unityPlayerBase + Offsets::BASE, Offsets::SPREAD);
    cached.overheat = mem::findDMAAddy(unityPlayerBase + Offsets::BASE, Offsets::OVERHEAT);
    cached.maxBalance = mem::findDMAAddy(unityPlayerBase + Offsets::BASE, Offsets::MAX_BALANCE);
    cached.balance = mem::findDMAAddy(unityPlayerBase + Offsets::BASE, Offsets::BALANCE);
    cached.speed = mem::findDMAAddy(unityPlayerBase + Offsets::BASE, Offsets::SPEED);
	cached.ignorePlayer = mem::findDMAAddy(unityPlayerBase + Offsets::BASE, Offsets::IGNORE_PLAYER);

    cached.lastRefreshTime = now;
}

void ApplyHacks(uintptr_t unityPlayerBase, GameState& state, CachedAddresses& cached)
{
    // Health
    if (cached.health)
    {
        float* health = (float*)cached.health;
        if (state.health.enabled)
        {
            if (!state.health.wasEnabled)
            {
                state.health.originalValue = *health;
                state.health.wasEnabled = true;
            }
            if (*health != 9999.0f) *health = 9999.0f;
        }
        else if (state.health.wasEnabled)
        {
            *health = state.health.originalValue;
            state.health.wasEnabled = false;
        }
    }

    // Ammo
    if (cached.ammo)
    {
        int* ammo = (int*)cached.ammo;
        if (state.ammo.enabled)
        {
            if (!state.ammo.wasEnabled)
            {
                state.ammo.originalValue = (float)*ammo;
                state.ammo.wasEnabled = true;
            }
            if (*ammo != 9999) *ammo = 9999;
        }
        else if (state.ammo.wasEnabled)
        {
            *ammo = (int)state.ammo.originalValue;
            state.ammo.wasEnabled = false;
        }
    }

    // Spread
    if (cached.spread)
    {
        float* spread = (float*)cached.spread;
        if (state.spread.enabled)
        {
            if (!state.spread.wasEnabled)
            {
                state.spread.wasEnabled = true;
            }
            if (*spread != -10.0f) *spread = -10.0f;
        }
        else if (state.spread.wasEnabled)
        {
            *spread = 0.0f;
            state.spread.wasEnabled = false;
        }
    }

    // Overheat
    if (state.overheat.enabled && cached.overheat)
    {
        *(float*)cached.overheat = 0.0f;
    }

    // No Fall
    if (cached.maxBalance && cached.balance)
    {
        float* maxBalance = (float*)cached.maxBalance;
        float* balance = (float*)cached.balance;

        if (state.noFall.enabled)
        {
            if (!state.noFall.wasEnabled)
            {
                state.noFall.wasEnabled = true;
            }
            *maxBalance = 9999.0f;
            *balance = 9999.0f;
        }
        else if (state.noFall.wasEnabled)
        {
            *maxBalance = 100.0f;
            *balance = 100.0f;
            state.noFall.wasEnabled = false;
        }
    }

    // Speed
    if (cached.speed)
    {
        float* speed = (float*)cached.speed;
        *speed = state.speedMulti;
    }

	// Ignore Player
    if (cached.ignorePlayer)
    {
        int* ignorePlayer = (int*)cached.ignorePlayer;
        if (state.ignorePlayer.enabled)
        {
            if (!state.ignorePlayer.wasEnabled)
            {
                state.ignorePlayer.wasEnabled = true;
            }
            *ignorePlayer = 1;
        }
        else if (state.ignorePlayer.wasEnabled)
        {
            *ignorePlayer = 0;
            state.ignorePlayer.wasEnabled = false;
        }
	}
}