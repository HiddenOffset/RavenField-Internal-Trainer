# Ravenfield Internal Trainer EA40 (v2.0)

an internal trainer for the **ea40 build of ravenfield**, a single-player shooter where you fight battles against bots.

it's a dll that runs inside the game and draws its own in-game menu: god mode, infinite ammo, no recoil, faster movement, no damage flinch, a dot esp on enemy heads, a hold-to-aim assist, and silent aim with an adjustable fov circle. every feature is a checkbox, with no feature hotkeys.

---

## architecture

```
injector (LoadLibrary)
 │
 ▼
RavenFieldInternal.dll  ── inside Ravenfield.exe ──────────────────────────
 │
 ├─ control thread     waits for the game, resolves the schema, installs hooks,
 │                     watches INSERT / END
 │
 ├─ mono embedding api classes, fields and methods looked up by name
 │                     (no hardcoded offsets; checked against the ea40 layout)
 │
 ├─ main-thread tick   detour on PlayerFpParent.LateUpdate (unity's main thread)
 │                     └─ applies features, collects esp data → snapshot
 │
 ├─ bullet hook        detour on Weapon.SpawnProjectile (also on the main thread)
 │                     └─ silent aim: redirects the player's bullets
 │
 └─ render hooks       dx11 Present / ResizeBuffers + window procedure
                       └─ imgui menu, esp dots, aim assist (reads the snapshot)
```

all game reads and writes happen on unity's own main thread, right after the game's update. the render thread only draws what the tick prepared, so the two never race.

