# SiN engine host

The engine side of SiN's original game/engine boundary (`game_import_t` / `game_export_t`).
The unmodified gameplay library loads maps with `SpawnEntities` and the map's full entity
string, connects the player through `ClientConnect`/`ClientBegin`, and runs `ClientThink` and
`RunFrame` at the original 10 Hz. Nothing in this directory knows about specific maps,
entities or scripts.

## Headless test build (Linux, GCC)

    sh work/engine/build_linux.sh            # builds build-linux/libsin_game.so and sin_headless
    work/engine/build-linux/sin_headless work/assets/baseq2 work/engine/build-linux/libsin_game.so bank 50

The runner prints every engine service the game called and marks those that are still stubs.

More options:

    sin_headless <assets> <lib> bank 600 100 thug            # after 60 s, a bot fights thugs for 100 s
    sin_headless <assets> <lib> --model models/thug_mag.def   # inspect a model definition
    SIN_SET=sv_showdamage=1,skill=2 sin_headless ...          # set game cvars
    SIN_COMMAND='gamemap "abandon$start1"' sin_headless ...   # run a console command after the idle phase
    SIN_DEBUG_FULLTRACE=1 sin_headless ...                    # log bullet traces

## All maps (macOS or Linux)

    sh work/engine/test_maps.sh               # every retail map; see docs/map-status.md

## Status

| Area | State |
| --- | --- |
| SPAK file system, cvars, memory tags, configstrings/indices | implemented |
| BSP collision: trace, pointcontents, brush models, PVS/PHS, area portals | implemented (`cmodel.cpp`, Yamagi collision + SiN loaders) |
| Entity links and entity traces | implemented (`world.cpp`, Yamagi sv_world + SiN box contents) |
| Model system (.def/.sbm/.sam): anims, frame timing/deltas/commands, groups, skins, aliases | implemented (`models.cpp`) |
| Bones (weapon/attachment points) | reconstructed from marker triangles; carried weapons verified in Bank |
| fulltrace triangle hits (per-body-part damage) | box trace only |
| Sound events, network messages (temp entities, layouts, inventory) | queued for the client (`engine.sounds`, `engine.messages`) |
| Console command buffer, level changes (`gamemap`/`map`), client commands | implemented; revisited levels don't keep state yet (WriteLevel/ReadLevel) |
| Renderer, sound and input (macOS SDL3 app, `client/`) | world, models, first-person weapon, interpolation, positional sound, crosshair; no HUD/effects/sky/sprites yet |

Builds are release builds (`-DNDEBUG`) like retail SiN; `SIN_ASSERTS=1 sh build_linux.sh`
enables the original assertions, some of which fire on legitimate retail data.
