# SiN Recomp progress log

One short entry per work block (about an hour), newest last. Claude adds the entry at the end of each block and commits it with the work.

Blocks 1–4 were written in the claude.ai project "sin-recomp" (`claude/progress-log.md`). The summaries below were reconstructed from git history when the log moved into the repo; paste the original entries over them if you want the full wording.

## Blocks 1–4 (2026-11-10, reconstructed from git)

- **Engine host** (`f820fdb`): a generic engine on SiN's original game/engine boundary. The unmodified gameplay library spawns every entity from the map's entity string and runs scripts, AI and triggers; nothing in the engine is map-specific. This replaces the per-level approach in `work/map-viewer`.
- **Collision and models** (`4f484d5`): BSP collision (Yamagi Quake II code plus SiN "RBSP" loaders), entity links and traces, and the `.def`/`.sbm`/`.sam` model system.
- **Game services** (`5c44127`): sound events, network messages, console commands, level changes; exact frame timing (`Frame_Time`).
- **Client and macOS app** (`351cafc` to `d259229`): OpenGL renderer, offscreen Linux test host, SDL3 macOS app and `SiN.app` bundle. Bank plays, including its opening cutscene.
- **Handover** (`6f8b246`, `9247b28`): a remote build watcher for a cloud session, and `CLAUDE.md`.

## Block 5 (2026-11-10)

- Entities and their animations are now drawn between the game's 10 Hz updates, so they move smoothly.
- Sound: game sounds with Quake II-style positioning, looping entity sounds, the `.def` frame sounds (voices, gunfire, footsteps by floor material), and dialogue centred at full volume. F10 mutes.
- Mouse look now updates every frame (the game only writes view angles at 10 Hz). View bob, gun sway and the cutscene camera are blended too; cutscene shot changes snap.
- Enemies' guns: drawn with their third-person models, and attachments follow the game's bone maths.
- Gameplay patch: `Actor::movespeed` was read before it was ever set. Zeroed memory on macOS turned that into NaN yaws, which froze two patrolling thugs in Bank; it now starts at 1.
- Crosshair from the game's `pics/ch1_*` art, lit when aiming at an enemy.
- Removed `watch_build.sh`; added the `SIN_DEBUG_SOUND` and `SIN_DEBUG_FPS` logs.
- Play-tested on Bank by Erik: motion, sound, gun and crosshair look right.

## Block 6 (2026-11-10)

- Retired the old ChatGPT prototype: `work/map-viewer`, most of `work/game-port`, the yquake2 tools and patch, and about 85 old status reports in `outputs/` (all still in git history). The few pieces still in use moved: the gameplay patch to `patches/`, Quake II movement (`pmove.c`) and `compat.h` into `work/engine/`, the model format notes to `docs/`.
- Removed the prototype's inactive `SIN_PREVIEW_HOST` hooks from the gameplay patch, which is now portability fixes only.
- The headless test runner now builds on macOS, and `work/engine/test_maps.sh` checks all 63 maps in about 3 seconds: spawn, wait for scripts to hand over control (following level changes), then walk.
- Result: 62 of 63 maps OK, plus the credits map, which never gives control as expected. Every cutscene map hands over to the right next level. Details in `docs/map-status.md`.
- New README for the current project; THIRD_PARTY.md now credits the Yamagi collision and world code in the engine.

## Block 7 (2026-11-10)

- HUD from the game's stats and its own art: health with the body figure, armour per piece (helmet, vest, pants) over a red-to-green bar, weapon icon with clip and total ammo, the inventory row, and the exit sign. Hidden during cutscenes, as the game requests. The game's damage tint (`ps.blend`) flashes the screen when you're hit. SiN's layout code was never released, so positions are a reconstruction.
- Particle effects decoded from the game's messages: blood (scaled by damage), armour sparks, ricochets and explosions.
- Bullet impacts: SiN draws these on the client from the weapon model's `shootbullets` frame command, so the client now traces the shot and shows a dust puff, flash and sparks where it lands. The frame-command tracking moved out of the sound code so sound and effects share it.
- Checked with in-app screenshots (HUD, impacts) and a headless fight against Bank's thugs (blood and spark messages decode correctly). All 63 maps still pass.
- Play-tested on Bank by Erik: HUD and effects look right.
- Not yet: muzzle flashes and bullet holes (they need `.spr` sprites), dynamic lights, breaking glass and gibs.

## Block 8 (2026-11-11)

- Sprites: SiN's `.spr` files (text listing TGA frames, with type, scale, pivot and glow flags) load and draw in all five orientations. Every sprite entity the game spawns now shows: blood splats, explosions, glows, tracers, pulse projectiles.
- Muzzle flashes: the weapon models' `attach barrel sprites/gunblast.spr` command puts the flash on the barrel bone, following the gun's animation, with fade and random roll.
- Dynamic lights in the world and on models (up to 8): muzzle lights from the weapons' `dlight` command, `TE_DLIGHT` from the server, and entities that glow (`RF_DLIGHT`). The magnum's flash briefly lights the gun and surroundings orange.
- Bullet holes: SiN 1.10 never calls its server bullet-hole code (a FIXME says to move it to the client), so the client now leaves `bullethole.spr` decals where your shots hit the world, newest 32 kept.
- `TE_TEMPMODEL` sprites (for example explosions) animate once and fade as the flags ask.
- Checked with in-app screenshots (flash on the barrel at three moments after a shot, before/after comparison for bullet holes). All 63 maps still pass.
- Play-tested on Bank by Erik: muzzle flash, muzzle light and bullet holes look right.
- Not yet: smoke, steam, bubbles and shell casings (`spawn`/`bonespawn`), breaking glass and gibs, sky.

## Block 9 (2026-11-11)

- Sky: each map's skybox (`env/<name>_rt/bk/lf/ft/up/dn.tga`, 14 different skies) draws behind the level, with sky surfaces cutting it out so nothing behind them leaks through. Checked from Bank's courtyard.
- Model effects from the `.def` files' `spawn`/`bonespawn` commands: smoke and steam generators, bubbles, rocket exhaust, the assault rifle's tracers and shell casings. Sprites drift, and models fall, bounce and settle.
- Fixed repeating frame commands: fast fire loops and 1-frame emitters land on the same frame every game frame, so their effects never repeated. The client now re-runs them the way the game's own animation code does; the assault rifle went from 1 shell per burst to one per shot.
- Breaking objects (`TE_TESSELATE`): a burst of fragments across the object, glassy for windows and red for gibs. The original cut the model into triangles; this is an approximation.
- Checked with in-app screenshots (sky, rifle fire with flash, light and impacts) and effect counts. All 63 maps still pass.
- Play-tested on Bank by Erik: sky and effects look right.
- Not yet: beams, shell bounce sounds, temporary models from the server.

