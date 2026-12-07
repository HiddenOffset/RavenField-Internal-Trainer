# Ravenfield Internal Trainer EA40 (v2.0)

## what's ravenfield?
ravenfield is a single-player/team-based shooter focused on battles against bots.

## what this project is
an **internal** trainer for the **ea40 build of ravenfield**: a dll that runs inside the game and draws its own in-game menu.

it is the internal counterpart of [RavenField-External-Trainer](https://github.com/HiddenOffset/RavenField-External-Trainer). everything is a checkbox in one imgui menu. there is no console menu and there are no feature hotkeys.

## menu & hotkeys
- insert: show / hide the menu
- end: unload the trainer (restores everything it changed)
- left alt (hold): aim assist, when its checkbox is on

while the menu is open the cursor is freed and mouse-look is paused, so the checkboxes can be clicked. closing the menu hands the cursor back to the game.

settings are saved to `trainer.ini` next to the dll whenever you change one, and loaded on the next inject.

### player
- god mode: `Actor.isInvulnerable`
- no fall: holds balance high so you never get knocked over
- ignore player: bots ignore you (`Actor.isIgnored`)
- no damage flinch: removes the camera kick and screen shake when you're hit. damage, balance and the hit indicator still work
- speed: slider from 1x to 10x

### weapon
- infinite ammo: keeps the magazine at its configured size
- infinite reserve: keeps reserve ammo at the weapon's starting amount
- no spread buildup: removes the spread that builds up while firing
- no overheat
- no recoil: zeroes kickback, random kick, snap and rattle
- no weapon bob (+ centered aim): removes walk/sprint/prone bob, the hip-fire pitch tilt and look sway, so shots stay on the screen center. side effect: the rotational part of recoil is also reduced

### aim / visual
- bot dot esp: a dot on each living enemy's head, following the ragdoll while an enemy is knocked down
- visible targets only: uses the game's own ai line-of-sight table. dots are green when visible and red behind cover, with a 150 ms grace period at the edge of cover. aim assist skips hidden enemies
- aim assist (hold left alt): pulls toward the nearest head within 150 px of the crosshair

## how to use
1. build **release | x64** (see below), or use a built `RavenFieldInternal.dll`
2. start ravenfield
3. inject `x64\Release\RavenFieldInternal.dll` into `ravenfield.exe` with a normal loadlibrary injector (for example extreme injector with **standard injection**). don't use manual map or options that hide/scramble the dll: unload relies on windows' loader knowing the dll
4. a log console opens and the menu appears in-game
5. press end to unload. you can re-inject any time

## how it works
- **hooks**: minhook (built from source in `Lib/MinHook`). dx11 `Present`/`ResizeBuffers` are found through a dummy swap chain on a hidden window; the menu and esp are drawn with dear imgui 1.92.7 (`Lib/ImGui`)
- **mono, by name**: classes, fields and methods are looked up through the mono embedding api (`mono_class_from_name`, `mono_class_get_field_from_name`, ...) in `Assembly-CSharp`, so field offsets aren't hardcoded. on inject the trainer checks every offset the external trainer used and writes a full field dump (`mono_dump.txt`; an ea40 copy is in `docs/`)
- **main thread**: all game reads/writes run in a detour on `PlayerFpParent.LateUpdate`, on unity's main thread, after the game's own update. `Present` only draws a snapshot prepared there
- **esp**: head positions come from unity itself (`Transform.position` on the head bone, `Camera.WorldToScreenPoint` on `Camera.main`), so the dots line up exactly, including while aiming down sights
- **code patches**: no damage flinch and centered aim patch float constants inside the game's jit-compiled `FpsActorController.ReceivedDamage` and `PlayerFpParent.LateUpdate` (signatures from the external trainer). the trainer compiles those methods itself, so the patches are ready immediately, and it only writes if the constants hold exactly the expected values

## safety
- unload restores every value and code patch on the main thread, disables the hooks, waits until no game thread is still inside trainer code, and only then frees the dll. if a call never returns, the dll stays loaded instead of crashing the game
- the main-thread tick, the drawing and the menu input are crash-guarded: a fault switches that part off (and is logged) while the game keeps running
- all memory access is guarded, so a stale pointer fails quietly instead of crashing
- if a game update breaks a field name or signature, the affected checkboxes are greyed out as "unavailable" (hover for why) and `trainer.log` says what wasn't found

## files written next to the dll
- `trainer.log`: everything the trainer did, including each restore at unload
- `trainer.ini`: your settings
- `mono_dump.txt`: the field dump and offset check

## requirements
- visual studio 2026 (msvc v145 toolset), windows, 64-bit
- ravenfield **ea40** (unity 2020.3.49f1, mono, direct3d 11)
- suggested configuration: **release | x64**
