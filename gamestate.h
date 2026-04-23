#pragma once

struct HackState {
    bool enabled = false;
    bool wasEnabled = false;
    float originalValue = 0.0f;
};

struct GameState {
    HackState health;
    HackState ammo;
    HackState spread;
    HackState overheat;
    HackState noFall;
	HackState ignorePlayer;

    float speedMulti = 1.0f;
    bool menuOpen = true;
};

extern GameState gameState;