## Block 10 (2026-11-11)

- Save games, Quake II style on top of the game's own save code: levels you leave are kept and come back as you left them; an autosave is written on every level change; save and load to a quicksave and five slots.
- In-game menu on Esc (the game pauses): Resume, Save Game, Load Game (with map name and time per slot), Quit, drawn with SiN's console font. F5 quicksaves and F9 quickloads from anywhere.
- New regression test, `sin_headless --savetest <map>`: save, walk away, load (player and every monster back in place), leave and return. It passes on all 52 playable maps.
- Loading old 32-bit-era save code on 64-bit macOS needed four portability fixes, found by the test: a reference-vs-NULL check clang removed (compiler flag), a pointer-size read (`sizeof(&index)`), a class that claimed to be an entity (`ViewMaster`), and objects assuming zeroed memory (the game allocator now zeroes). The engine also stopped linking the world as a brush model after a load.
- Checked in the app with injected keys: quicksave, walk, quickload (back to the same spot), and the menu and Load page on screen. All 63 maps still pass.
- Play-tested by Erik: saving, loading and the menu work.
- Not yet: options (sensitivity, volume, keys), new game / level select, the mission computer.

## Block 11 (2026-11-11)

- Music: each level's soundtrack (`music/<name>.mus`) plays, following the moods the game picks: normal while exploring, action once fighting heats up (switching instantly), success and failure stings that fall back to normal when they end, crossfades between the rest, and looping moods resuming where they left off. Bank goes from its normal track to its action track as the shooting starts.
- Sounds that the game asks to fade in now do (`fadetime`).
- Underwater, sound effects are muffled and softened; music isn't.
- Shell casings clink when they land: the sound comes from client-only aliases in `global/*.scr`, which the client now reads.
- Levels: music sits below the effects, and a soft limiter rounds off peaks instead of clipping (peaks were hitting full scale during fights).
- Checked with the sound log on Bank (track changes, 23 shell sounds in one burst, peaks under full scale). Underwater muffling and the overall balance need ears.
- Play-tested on Bank by Erik: music and the sound balance sound right.

## Block 12 (2026-11-11)

- New Game in the menu: choose a difficulty and start from the beginning or any level. The list is in story order with the levels' own titles (38 levels from "Introduction" to "Thrall's Pit"), found by following each map's exits from the first map, so it covers SiN's branching routes without any hand-made list.
- A new game reloads the game library from scratch, as Quake II does, so no weapons or script state carry over. A headless test restarts four times without trouble.
- Options: mouse sensitivity, invert mouse, music and effects volume, difficulty. They apply immediately and are remembered in `config.txt`.
- Checked in the app with injected keys: New Game page, starting Abandoned Buildings from it, the Options page, and options written to disk. All 63 maps and the save test still pass.
- Play-tested by Erik: New Game and Options work.
- Not yet: key bindings, the mission computer, pickup messages.

## Block 13 (2026-11-11)

- On-screen text from the game, through a reconstruction of SiN's layout language (the client that drew it was never released):
  - Dialogue subtitles with the speaker's portrait. SiN only sends them when its `dialog` setting allows; a new Subtitles option (on by default) turns them on.
  - Opening captions ("2:29 PM - July 17th, 2037 / Freeport City Bank / Robbery In Progress"), typed out as in the original.
  - Pickup icons, centre messages ("This door is jammed", "You need this item"), and script fades to and from black.
- Mission computer on Tab, the key the game itself mentions ("Mission Status Updated (TAB)"), also F1/M: the level script's objective list with checkboxes, on a panel.
- Checked in the app on Bank: subtitles through the opening cutscene, the caption typing over the fade, and the mission computer listing Bank's objectives. All 63 maps and the save test still pass.
- Erik's play-test: pickup icons appeared during the opening caption (the starting loadout being handed over). Pickups now show only with the HUD, and not for what the game hands out as a level starts.
- Play-tested by Erik after the fix: subtitles, captions and the mission computer look right.
- Not yet: end-of-level screens (intermission layouts), text on in-world computer consoles.

## Block 14 (2026-11-11)

