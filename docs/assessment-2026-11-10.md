# SiN Recomp: state of the work (assessment, 10 Nov 2026)

Snapshot of what the earlier ChatGPT run produced (v0.83, 71 commits on main; 4 commits not yet pushed, plus small uncommitted audio/pause changes).

*Moved from the claude.ai project "sin-recomp" (`claude/assessment-2026-11-10.md`). This is a historical snapshot written before the new engine host. For the current state, see `CLAUDE.md` and `docs/progress-log.md`.*

## What exists and is worth keeping

- SiN 1.10 gameplay code building for arm64 macOS (`outputs/SiN-gameplay-macos.patch`, ~1.4k added lines across 96 files). The hardest portability work on the game DLL is done.
- Asset readers: SPAK (.sin) archives, the disc-image importer, SiN BSP geometry/textures/lightmaps, SiN models (.def/.sbm/.sam) with animation and attachments.
- An SDL3/OpenGL renderer that draws maps, models and first-person weapons.
- A partial `game_import_t`: about 50 of 85 engine services, including trace, pointcontents, linkentity, sound, configstring, cvars, and the model/animation queries.
- The original script interpreter running through the host.
- Quake II pmove adapted to SiN body sizes, and SDL audio for retail WAVs.

## Structural problem

The host is a map viewer that hand-assembles each level. It doesn't run the game the way the original engine did.

- It never calls `SpawnEntities` with a map's full entity string. Entities are created one by one through custom bridge calls (`SinHost_CreateManciniVisual`, `CreateSupply`, ...).
- The `native_bridge.cpp` allowlists contain dozens of per-level targetnames (`vault_door`, `cavein1_*`, `crane_panel`, `generator_handle`, ...).
- Level scripts are cut into pieces and re-assembled per level (`subway_entry.h`, `mission_objectives.h`). Some behaviour is preview-only animation, such as Manumit's drop.
- There are no `ClientConnect`/`ClientBegin`/`ClientThink`, no generic rendering from `entity_state`, and no engine-driven changelevel, save/load or menus.
- As a result, every encounter in every map needs bespoke code and a bespoke route test. It took about a week to cover roughly 4 of ~30 maps (bank, abandon, csite, part of subway), and that won't scale.

## Recommended direction

Replace the viewer-host model with a real SiN engine host built around the original game/engine boundary:

1. Implement the rest of `game_import_t` generically. Port Quake II server code (sv_world/cmodel adapted to SiN BSP) for collision, areas, PVS/PHS and brush models. Implement message writes, temp entities, and the statusbar/layout paths.
2. Load each map through `SpawnEntities(fullEntityString)`. Drive the player through the normal client functions with usercmds. Run `G_RunFrame` at the original 10 Hz.
3. Render from edict `entity_state` with interpolation, generically for every entity.
4. Delete the per-level code once the generic path reaches parity on bank.
5. Measure progress per map: spawns with no unsupported calls, then reaches its exit, then plays through.

The original level scripts and AI would then drive all maps with no per-map code.

## Context

- Dominatrix (rohit.itch.io) is a free SiN port for Windows and Linux, including aarch64. It has no macOS build, its source status is unclear, and it's reportedly based on leaked code. It isn't usable as a source.
- Nightdive's SiN: Reloaded (KEX engine) released 24 Sep 2026 for PC and consoles. No Mac version was announced.
- The Linux shell on the dev Mac can read and edit files but can't build or run the macOS app. macOS builds and playtests happen on the Mac itself.