| | internal (this repo) | external ([RavenField-External-Trainer](https://github.com/HiddenOffset/RavenField-External-Trainer)) |
|---|---|---|
| runs as | dll injected into the game | separate `.exe` |
| game access | direct, in-process | win32 process memory api |
| unity / mono | calls the mono and unity apis | reads raw memory layouts |
| menu | imgui overlay, checkboxes | console, numpad keys |

**techniques used:** minhook detours · dx11 swap chain vtable hooking via a dummy device · dear imgui 1.92.7 · mono embedding api (lookups, jit compile, method invoke) · main-thread detour on a jit-compiled unity method · signature scanning of jit code · rip-relative constant patching (originals saved and restored) · seh crash guards · `SendInput`

---

## features

### controls
| key | action |
|---|---|
| insert | show / hide the menu |
| end | unload the trainer (restores everything it changed) |
| left alt (hold) | aim assist, when its checkbox is on |

while the menu is open the cursor is freed and mouse-look pauses so you can click. closing the menu hands the cursor back to the game. settings save to `trainer.ini` whenever you change one and load on the next inject.

### player
| feature | what it does |
|---|---|
| god mode | you can't take damage (`Actor.isInvulnerable`) |
| no fall | holds balance high so you never get knocked over |
| ignore player | bots ignore you (`Actor.isIgnored`) |
| no damage flinch | removes the camera kick and screen shake when you're hit |
| speed | slider from 1x to 10x |

### weapon
| feature | what it does |
|---|---|
| infinite ammo | keeps the magazine full |
| infinite reserve | keeps reserve ammo at the weapon's starting amount |
| no spread buildup | removes the spread that builds up while firing |
| no overheat | weapons never overheat |
| no recoil | zeroes kickback, random kick, snap and rattle |
| no weapon bob (+ centered aim) | removes bob and sway, and keeps shots on the screen center |

### aim / visual
| feature | what it does |
|---|---|
| bot dot esp | draws a dot on every living enemy's head |
| box esp | a box around each enemy's whole body, refitted every frame so it follows crouching, lying down and ragdolls; red, or green when visible with visible targets only |
| bullet tracers | a blue line along each of your bullets' paths, from the muzzle to where it lands (bullet drop included), then it fades out |
| tracer fade | slider from 1.0 to 3.0 s: how long a tracer takes to fade out after its bullet lands |
| visible targets only | dots turn green when visible, red behind cover; aim assist skips hidden enemies |
| aim assist | while holding left alt, pulls toward the nearest head inside the aim fov |
| silent aim | your bullets fly to the nearest head inside the aim fov while the camera stays put |
| show fov circle | draws the aim fov around the crosshair |
| aim fov | slider from 20 to 600 px, shared by aim assist and silent aim |

### fun
| feature | what it does |
|---|---|
| flop! | a button: every living enemy ragdolls. enemies in vehicles get thrown out of their seat first, then flop |

if a game update breaks something a feature needs, its checkbox is greyed out as **(unavailable)**; hover it to see why.

---

## getting started

**requirements:** windows · visual studio 2026 (msvc v145) · ravenfield **ea40** (unity 2020.3.49f1, mono, direct3d 11)

1. open the solution in visual studio, set it to **release | x64**, and build.
2. start ravenfield.
3. inject `x64\Release\RavenFieldInternal.dll` into `ravenfield.exe` with a normal loadlibrary injector (for example extreme injector with **standard injection**).
4. a log console opens and the menu appears in-game. press **insert** to toggle it.
5. press **end** to unload. you can re-inject any time.

> don't use manual map or options that hide or scramble the dll. unloading relies on windows' loader knowing about it.

**files written next to the dll**
| file | contents |
|---|---|
| `trainer.log` | everything the trainer did, including each restore at unload |
| `trainer.ini` | your settings |
| `mono_dump.txt` | the full field dump and ea40 offset check (a copy is in `docs/`) |

---

## how it works

<details>
<summary><b>hooks and rendering</b></summary>

minhook is built from source in `Lib/MinHook`. the dx11 `Present` and `ResizeBuffers` functions are read from the vtable of a throwaway swap chain on a hidden window, so no second swap chain is ever made on the game's window. the menu and esp are drawn with dear imgui (`Lib/ImGui`), and the game's window procedure is subclassed for menu input.

</details>

<details>
<summary><b>mono lookups by name</b></summary>

classes, fields and methods are found through the mono embedding api (`mono_class_from_name`, `mono_class_get_field_from_name`, ...) in `Assembly-CSharp`, so offsets aren't hardcoded. on inject the trainer checks every offset the external trainer used against what mono reports and writes the result to `mono_dump.txt`.

</details>

<details>
<summary><b>main-thread tick</b></summary>

the trainer detours `PlayerFpParent.LateUpdate`. the game's own update runs first, then the tick applies every enabled feature and collects esp data into a snapshot. `Present` only reads that snapshot, so drawing never touches live game objects.

</details>

<details>
<summary><b>bot dot esp</b></summary>

head positions come from unity itself: `Transform.position` on the head bone and `Camera.WorldToScreenPoint` on `Camera.main`, so the dots line up exactly, including while aiming down sights. while an enemy is knocked down the ragdoll's head bone is used instead.

in fullscreen at a resolution lower than your monitor's, unity stretches its image to fill the screen while the overlay draws at native resolution. the trainer reads `Screen.width` / `Screen.height` and scales the dots and menu to match.

</details>

<details>
<summary><b>visible targets only</b></summary>

reads the game's own ai line-of-sight table (`ActorManager.actorsCanSeeEachOther`), the same data the bots use. a 150 ms grace period smooths the flicker at the edge of cover.

</details>

<details>
<summary><b>silent aim</b></summary>

every bullet is created by `Weapon.SpawnProjectile(direction, muzzlePosition, hasUser)`, which receives the bullet's final world-space direction and muzzle position. the trainer detours it, and for the player's bullets only:

1. picks the enemy head closest to the crosshair inside the aim fov (respecting visible targets only)
2. reads the head's position right then, plus the bot's velocity from `Actor.Velocity()`
3. aims from the muzzle at where the head will be when the bullet arrives, raised for bullet drop (using the weapon's `projectileSpeed` and `projectileGravity`)
4. zeroes the weapon's spread for that one bullet and puts it back right after

bots' bullets are never touched, and with no head inside the fov your shots go exactly where you aim. the method and its arguments were read straight from `Assembly-CSharp.dll`, then confirmed in-game before anything was redirected.

</details>

<details>
<summary><b>code patches (no damage flinch, centered aim)</b></summary>

these patch float constants inside the game's jit-compiled code, found by signature scan:

- **no damage flinch:** the two 5.0 damage thresholds in `FpsActorController.ReceivedDamage` are raised so the shake never triggers. damage, balance and the hit indicator still work.
- **centered aim:** the hip-fire pitch-tilt target in `PlayerFpParent.LateUpdate` is set to 0, and the weapon's rotation spring is pinned at zero, so look sway can't swing the muzzle. side effect: the rotational part of recoil is also reduced.

the trainer compiles both methods itself, so the patches are ready right away. it only writes if the constants hold exactly the expected values.

</details>

<details>
<summary><b>safety and unloading</b></summary>

- unload restores every value and code patch on the main thread, disables the hooks, waits until no game thread is still inside trainer code, and only then frees the dll. if a call never returns, the dll stays loaded instead of crashing the game.
- the tick, the bullet hook, the drawing and the menu input are crash-guarded: a fault switches that part off (and logs it) while the game keeps running.
- all memory access is guarded, so a stale pointer fails quietly instead of crashing.

</details>

---

## limitations
- built around the **ea40** build; field names and code signatures may need updating after a game or unity update (affected checkboxes grey out instead of breaking).
- visible targets only uses the ai's eye-height sight check: enemies peeking only their head may count as blocked, and foliage counts as cover even though bullets pass through it.
- aim assist is basic: it picks the head closest to the crosshair on screen.
- silent aim doesn't cover melee, mortars or tank cannons (they spawn their projectiles with their own code).
- esp draws dots only, no boxes or skeletons.