- End-of-level screens: the game's own layout files with the episode artwork, the mission's objectives ticked or crossed, and the next mission's screenshot and briefing. Shown as the next level loads, game paused, until a key. Checked on Bank by running its own level-complete script.
- The layout interpreter now follows SiN's real model (y-up, every item anchored at its bottom-left corner, a 640x480 frame for intermission layouts), worked out from those files. It adds fills, borders, the loading bar, boxed and bold text, and edge justification.
- In-world computer screens: each console's screen face shows its layout and text buffer, rendered into a texture when the content changes. Bank's security monitor shows its LOCKED / HIGH status; the ATMs fill in when used.
- All 63 maps and the save test still pass.
- Play-tested by Erik: end screen and terminals look right.
- Not yet: typing into terminals (menu consoles such as Bank's security console).

## Fix: holes in walls (2026-11-11)

- Erik saw dark, glowing specks in walls that looked like old bullet holes. The texture loader treated palette colour 255 as see-through in every texture, but about 1,700 solid textures use it for a few ordinary pixels, so those pixels became pinholes showing whatever was behind the wall. Now only textures marked as masked in their header (flag bit 0x2: grates, pipes, fences; 27 of the 28 real cut-outs) get see-through pixels.
- Checked with before/after screenshots of Bank's courtyard wall. All 63 maps still pass.

## Block 15 (2026-11-11)

- Using in-world computer terminals. Pressing E at one hands the keyboard to it, as in the original: arrow keys and Enter pick menu items, typing goes to its command line, Esc steps away. Everything goes through the game's own console commands, so the level scripts react as written.
- Terminal menus are read from the game's menu files (`menus/<level>/*`): the highlighted item is drawn with its own "selected" look. Typed lines show at the bottom of the screen with a blinking cursor; scrolling text fills from the bottom up.
- Checked on Bank's security terminal by driving its real script with key presses: moving through the menu, unlocking the security doors (status changes to UNLOCKED), the command prompt (`dir` lists the directory), and the account database ("blade" shows the account number and PIN). All 63 maps and the save test still pass.
- Not checked in play: walking up to a terminal and pressing E (the test entered the terminal directly), and terminals that switch the view to a camera (docks, xeno).
- Erik's play-test: the terminal works. Dying left a white screen and nothing else. The white fade is the game's own; after it, the game waits for the client to show the load menu (`menu_loadgame`), which the app ignored. Dying (or failing a mission) now opens Load Game once you press a key, as in the original.
- Play-tested by Erik after the fix: terminals and the death-to-load-menu flow work.

## Block 16 (2026-11-11)

- New progression test, `work/engine/test_progress.sh` (about 5 seconds):
  - Every exit of every story level: the player is moved into the exit trigger with the game's own script command and must arrive in the level it names with control. 33 exits pass; 3 wait for something the player has to do first (oilrig, jungle2), which is expected.
  - A campaign run from the first map to the credits, carrying the game state along, as a player would: 22 levels are left through their real exits; 8 only open their exit after real play (the helicopter gunner in the intro, subway, biomechb, dam, oilrig, jungle2, gorge, the Thrall boss), so the test skips those through their own script exit and lists them. Jungle works as the hub it is (out to jungle2, back, then on to the gorge).
- Found and fixed: beating Thrall ends the game with `map sinend.avi+ending` (a video, then the credits). The engine didn't understand that form, so the credits would never have loaded. It now goes to the credits; the end video isn't played yet.
- All 63 maps still pass.
- Not yet: a bot that actually plays the 8 levels that need it (paths, doors, objectives, the gunner).

## Block 17 (2026-11-11)

- Started a walking bot for the headless tests (`work/engine/nav.h`, `sin_headless ... --walktest <map>`). It maps where the player can walk (stairs, crouch-only vents, ladders, long drops), finds the shortest route to an exit, and follows it: running, crouching, pressing Use on doors, jumping when stuck, and shooting enemies it sees. Exits up in the air (Bank's lift) count when it stands below them.
- Result so far: 1 of 36 exits reached on foot (Estate Sinclaire to part 2). The rest show what's missing:
  - swimming (the underwater and sewer levels start in water);
  - jumps across gaps, and riding lifts and platforms, without which most levels fall apart into separate pieces;
  - objectives: in Bank the route exists, but the bot stops at the security doors, which need the terminal and keys.
- The progression test got more robust: it now moves the player to a spot inside an exit where he actually fits (one exit's middle was inside a wall). Oil Rig starts with Blade on a vehicle and Jungle Pass 2 pushes him back from its exit, so those two really need play. 33 exits pass, the campaign still reaches the credits, and all 63 maps pass.
- Not yet part of the regression tests (it isn't reliable enough to fail on).

## Block 18 (2026-11-11)

- The walking bot can now swim (3-D in water, climbing out at the edge), make running jumps (up ledges and across gaps), and keeps a unit of clearance each side so it doesn't plan through gaps exactly as wide as the player. Routes start from where its map starts (drops are one-way).
- The areas it can reach grew a lot (the docks from 500 places to 33,000, the underwater passage to 106,000), and in Bank it gets halfway along its route. It still reaches 1 of 36 exits on foot.
- What stops it now is mostly objectives, not movement: Bank's teller security gate (opened by the script after events), a Biomech door that needs the Blue Card, script-driven lift and warehouse doors. `WALK_DEBUG=1` names the blocking entity.
- Progression test (33 exits, story to the credits) and all 63 maps still pass.
- Next for the bot: objectives (keys and items, buttons, terminals, lifts).

## Block 19 (2026-11-11)

- Walking bot parked, after Erik asked whether we were hitting a wall: making it solve each level's puzzles (key cards, scripted gates, terminals, lifts) on its own would take many blocks for little gain over play-testing. The unfinished objectives draft was discarded; swimming, jumps and the progression tests stay.
- Beams: the game's `func_beam` entities now draw. Quake II-style coloured lines (the deadly lasers in the underwater passage) and model beams strung along their texture: jagged electric bolts that re-form ten times a second (Biomech Factory's energy core), and the silo generators' soft energy beams. Checked with screenshots in all three maps. All 63 maps still pass.
- Testing aids, since later levels are far into the campaign: `sin <map> --at x,y,z[,yaw]` starts a level with the player placed there (in god mode); F11 toggles fly mode (the game's noclip cheat); F12 shows the current position as an `--at` option. The tests' player-moving trick moved into the engine (`Engine::movePlayer`).
- Compared with frames of the original that Erik sent from a video of Biomech Factory:
  - Surfaces without lighting (glowing panels, the energy core) were drawn twice as bright as they should be; they're now at their real brightness.
  - Water textures (marked in their own header) are see-through, as SiN drew them: the energy core is now the pale, translucent green of the original. Lava stays solid.
  - Scrolling surfaces move (conveyor belts, flowing water and blood, the core).
  - Lightning bends more gently.
- The frames also show SiN's real HUD (ITEMS and AMMO bottom left; HEALTH and the armour body figure bottom right, on a blue bar), which differs from our reconstruction.

## Block 20 (2026-11-11)

- Back on the walking bot at Erik's request. The runaway loop from block 19 was a clock that wasn't started: every new route counted as stuck at once.
- The bot (`work/engine/play.h`) now plays rather than just walks: it follows the route to the exit; when something is in the way it shuts that spot and re-routes; when there's no route it goes to the nearest thing a player would try (items, buttons, trigger areas, terminals, choosing their menu entries one by one), gives up on things it can't reach, and tries them again after picking something up. Hard limits keep every run to a few seconds.
- In Bank it now picks up the weapons, the coin, the evidence and the keyring, and gets through the key doors. Its stuck reports read like Bank's puzzle list: security doors (unlocked at the security terminal), key doors (need the keyring), the vault door.
- It still reaches 1 of 36 exits. What stops it: lifts (Bank's security office is upstairs, and the walkable map can't ride lifts yet), gaps in the walkable map, and levels that start with nothing to try. Terminals were used in the warehouse and the underwater passage.
- Progression test and all 63 maps still pass.

## Block 21 (2026-11-11)

- Bank's exit turned out not to need a lift: it's a hole opened by shooting a damageable wall. The bot now also shoots things meant to be shot (damage triggers, exploding walls, glass) from a spot that sees them.
- Lifts: moving platforms (SiN's script-driven "vators", doors, plats) are linked to the floors beside their shaft; the bot stands on the platform, presses Use and waits for it to reach the next floor.
- Shorter stuck timeout, four hours of game time per exit (still seconds of real time).
- Result: some levels got much closer (Biomech Factory from 2,500 to 600 units from its exit, Xenomorphic Studies from 3,400 to 1,700), others didn't, and it still reaches 1 of 36 exits. Each level fails differently: one-way drops strand the bot, gaps in its walkable map, and level-specific puzzles. Parked again, with the tools in place.
- Progression test and all 63 maps still pass.

## Block 22 (2026-11-11)

- Scripted surface changes: levels switch conveyor belts, flowing surfaces and see-through panels on and off from their scripts (`@fab3conv trans_mag 0`). The engine never handed the map's surfaces to the game's surface manager, so those script lines failed (the `SurfaceModifier` warnings in the log). It now does, right after the level spawns, and the renderer follows the game's surface states every frame: scrolling starts, stops and changes speed smoothly, and translucence changes apply.
- Checked in Biomech Factory: the game tracks its 16 named surfaces, and the script stops two conveyors and runs the third. The warnings are gone. All 63 maps, the progression test and the save test (Bank, Biomech Factory, Chemical Plant, underwater passage) pass.
- Play-tested by Erik in Biomech Factory: the conveyor belts look right.

## Block 23 (2026-11-11)

- Breaking objects: glass, clocks, bookcases and other breakables now shatter into pieces of themselves. The object's own triangles are cut into irregular shards (sized as the game asks, keeping their texture) that fly off along the hit, tumble, land and fade, as the original client did. Checked with screenshots of Bank's wall clock breaking.
- Found on the way: masked textures (grilles, handles, the clock hands) mark see-through pixels by colour (magenta), not by palette slot 255. 101 of them use another slot and showed magenta patches (the clock's hands had a magenta block). Fixed; solid walls still aren't cut.
- Gibs were already right: SiN's body parts are game entities with their own models, which we draw. Only rare "tessellated" deaths use the red spray.
- All 63 maps pass.
- Erik's play-test: the game froze. Cause: block 22's surface hand-over gave every unnamed surface the same empty group name, so the game's surface manager had one entry for all of them, built from a surface with no damage threshold. Shooting any breakable surface (in Bank, nearly all of them are light fixtures) then looped forever in `SurfaceModifier::DoDamage`. Unnamed surfaces are now named by their number, as SiN's tools did; lights can be shot out as in the original. Checked by damaging Bank's light surfaces from a script; all 63 maps and the save test pass.
- Play-tested by Erik after the fix: breaking glass, the clock and shooting lights look right; no freeze.

## Block 24 (2026-11-11)

- Key bindings: Options → Controls lists every action (moving, jumping, crouching, walking, fire, use, weapon switching, each weapon, quicksave, quickload, mission computer, mute). Enter waits for the key, mouse button or wheel turn to use; Backspace restores that action's default; "Reset all to defaults" is at the end. Up to two inputs per action; a key taken by another action moves over. Saved in `config.txt` with the other options. Esc (menu) and the testing keys F11/F12 stay fixed.
- Defaults are the old keys, plus the arrow keys for forward and back; the mission computer is Tab or M.
- Checked in the app: the Controls page, rebinding Jump to J (shows "J or Space"), and the binding written to config.txt. All 63 maps pass.
- Play-tested by Erik: movement and the Controls page work.

## Block 25 (2026-11-11)

- Temporary models (`TE_TEMPMODEL`): besides sprites (explosions, already drawn), the message can carry a `.def` model; these now appear too, placed, oriented (including random pitch/yaw/roll), scaled, animated (once or looping, normal or fast) and faded as asked. SiN 1.10 itself only sends the explosion sprite this way, so this is for completeness; checked by injecting a message for the large health model.
- All 63 maps pass.

## Block 26 (2026-11-11)

- Body-part hits: the game's `fulltrace` (bullets, melee, pulse rifle and others) now tests the shot against the character's actual triangles in its current pose, as the original engine did. A hit reports the body part, so damage follows SiN's own rules: head shots do triple damage, helmets and arms take less, and armour is worn per piece (helmet, vest, pants). Shots that pass between legs or past an arm now miss instead of hitting the character's box.
- Checked with two minutes of headless combat in Bank: hits on heads (x3), helmets (x0.3), legs, arms and torsos, including the thugs' hits on Blade wearing down his vest.
- `fulltrace` was the last engine service still marked as unimplemented: all 63 maps now report none. Maps, progression and save tests pass.
- Play-tested by Erik: fights look about right.

## Block 27 (2026-11-11)

- Shell casings now clink on every bounce that's hard enough, not just the first: full volume on landing, quieter as they skitter to rest, at most four clinks per casing. Checked with the sound log while firing the assault rifle (a full clink per shot, then a quieter second one).
- Play-tested by Erik: casing sounds look right.

## Block 28 (2026-11-11)

- Movies: SiN's three movies were on the CD image all along (`setup/data/base/movies/`), beside the data archives that were copied; the copy tool now takes them too, into `work/assets/baseq2/movies/` (not in git). The logo and intro are Cinepak; the ending is Indeo 5, which is impractical to decode ourselves, so (Erik's choice) the app plays them with FFmpeg from Homebrew, like SDL3.
- The game now opens with the Ritual logo and the intro movie (skippable with any key or click; skipped when a level or `--at` is given, for testing), and beating Thrall plays the ending before the credits, the game paused meanwhile. The soundtrack goes through our mixer (game sounds held, the same soft limiter).
- Checked in the app with screenshots of all three movies and the sound log for the ending's soundtrack. All 63 maps pass.
- Erik: skip the logo and intro on launch (they waste time), keep the ending. They now play only with SIN_INTRO_MOVIES=1.

## Block 29 (2026-11-11)

- Launcher: the app now opens on a launcher screen in SiN's menu style. Play; Import game data from disc image (pick an `.iso` or `.cue`/`.bin` of the SiN CD in the system file picker; the app reads the disc itself, no Python, and copies the four data archives and the movies to `~/Library/Application Support/SiN Recomp/`, with a progress bar); Intro movies at start (the setting from block 28, now saved in `config.txt`, off by default); Fullscreen; Quit. Launching with a level or `--at` skips it, for testing.
- The app finds game data passed with `--assets`, else in the repository (development), else the imported copy, so it no longer needs to live inside this repository. Before any data exists the launcher uses SDL's built-in font.
- Checked: importing from Erik's CUE/BIN gives byte-identical files to the earlier copy; screenshots of a fresh install (no data, importing, imported with the SiN logo) and of a normal launch, and Play starts the game. All 63 maps pass.
- Erik's fresh-install test: after the import the keyboard stayed with the macOS file picker; the launcher now raises its window when the picker closes. Play-tested by Erik: the launcher and a real import from his CUE/BIN work.

## Block 30 (2026-11-11)

- Releases: a `VERSION` file (0.1.0), shown on the launcher and in the app's Info.plist. Bumping it on `main` makes GitHub Actions build the app on Apple silicon and publish release `v<version>` with `SiN-Recomp-<version>.dmg`; the workflow can also be run by hand to get the DMG without releasing.
- The DMG's app is self-contained: `work/engine/package_macos.sh` copies the libraries it links into the bundle and relinks them, and release builds use a minimal static FFmpeg (`work/tools/build_ffmpeg.sh`: only AVI, Cinepak, Indeo 5 and PCM; LGPL), so only SDL3 is bundled. Signed ad hoc (no Developer ID), so the first launch needs right-click > Open; a read-me in the DMG says so.
- Checked locally: packaging with Homebrew's FFmpeg, the packaged app loading SDL3 and FFmpeg from its own bundle. The minimal FFmpeg build itself first runs on GitHub (running its download and configure here was blocked by the permission system).
- First release published: v0.1.0, built by the workflow (a 3.2 MB DMG; only SDL3 bundled). It was built on GitHub's macOS 26 machines, so it needed macOS 26.
- Release pipeline improvements (v0.1.1):
  - Built for macOS 15 or later: a macOS 15 build machine and deployment target, checked before releasing.
  - A smoke test before each release: the app inside the DMG runs a self-test (`sin --selftest`: libraries load, the game library loads, the movie codecs are there).
  - Release notes now come from this progress log: what it gained since the previous release.

## Block 31 (2026-11-12)

- Sound balance: read the original sin.exe to find how it mixed. It had three separate volumes: effects at 0.7, music at 0.7 and script dialogue at 1.0 (dialogue not turned down with effects). Ours played music about 8 dB under that and dialogue no louder than effects. The mixer now follows the original: Options has Music, Effects and Dialogue volume, where 100% is the original's balance (new installs start there). A Music volume saved by an earlier version keeps the music where it was; set it to 100% to hear the original balance.
- Sounds asking for more than full volume (the game allows up to 4x, meaning "carries further") are capped at full when close, as the original did; several entities playing the same ambient loop add up but are capped together, as the original did.
- Found and fixed: the 64 sound slots filled up with distant, silent ambient loops in busy levels (the underwater passage had 63 loops), so every new sound cut off the previous one (a gunshot could cut a line of dialogue), and some nearby ambience never started. Now 128 slots, and when full the sound dropped is one that can't be heard, else the quietest, never dialogue.
- The limiter now turns loud passages down smoothly instead of bending each sample, which distorted loud music.
- Underwater muffling checked in a real run (the underwater passage starts submerged): it engages. The original had no underwater filter; ours stays as a gentle extra.
- Measured every soundtrack: their loudness differs a lot by level (the underwater base's calm track is about 11 dB louder than Bank's). That's how the data is, so it stays.
- All 63 maps pass.
- Play-tested: the sound balance sounds right.

## Block 32 (2026-11-12)

- The HUD is now the original one. SiN's client drew its HUD from a layout file in the game data (`huds/hud01.hdh`), not from code; the port now reads that file instead of our own reconstruction. What each HUD command does (number colours, bars, armour overlay, pickups) was read from the original sin.exe.
- What changed on screen: the blue status strip along the bottom with ITEMS, AMMO, HEALTH and ARMOR plates; the armour figure with an amount per piece (head, chest, legs), tinted by its condition, between a health bar and an armour bar; the weapon icon with the clip count; the selected item in its box. Health and ammo digits are blue and blink red when low (health 25 or less, ammo 5 or less). Powerups recolour the strip (shield white, adrenaline yellow, cloak grey, mutagen red) as the file says.
- Pickups now appear where the original put them: health, weapons, armour and items each stack in their own place above the HUD and fade out over 4 seconds.
- Checked with screenshots in Bank (the HUD, and the armour pickups as the opening ends). All 63 maps pass.
- Play-tested: the HUD looks right.

## Block 33 (2026-11-12)

- Dialogue subtitles now look and behave as in the original, read from sin.exe: the speaker's portrait at the lower left and the line in a framed text box beside it (the frame is built from the game font's border characters), wrapped at 30 characters, kept up 0.7 seconds a word (at least about 4 seconds) and fading out over the last second. Before, it was a dark rectangle of our own design.
- Layout text boxes (`boxtext`, used by some in-game screens) use the same framed box.
- Fixed a pink fringe around text and other see-through art (menus, HUD, masked textures): the see-through pixels are stored as magenta, and smoothing blended that into the edges. Also fixed faint lines between rows of text.
- Checked with screenshots of Bank's opening conversation and the HUD. All 63 maps pass.
- Play-tested: the subtitles look right.

## Block 34 (2026-11-12)

- The mission computer (Tab) now looks as in the original, read from sin.exe: a purple frame in the middle of the screen with a "Mission Status" title box on top, and the level's objectives inside. A level without objectives shows "No Mission Objectives" instead of an empty panel. Before, it was a blue panel of our own design.
- Checked with a screenshot of Bank's objectives. All 63 maps pass.
- Play-tested: the mission computer looks right.

## Block 35 (2026-11-12)

- Blood, sparks and bullet impacts now follow the original's particle code, read from sin.exe. Particle colours come from the game's own colour styles (defined in its scripts as letter sequences or small colour-ramp images), not from colours we picked: blood is dark red droplets that fade over 3 seconds, armour sparks start white-hot and cool through yellow and orange as they fall, and bullet hits on walls give small grey gunsmoke puffs with a few chips. How fast they move, how they fall and how large they look also match the original.
- Explosions and fist strikes still use our own effect for now.
- Checked with screenshots of blood, sparks and gunsmoke in Bank. All 63 maps pass.
- Play-tested: blood, sparks and impacts look right.

## Block 36 (2026-11-12)

- Big explosions (rockets, barrels, exploding scenery) now look as in the original, read from sin.exe: SiN's orange fireball sphere bursting out, the explosion animation and two smoke rings, all growing as they fade, an orange flash of light, and a shower of glowing orange sparks. Before, it was a spray of our own design.
- The original's fade depended on the computer's frame rate; the port reproduces it as it looked at the 30 frames a second of the time, so explosions last the same on any Mac (the fireball about a second).
- Punches hitting walls raise a small puff of gunsmoke as in the original.
- Checked with screenshots of an explosion in Bank. All 63 maps pass.
- Play-tested: explosions look right.

## Block 37 (2026-11-12)

- Computer terminals (ATMs, security consoles and the like) now show their text as the original did, read from sin.exe: white text on the screen's black, with the line you type at the bottom, no prompt sign, and the game font's own blinking cursor. Before, the text was green on dark blue with a "]" prompt, our own design.
- Checked with screenshots of Bank's ATM and security terminal. All 63 maps pass.
- Play-tested: the terminals look right.

## Block 38 (2026-11-12)

- Weapon and model effects that were missing are now drawn, following the original (sin.exe):
  - the stun gun's lightning and the pulse rifle's secondary-fire beam (`shootbeam`), from the barrel to the first wall in the line of fire;
  - particle bursts launched by models (`spawnparticle`, `bonespawnparticle`): the pulse rifle's shock, the quantum weapon's burst and an engine's exhaust, in the game's own colour styles;
  - the spider mine's explosion (`explosion`), which uses the big explosion.
- Beams from weapons are drawn the same way as the level's beams, so they match. A few of the original's beam options (rolling, random frames, overlapping segments) aren't reproduced yet.
- Checked with screenshots of test beams in Bank; the weapons themselves need play-testing. All 63 maps pass.
- Play-tested: the weapon beams and effects look right.

## Block 39 (2026-11-12)

- The menu (Esc) is now the original SiN menu. The game data holds its whole menu as a script (`menus/main.mnu`); the port now runs that script, with what each of its commands does read from sin.exe. You get the original screens: the metal frame with the glowing SiN sign, the round main menu (Game, Headquarters, Credits, Quit, Controls), the skill choice (Rookie, Officer, Hardcorps), the load and save lists, and the Controls screens for sound, game options and keys, with the original's blinking cursor, typed-out descriptions and F1 help.
- Settings in these screens work: sound effects, music and dialogue volume, music on or off, mouse speed, invert mouse, crosshair on or off, dialogue subtitles, and the HUD layout (bottom, top, left or right side: the original's four HUD files). Settings that don't apply to a modern Mac (mouse filter, sound hardware, CD music, joystick...) can be changed but have no effect.
- Keys: the original's key screen lists its actions; new ones that work now are turning and looking with the keyboard (arrows, Page Down, Delete, End to centre) and using and choosing inventory items (Enter, [ and ]).
- Saves use the original's ten slots: slot 0 is the automatic save made when a level starts, 1-9 are yours.
- Multiplayer, demo playback and the video-driver screens aren't available and say so.
- One addition to the original: "Level select..." on the new-game skill screen, to start any level.
- Saves and settings from earlier versions: quicksave stays on F5/F9; saves in the old slots 1-5 still load from slots 1-5; the earlier Options settings carry over.
- Checked with screenshots of the main, skill, options, keys, load and level select screens, and scripted runs of starting a new game, saving, loading, changing a setting and quitting. All 63 maps pass.

## Block 40 (2026-11-12)

- Smaller details now match the original (read from sin.exe):
  - Messages in the middle of the screen (locked doors and the like) stay up 2.5 seconds and fade out over the last second; script captions use the same place, size and fade, so a new one replaces the old, and typed-out text clicks as each letter appears.
  - The menu makes the original's sounds when opening a screen, moving the selection, changing a setting and going back.
  - The crosshair setting in the menu chooses between the original's five crosshairs (or none).
  - Punching a wall makes the original's sound for the surface: wood, metal, stone, water or dirt.
- Still approximated: the exact flight of the small chips from bullet hits, and three rarely seen beam options.
- Checked with screenshots and the sound log. All 63 maps pass.
- Play-tested: the original menu and the details look right.

## Block 41 (2026-11-14)

- Bullets hitting walls now chip off little pieces of the wall itself, as in the original (read from sin.exe and its renderer): a few small triangles cut from the surface's own texture, lit like the spot they came from, that fly off, tumble, bounce and trail grey dust, then lie on the floor for a while and fade. Before, the chips were grey dots of our own design.
- Breaking glass and breakable walls now use the same original code: the broken surface is cut into pieces the way the original cut it, thick pieces have depth, and they fly, bounce with a sound for the material (glass, metal, wood, stone), settle flat on the floor, stay 15 seconds and fade out. Before, the pieces fell flat to the floor and vanished after a few seconds.
- Hitting a breakable or a door now raises a bigger dust puff and no chips, and hitting other objects nothing, as in the original.
- Still our own effect: characters breaking apart (ion and quantum weapon deaths), and the ricochet sound bullets make now and then.
- Checked with screenshots of bullet hits in Bank. All 63 maps pass.
- Play-tested: bullet chips and breaking glass look right.

## Block 42 (2026-11-14)

- Characters now break apart as in the original. A hit from the ion gun makes the victim's body burst into its own triangles, which fly out, snap back and fade with a sparkle trail; quantum deaths pull the pieces in, out and in again before they fade. Other things that break into pieces (boxes, shields, objects) are cut from their own models too. Before, all of these were a red spray of our own design.
- Bullets now ricochet audibly as in the original: about one hit in five makes a ricochet sound for the surface (wood, metal, stone, dirt, flesh or water).
- Checked with screenshots of an ion hit on Mancini in Bank and the sound log. All 63 maps pass.

## Block 43 (2026-11-14)

- Breaking pieces and bullet chips are now drawn exactly as the original drew them (read from its renderer). Their brightness was already right: the original lit them on the same scale as the walls, so a chip is as bright as the spot it came from. What changed is how they turn: the original tilted pieces the opposite way from characters, which is what makes them settle flat on the floor; ours could come to rest slightly askew.
- See-through pieces (glass) no longer hide pieces behind them.
- Checked with screenshots of chips flying and at rest in Bank. All 63 maps pass.

## Block 44 (2026-11-14)

- The menu's Video screen (Controls, then Video) works now; it used to say "Not available". It has what matters on a Mac:
  - Video Mode: Default, Enhanced, Enhanced x2 and Enhanced x3 are a window 800, 1200, 1400 or 1600 wide, the height following the screen's shape, shrunk if needed to fit the screen. Native is full screen at the screen's own full resolution (it replaces the launcher's Fullscreen setting; if that was on, you start in Native). The mode takes effect with "Apply Changes...", as in the original.
  - Brightness, working as in the original (it lightens or darkens the textures, not the lighting).
  - "Reset to Defaults..." goes back to Default and normal brightness.
- Left out because they only made sense on 1998 PCs (or are covered by Video Mode): the six ready-made settings for low to high-end machines, the video driver (the port always uses OpenGL), 8/16-bit textures (always full colour), a separate Full Screen switch, Screen Size, and the Advanced Video screen. The port uses the best setting for each of those: smooth texture filtering, vsync, and all lights, particles and breaking pieces on.
- Checked with screenshots of the Video screen and of Default against Enhanced x3. All 63 maps pass.

## Block 45 (2026-11-14)

- The launcher always opens in a window half the size of your screen, centred, even when the game itself is set to full screen (Native); your Video Mode takes over when you choose Play.
- Fixed: in full screen (Native), switching to another app with Cmd+Tab and back left the game hidden and impossible to bring back. Full screen is now a borderless window covering the screen instead of a separate macOS full-screen space, and switching back works.

## Block 46 (2026-11-14)

- The menu's Audio screen shows only what applies to a Mac: Sound Volume (was "Sound FX Volume"), Music on or off, Music Volume and Dialog Volume. Left out: sound quality (always high), CD music (the music switch covers it), sound compatibility and 3D sound hardware (1998 Windows sound card settings; sounds are positioned in stereo as the original did).

## Block 47 (2026-11-14)

- Smoother graphics, always on: 4x anti-aliasing smooths the jagged edges of walls, characters and objects, and anisotropic filtering keeps floors and walls sharp when seen at a shallow angle instead of blurring in the distance. On an M3 Pro the game still runs at the display's full 120 frames a second. The game's own textures are still the 1998 originals, and see-through parts like grates keep hard edges.

## Block 48 (2026-11-14)

- The menu's key settings (Controls, then Keys) are shorter: turning and looking with the keyboard (turn left/right, look up/down, center view), sidestep, use weapon, mouse look, keyboard look, the link to multiplayer setup and the two "restore default" entries are gone. The mouse does the looking; the arrow keys, Page Down, Delete and End no longer turn or look.
- Game Options: mouse filter, joystick, look spring, look strafe and free look are gone (the mouse always looks; there's no joystick support).
- Always Run now works: with it off you walk, and the Run key (Shift) runs.
- Handedness now works as in the original: Left shows the gun on the left and shots leave from that side; Center (Off) hides the gun and shoots from the middle.

## Block 49 (2026-11-14)

- The launcher and the game are now separate: Play opens the game in its own window, and the launcher stays open behind it. Pressing Play again while the game is running doesn't start a second copy ("SiN is already running."); once the game is closed, Play starts it again.
- Dock icons: the launcher shows the HardCorps emblem and the game the red SiN sign from the menu, both taken from your game data (so they appear once the data is imported).

## Block 50 (2026-11-14)

- Quit on the main menu now exits right away. The original first showed a screen with "Logon as a new user..." (separate settings for several people sharing one PC) and "Quit the game..."; the port has one player, so that screen and the logon screen are gone.
- The main menu no longer has Headquarters (the training level); Multiplayer moved from the Game screen into its place in the ring. Multiplayer itself still isn't available in the port.
- Fixed: the main menu's Multiplayer segment was tilted; it now sits in the ring exactly where Headquarters was.
- On the round main menu and Game screen, the Left arrow now also moves clockwise (like Down) and Right counter-clockwise (like Up).

## Block 51 (2026-11-14)

- Fixed: in the helicopter level (Air Assault on FCB) the view was blocked by the inside of the helicopter. Characters and objects are now drawn from the outside only, as the original drew them, so you see out of the helicopter again.
- Fixed: after dying, the Load Game screen could not be left. Esc now goes to the main menu, where you can start a new game or load one.
- The game now starts on the main menu when you press Play in the launcher, instead of going straight into the Bank level.
- Fixed: in the helicopter, shots hit the inside of the helicopter at some angles instead of the thugs. Shots now pass out of a model you're inside, as in the original, which only lets bullets hit the outside of characters and objects.
- Fixed a crash in the helicopter level: the rocket turrets were missing their launcher (part of their model definition wasn't read) and crashed the game when they spotted you. They now have it and fire rockets as in the original.

## Block 52 (2026-11-15)

- Fixed: in the helicopter, you sat too high and could see out through the helicopter's walls when you turned around. As in the original, a player riding a vehicle is now seated (crouched), so you look out of the open door from inside the cabin and see its walls and roof around you.
- Fixed: your seat in the helicopter was in the wrong place, so looking behind you showed the city through the helicopter's wall. Seats and attachment points (guns in hands, rotors) now sit in the middle of the marker the model gives for them, as in the original, which puts you at the door with the cabin wall behind you.
- Fixed: the helicopter's door gun sat off to the right with one handle cut off. Models now use the offset their definition gives (`origin`), as the original did, so the door gun is centred with both hands on it. This also moves the first-person weapons and the 60-odd other models that have such an offset (tires, gibs, hats, bees, mines) to where the original drew them.
- Characters, weapons, the helicopter and every other model are now lit as the original lit them: by the light of the world beneath them, shaded per vertex by which way each part faces. Before, every model had the same fixed brightness; now characters and weapons take on the light of where they are.
- Fixed the new model lighting: models measured their light from the wrong spot (below the floor) and from faces without lightmaps, so almost everything got the same full brightness. They now take the light of the floor beneath them, as the original does; the door gun, for example, picks up the warm light of the street.

## Block 53 (2026-11-15)

- Fixed: models standing over surfaces without a lightmap (many rooftops, including under the helicopter's hover spot) got only half the light they should, so the helicopter's hull and cabin stayed a flat dark navy. They now get the right light; models are no longer brightened past the original's level, so the door gun and characters take on the dimmer, tinted light of their surroundings as in the original.
- Models are now drawn from the strip and fan lists stored in their files, as the original renderer drew them.

## Block 54 (2026-11-15)

- SiN Recomp now runs on SiN Gold's data, the game's final 1.11 release. It fixes about two dozen script problems of the original 1.00 CD: inventory not being cleared between episodes, missing sounds in the subway levels, broken commands in the water works, a missing console and more. All 65 maps, the level progression and save games were checked on it.
- The launcher imports SiN Gold straight from GOG's macOS installer (`.pkg`), in a few seconds, without installing anything; a SiN Gold disc image (.iso or .cue/.bin) works too. The original 1.00 CD on its own isn't accepted any more, and a launcher that still has 1.00 data asks for SiN Gold.
- Save games made with the original 1.00 CD's data can't be loaded on SiN Gold's data (the level scripts changed), and loading one crashed the game. Saves now remember which game data they were made with, and the Load screen says when a save is from other data instead of crashing. Start a new game after switching to SiN Gold.

## Block 55 (2026-11-15)

- Every detail the port copied from the original 1.00 game program was checked again against SiN Gold's final 1.11 program. Almost everything is the same; these differ and are now fixed:
- The first-person weapon is now drawn the way 1.11 draws it when it's held left-handed, or when the view is wider than normal: with its own fixed view, so it keeps its shape.
- You can now crouch in mid-air, as in the original (for example to jump up into vents and onto ledges). Before, crouching only worked while standing on the ground.
- Bullets now decide whether they hit the front of a character or object exactly as the original does, from which way the model's surface points at each corner.
- Pieces breaking off models now take their light from just above the model, as in the original, instead of from below it, where they often came out too dark.

## Block 56 (2026-11-16)

- The launcher no longer keeps a processor core busy while it sits open: it redrew its still screen every display frame (about half a core); it now waits for a key or window change and uses around 1-2%.

## Block 57 (2026-11-16)

- SiN Gold bought on Steam now works too. Steam for Mac won't install it (it's a Windows game), but Valve's free `steamcmd` tool downloads it; the read-me shows the three commands. Then choose "Import SiN Gold from Steam" in the launcher and pick the downloaded folder. Steam's copy is Nightdive's 2015 re-release (the same game repacked, a few maps and textures touched up, the movies in a newer format), and all levels, the story from start to end, and save games were checked on it. A copy of the game's folder from a Windows PC's Steam library works the same way.
- "Intro movies at start" in the launcher now works: the game started from the launcher skipped the intro movies even with it on.
- The launcher now has one import item for each store, "Import SiN Gold from GOG" and "Import SiN Gold from Steam", each with a line saying what to pick, and both start in Downloads. SiN Recomp now supports SiN Gold from GOG and Steam only: importing from disc images (.iso, .cue/.bin) was removed.

## Block 58 (2026-11-16)

- On the round main menu and Game screen, Left and Right now turn the ring the other way: Left goes the same way as Up, Right the same way as Down. They now also work as soon as a menu opens, before Up or Down was pressed.
- Models now get the skin a level asks for. The game names a model's skins after their image files, and SiN Recomp named them differently, so 128 objects across the levels showed their first skin instead: the police cars in front of the bank (now in police colours), office chairs, coffee mugs, Elexis's outfits in cutscenes and more.
- Weapons and anything else held at a model's attachment point now sit the way the original turns them. Characters held their guns pointing up past the shoulder (the two thugs talking on the roof at the start of the first level); they now hold them level in their hands.

## Block 59 (2026-11-16)

- Testing: the automatic test player that walks levels on its own now uses door handles, lids and lockers, notices when something it used opened a new way, and climbs long ladders. It reaches 2 of the 36 level exits (from 1).

## Block 60 (2026-11-16)

- The Credits screen in the main menu is readable again (its names were piled on top of each other) and shows at once instead of typing out. It now lists Ritual Entertainment, Nightdive Studios (the 2015 re-release) and this port.
- The Game menu no longer has View Demos (there are no demos to watch). Save Game, New Game and Load Game now sit side by side over the top of its ring.
- The window title no longer shows the player's health; it shows only the level's name.
- Chips knocked off surfaces by gunfire no longer flicker as dark squares once they come to rest (most visible on wooden planks).
- Fires and other self-animating sprites (pulse rifle shots, some effects) now animate; they showed a single still frame.
- Flying gibs leave a blood trail again, as in the original (the pigeon shot in the opening cutscene now bursts in blood), and rockets leave a smoke trail.
- Ladders no longer show purple between their rungs: the gaps are see-through, as in the original.
- The main menu opens with Game selected, so Enter goes straight to it.
- Pieces of broken things lying on top of one another no longer flicker as dark squares (paper from a shattered notice or table).
- Trash and papers on floors (Construction Site, Bank) no longer show a black checkered pattern.
- Metal gratings and other see-through floors are no longer slippery.
- Flickering and switched lights now change the lighting of the world as in the original (Construction Site's generator room no longer has odd colours).

## Block 61 (2026-11-17)

- Chain-link fences, gratings, railings, ladders and other see-through textures now have smooth edges instead of jagged, stair-stepped ones, at no cost in speed.
- Checked on a MacBook Pro with a 120 Hz ProMotion screen: the game runs at a steady 120 frames a second there.

## Block 62 (2026-11-17)

- New in Game Options: Harmless Rats, on by default. Rats no longer chase and bite you; you can still kill them. Turn it off to play with the original's rats. It takes effect at once, also on rats in saved games.
- Games saved after starting a level at a chosen spot (for testing) can be loaded again in a later session.
- Riding the subway train, lifts and other moving platforms no longer stutters: the view now moves smoothly with them, as the original's client did.

## Block 63 (2026-11-20)

- The launcher no longer keeps your Mac awake: with only the launcher open, the screen saver and display sleep work as usual again. The game itself still keeps the display on while it runs.

## Block 64 (2026-11-25)

- The game data now lives in its own folder, `~/Games/SiN Recomp`, apart from your saves and settings, which stay in `~/Library/Application Support/SiN Recomp`. Game data imported with an earlier version is moved there the first time the launcher starts.
- New in the launcher: "Uninstall game data...", which removes the game data (press Enter twice to confirm). Your saves and settings are kept, so you can import again later and carry on.
- Importing from GOG or Steam only ever writes to the game data folder: saves and settings are never overwritten.
- Uninstall now asks for confirmation for only 5 seconds, counting down: if you don't press Enter again in time, nothing is removed.
- The repository's patch to SiN's original game code now contains only SiN Recomp's own changes. It no longer copies any of the original code around them; it identifies the original by checksums instead, and applies only to the exact original release.

## Block 65 (2026-12-01)

- SiN Recomp's own code is now licensed under the GNU General Public License (version 2 or later). Ritual's game code keeps its original terms.
- The download now includes a Licenses folder with the licence texts for SiN Recomp and the libraries it includes, plus a list of every third-party part.
- The project page and the download's Licenses folder say clearly that SiN Recomp is an unofficial fan project, not affiliated with the owners of SiN.
- The download no longer contains a read-me; how to install and import the game is on the project page.
- The Mac app is now signed with a Developer ID and notarized by Apple, so it opens like any other downloaded app. You no longer need to approve it in System Settings first.
- The licence texts have moved inside the app, so the download shows only SiN Recomp and the Applications shortcut.
- SiN Recomp has its own app icon, the same in Finder, Spotlight, Launchpad and the Dock.

## Block 66 (2026-12-01)

- The app no longer contains any of Ritual's SiN code. Instead, the launcher downloads Ritual's published SiN source from GitHub, checks that every file is exactly the expected release, applies SiN Recomp's patch and builds the game code on your Mac. That takes under a minute, and only happens again when an update changes it.
- Building needs Apple's free Command Line Tools. If they're missing, the launcher shows "Install dependencies...", which opens Apple's installer, with a clipboard icon beside it that copies the Terminal command as a fallback (it turns into a check mark for a few seconds); it continues by itself once they're installed. Homebrew isn't needed.
- "Uninstall game data..." also removes the built game code.

## Block 67 (2026-12-02)

- The Load and Save Game lists no longer run past their box: each save reads as the original's did, its time and date followed by the level's name, cut to fit (the autosave reads "ENTERING" and the level's name).
- The rows of the Load and Save Game lists now sit inside their frame, with "Press F9 to Quick Load" as the top line, as in the original. Rows on the Audio, Game Options and Keys pages are spaced the original way too: they start one line further down, clear of the page's title.
- Walking over a body that carries something now shows the item's icon below the crosshair, as in the original, so you know to press use to take it (the yellow keycard on the chemical worker in SinTek Chemical Laboratory).

## Block 68 (2026-12-02)

- Blade himself now appears in cutscenes that show him from outside, as in the original (he was missing entirely). In the elevator between the two SinTek Chemical levels he wears the yellow chemical suit if he picked it up.
- Computer monitors that belong to a console somewhere else now show its screen, as in the original. The reception desk monitor in the second SinTek Chemical level was blank; it now shows the security menu, and other levels' monitors work the same way.
- Guns carried by enemies are no longer drawn mirrored and inside out. The shotgun guards in SinTek Chemical (and every other armed character) now hold solid-looking weapons, as in the original.
