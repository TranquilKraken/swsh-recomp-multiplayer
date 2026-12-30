# Changelog

## Unreleased

### New
- **60 fps for Pokémon Shield 1.3.2.** Menus, messages and wild battles were tried and run at the right speed. The other
  fixes made for Sword 1.3.2 are now on in Shield too, but were not tried there: story scenes, the stadium crowd, battles
  that stopped after a Dynamax, the faster text speeds and the extra memory for bigger models. So is the fix for the battle
  crash. The mouse in the menus and Gym outfits are still Sword only.

### For testers and developers
- Shield's main is Sword's with a few places moved, and its objects have the same layouts. The hooks stay written with
  Sword's addresses, and `swsh132_addr` (`runtime/hle/swsh60.c`) gives the running build's: the same up to `7000c940b0`,
  a table after it. An address that isn't in the table is logged and not hooked.
- Measured in Shield, 30 fps / 60 fps with only the community's patch / 60 fps now: the X menu cursor's pulse 667 / 333 /
  667 ms; a message typing 133 / 33 / 133 ms; a wild battle's first two messages 5.2 / 2.8 / 5.0 s.
- Not tried in Shield: Dynamax, Gym battles, story scenes, Max Raid Battles, multiplayer.

## 0.6.1 (2026-12-28)

### Changed
- Clearer steps for putting the Expansion Pass in place, for Windows and the Steam Deck, with the folders drawn and a way to
  check that it worked (`README.md` and the `README.txt` of each download).

### For testers and developers
- The last lines of `lasrecomp.log` could be missing after a normal quit. The renderer's exit handler ended the process
  before the log's own had written what was queued (`quick_exit_handler`, `runtime/nvn/vulkan/device.c`). Crash reports were
  never affected. It also made the Steam Deck build's test fail now and then.

## 0.6.0 (2026-12-28)

For Windows and Linux: from here on both have the same version number.

### Fixes
- **The game could close by itself at any moment, most often while a menu was opening or changing.** Three reports on
  0.5.1, all the same crash. Every earlier version has it too. It depends on timing, so it could take hours to show.

### New
- **A native Linux build for the Steam Deck**, `SwShRecomp-<version>-linux-x86_64.AppImage`, made to be installed with Recomp
  Launcher: its setup asks for the extracted game, recompiles it without opening a window, and Play goes straight to the
  game. Not tried on a real Steam Deck or with the real game on Linux yet.
- On a Steam Deck the first start is full screen, with the buttons as printed on it and the game's own shadow resolution.
- Both releases now tell Recomp Launcher where the saves are, so it can back them up, and which settings it can show.
- If the system can't open a window to pick a folder or a file, the start screen says so.

### For testers and developers
- The log of this crash ends with `svcBreak result 0xec01 = 2001-0118`. A `CancelSynchronization` that arrived while the
  thread wasn't in `WaitSynchronization` ended whichever wait came next (`block_current`, `runtime/kernel.c`). On the
  console it stays pending until the thread's next `WaitSynchronization`, and now it does here too. The SDK's `WaitAny`
  leaves one behind when a job finishes while the wait is being set up. The game's main loop waits for its jobs that way
  and then frees memory, and the wait for the heap's lock got "cancelled".
- New test: `tests/runtime/cancel_wait_test.c`, run by `tests/runtime/vnet_test.sh`.
- `--prepare --game=<folder>` does the start screen's setup without a window, for launchers (`docs/STEAM-DECK.md`).
- `--play` opens the start screen when the game isn't set up, or its code is another version's. It used to end with an error.
- `make appimage`, `.github/workflows/linux.yml` (which adds the AppImage to a published release) and
  `tests/linux/appimage_test.sh`.

## 0.5.1 (2026-12-27)

### Fixes
- **In multiplayer, the other player's character didn't move in the Wild Area**: it stood still and jumped to a new place
  now and then. It now runs from place to place. Everyone in the room needs this version: the fault was in what each copy
  sent about its own player. Short stops remain, because a new position arrives only about once a second.
- **At 60 fps, the other player would have walked at double speed** (Sword 1.3.2). They now move as fast as at 30 fps.

### For testers and developers
- The id a copy sends starts with the console's "pseudo device id" (`IApplicationFunctions` 50, `runtime/services/am.c`),
  which was never answered. The game takes an id that starts with zeros for one not filled in, and set the character down
  anew at every position received. It is now this install's player id.
- Tried with two copies on one PC, on foot: the other player runs at 562 units/s at 30 fps and 547 at 60. Link Trades
  still reach the trading screen. Not tried: the bike, camps, *Shield*, 1.0.0.

## 0.5.0 (2026-12-27)

### New
- **Three mods come with the port**, on the start screen's Mods page under "Included". All are off until you turn them on.
  They are made on your PC from your own game when you press Play with one on, which takes a second or two, and made again
  after an update.
  - **Gym outfits** (Sword 1.3.2): choose what you wear in Gym challenges. Go to the changing room door in a Gym lobby and
    press A: any clothes you own can be worn, Gym uniforms included, and the menu there also goes back to the white
    uniform. The choice is kept in `gym-outfit.txt` beside the save; the save itself is not changed. A bag is never shown
    with the outfit.
  - **Black menus**: black menus and battle panels, and grey message boxes. It also hides the Y-Comm button in the corner
    of the screen, and the stamps and player names that pop up above it. Y-Comm still works.
  - **Black menus, X and Y swapped**: the same, and the button pictures show X as Y and Y as X, for an Xbox controller with
    the Western layout. Only one of the two black menus can be on.
- On the Mods page, choices are saved at once instead of when Play is pressed, and the keyboard reaches the switches.

### Fixes
- **A battle's message box could stay on screen over the menus until the next turn** (Sword 1.3.2). It happened with the
  text speed Instant, new in 0.4.0, when A was pressed just as the box opened.

### For testers and developers
- The release has a new folder, `modbuilder`: the program that makes the included mods (`make mod-helper`, from
  `tools/swsh/included_mods`). A finished mod is changed game files, which a release can't have in it. The port starts it
  when Play is pressed and keeps what it made in `cache/included-mods` (`runtime/includedmods.c`). Settings key:
  `included_mods`.
- Neither black menu can be turned on while a mod of your own changes the same screens.
- Gym outfits: `runtime/hle/gymoutfit.c` dresses the player where the game puts the uniform on, and the mod adds the door,
  its menu and its texts. Hammerlocke's Gym has no changing room door, so there it is the right-hand double door; Wyndon's
  is in the locker room. Every door was opened in the game, and an outfit was worn through a mission, the stadium and a
  Gym Leader battle. Not tried: the other body type, languages other than English, multiplayer.
- Black menus, not seen in the game yet: Double Battles, Max Raid Battles, the battle's Info screen as it comes in this
  version, and *Shield*.
- The message box: its opening animation takes 5 frames and its closing one 3, and closing doesn't stop the opening. A
  message that was over within 3 updates closed the box first, and the late "opened" (`f_700095a270`) showed it again. That
  now counts only while the box is still open (`runtime/hle/textspeed.c`). Wild battle with A pressed every 2 or 3 frames:
  the box came back after 4 of 4 such messages before, 0 of 2 now. Trainer battles use the same box; not tried there.

## 0.4.0 (2026-12-26)

Based on SwSh Recomp 0.3.3, like the -mp versions before it. From here on this version has numbers of its own: the middle
one goes up for new features and big changes, the last one for fixes.

### New
- **Two faster text speeds: Faster and Instant** (Sword 1.3.2), in the F12 menu's new **Game** tab. Faster types twice as
  fast as the game's Fast; Instant shows each message whole. They work at 30 and 60 fps, take the place of the text speed
  in the game's own Options, and start with the next message. "The game's" goes back to it.

### Fixes
- **At 60 fps, menu animations ran at double speed** (Sword 1.3.2), and so did other animations made at 30 fps. They now
  take as long as at 30 fps. The pauses between them are still shorter at 60 fps: the game counts those in frames.
- **At 60 fps, the stadium crowd flickered** (Sword 1.3.2). One frame in four showed half of one crowd picture and half of
  the next, dark and thinned out. Each picture now stays until the next one is due, as at 30 fps.
- **At 60 fps, a gym battle could stop for good after the leader's Pokemon grew** (Dynamax, Sword 1.3.2). Music and
  animations went on, but the next turn's menu never came. A Pokemon that takes very long to land when it comes out could
  have stopped a battle the same way; it now has its full time too.
- **At 60 fps, battle scenes ran at double speed** (Sword 1.3.2): attacks, Pokemon coming out, thrown Poke Balls, Dynamax.
  They now take as long as at 30 fps, with the camera and effects still moving at 60.
- **At 60 fps, messages typed and closed at double speed** (Sword 1.3.2), in and outside battles. They now take as long as
  at 30 fps.
- **At 60 fps, story scenes ran faster than at 30 fps** (Sword 1.3.2): the opening with Rose and Leon, walks, turns, camera
  moves, fades and pauses. They now take as long as at 30 fps, and everything in them still moves at 60.

### For testers and developers
- The 60 fps option no longer changes the game's table of frame lengths in 1.3.2. The game reads that table both as the
  time step and as the length of an animation frame, and only the first should be 1/60 s (`runtime/hle/swsh60.c`).
  Measured on the X menu, 30 fps / 60 fps before / 60 fps now: the cursor's pulse 667 / 333 / 650 ms, the menu sliding in
  167 / 83 / 150 ms. Walking is the same as before. 1.0.0 still works the old way: the time step's function is not
  mapped there.
- The crowd: a material's animation holds one value per 1/30 s frame and the game blends between two of them on half
  frames. Where the value rests, jumps once and rests again (a sheet of pictures), the frame number is now rounded down
  (`f_7000599650`, `runtime/hle/swsh60.c`). Turffield stadium with the crowd in view: 20 of 79 frames flashed before, 0 now,
  0 at 30 fps. Of the 27 such tracks seen there, only two are sheets; textures that slide are still blended. A sheet that
  shows a new picture on every 1/30 s frame would not be recognized; none was seen.
- The battle that stopped: a growing Pokemon's landing effect (`f_70009b77d0`) gives up after a count of updates (480), and
  its cleanup leaves one part set that its last step then waits for. Milo's Eldegoss lands at count 366 at 30 fps and at
  632 at 60, so at 60 fps the limit always came first (5 of 5 fights). The limit is now doubled at 60 fps
  (`runtime/hle/swsh60.c`).
- The same limit exists for a Pokemon that comes out (`f_70009b5580`, 280), and is now doubled too. Usual landings end at
  count 125 to 146 at 30 fps and 152 to 193 at 60, so no real battle was seen to reach it. Forced to give up while the
  Pokemon touches the ground, it stopped the battle with Milo for good.
- Battle scenes: their timelines are written in 1/60 s and the game converts them to 30 updates per second in several
  places. `runtime/hle/swsh60.c` undoes that at 60 fps: one timeline step per update, whole command lengths, and the
  pre-roll, message pause and overtime counts at half rate. Gym battle with Milo, 30 / 60 fps before / 60 fps now: a
  move's scene 2.83 / 1.42 / 2.80 s, the Dynamax 19.1 / 9.5 / 18.9 s. A wild battle with a thrown ball matches too.
- Messages: `runtime/hle/textspeed.c`. Letters per second in English, the same at 30 and 60 fps now: Slow 30, Normal 60,
  Fast 120, Faster 240. A battle message that closes by itself stays 0.57 s at 30 fps and 0.55 s at 60, whatever the text
  speed. Tried in Turffield stadium and the battle with Milo, in English. Not yet tried: other languages, multiplayer.
  The setting is `text_speed` in `larecomp.ini` (0 the game's, 1 Faster, 2 Instant).
- Story scenes: `runtime/hle/storyscenes.c`. The big scenes are one timeline in 1/60 s that moved on by 2 per update, now
  by 1. The field's events are scripts whose pauses, walks, turns, camera moves, fades and screen effects are counts of
  updates; each count now lasts as long as at 30 fps. The opening, from the logo to the title, took 126 s at 30 fps, 93 s
  at 60 before and 126 s now. In the first scene at home and the entrance to Turffield stadium, every script command
  starts and every walk and turn ends within a few hundredths of a second of 30 fps. Not seen in a scene yet: camera
  shakes, the camera's way back to the player, sitting down, blur, fog, `StartRotationToTargetObject_`.

## 0.3.3-mp6 (2026-12-26)

### Fixes
- **Walls and objects near the camera shook with DLAA or TAA in some places, such as Galar Mine.** DLAA and TAA need to
  know how the camera moved, and there the port read the camera from data left over from other drawing. Seen at both 30
  and 60 fps, and only while the camera moved.

### For testers and developers
- The log starts with the version, and says which display mode is used (mailbox, immediate or fifo).
- The camera is now taken only from constant buffers the draw's vertex shader reads (`ssao_find_projection`). Average
  error of the picture's movement in the mine, against no anti-aliasing: 0.71 px a frame before, 0.05 after. Also
  tried: Route 4, Hulbury and the Pokemon menus. Not yet tried: battles, and multiplayer with a second player.

## 0.3.3-mp5 (2026-12-25)

### Fixes
- **A crash when switching Pokemon quickly on the Pokemon and summary screens.** The game clears a Pokemon it no longer
  shows piece by piece, and the port could make it wait up to a frame for each piece. When drawing was held up, new
  Pokemon loaded faster than the old ones were cleared, until the memory was full. The game no longer waits. No mods are
  needed for this crash, and the memory added in 0.3.3-mp3 only put it off. What holds up drawing on the PC that
  reported it is not known yet: if this still happens, please send the log.

### For testers and developers
- `tests/runtime/texture_end_test.c` tests it. In the game, with the render thread slowed by 10 ms a frame, 0.3.3-mp4
  crashes on both screens within seconds and this version doesn't. Also tried: Boxes and wild battles. Not yet tried:
  long sessions, and multiplayer with a second player.

## 0.3.3-mp4 (2026-12-24)

### Fixes
- **A crash in battles when a Pokemon needs more memory than the game gives it.** Each Pokemon in a battle gets 15 MB,
  and the game crashes when they are full, as reported from a wild battle. It can now borrow from the memory the battle
  has to spare (about 27 MB in a wild battle, less in some others). Why the reported one was full is not known yet: if
  this still happens, please send the log. Sword 1.3.2 only.

### For testers and developers
- `LARECOMP_HEAP_FIX=0` turns this off too, together with 0.3.3-mp3's fix for the Pokemon screen. Tested in wild battles
  with the 15 MB cut to 5, not yet in the battles that have less to spare.

## 0.3.3-mp3 (2026-12-24)

### Fixes
- **A crash on the Pokemon screen with mods whose models or textures are bigger than the game's own.** The game gives a
  shown Pokemon 13.5 MB and crashes when they are full; it can now borrow from the memory all its screens share (39.5 MB
  to spare on the Pokemon screen, 13.4 MB in the Pokedex). Without such mods nothing changes. A big enough mod can still
  run out. Sword 1.3.2 only.

### Added
- Crash reports end with a short summary: the version, the game, the active mods, and whether one of the game's heaps
  ran out of memory shortly before (that last part: Sword 1.3.2 only).
  Nothing is written to the log after it any more, so the end of the log is always the report.

### For testers and developers
- `LARECOMP_HEAP_FIX=0` turns the fix off, and `tests/runtime/gameheap_test.c` tests it (docs/DEPURACAO.md). Tested in
  the game with one Pokemon's textures padded to 2 and 4 times their size, not yet with a real high-resolution mod.

## 0.3.3-mp2 (2026-12-23)

### Fixes
- **A crash in battles, often as a Poke Ball hits** (upstream #26 and #11: "no function at 72bbd6b3a8", or an exception
  accessing 0x18). The game frees a shared text while another thread is picking it up; the port now keeps it until the
  last user is done. Sword 1.3.2 only.

### For testers and developers
- `LARECOMP_STRING_TEST=1` acts out that crash's cause at every freed text, `LARECOMP_STRING_FIX=0` turns the fix off,
  and `tests/runtime/stringpool_test.c` tests it with real threads (docs/DEPURACAO.md).

## 0.3.3-mp1 (2026-12-23)

An unofficial version, based on 0.3.3.

### Added
- **Multiplayer between copies of this version** (test version): the game's local communication over the home network or
  the internet. Link Trades work between two copies on one PC; nothing else is tested yet.
- A **Multiplayer** page on the start screen (on / off, room name, a friend's address) and a tab in the F12 menu that
  shows who is connected. Off by default.

### Fixes
- The game no longer freezes when it tries to show one of the console's own error messages (a partner who leaves in the
  middle of a trade).
- The start screen's pages can be reached with the keyboard, and long tooltips no longer run off the window.

## 0.3.3 (2026-11-21)

### Fixes
- **Poke Jobs (and anything else timed by the game) count the time again** (#25: always "24 hours left"). The game
  takes a snapshot of the clock when a job starts and measures the time spent against a later one; the port answered
  the snapshot request with an empty one, in which no time ever passed. The clock the game uses to measure elapsed
  time also goes on across sessions and PC restarts now (a restart set it back, which a game reads as the clock turned
  back by hand).

### For testers and developers
- `LARECOMP_FIXED_TIME` gives the same game time in every run (it added the PC's uptime): scenario images and their
  checks no longer change with the time of day.

## 0.3.2 (2026-11-21)

A fix for 0.3.1: **the text is back on AMD integrated GPUs** (Radeon Vega 6 / 7 / 8, #27, #4). 0.3.1's memory limit for
integrated GPUs measured the wrong memory on AMD (the part the BIOS reserves for graphics, ~2 GB, instead of the
system memory the game's memory is shared from) and shared only 768 MB of it with the GPU, which cut off the text.
The limit now uses the memory the sharing really comes from and never goes below 2 GB.

Not fixed yet: the stripes on characters on AMD GPUs (#4, #20, #22) - 0.3.1's change didn't remove them.

## 0.3.1 (2026-11-18)

Fixes for AMD and Intel graphics, the Battle Tower and the Expansion Pass. Not yet confirmed on the players' own
AMD and Intel PCs (the reference PC has an NVIDIA card): reports are welcome.

### Fixes
- **AMD Radeon: striped characters and white eyes** (#4, #20, #22). The game computes the change of a value between
  neighbouring pixels itself in 189 shaders (characters among them), by exchanging values inside each 2x2 block of
  pixels; the exchange was translated as a generic one, which on AMD's driver read garbage on every block a triangle's
  edge cuts - most of a character's small triangles. It is now the 2x2 block exchange Vulkan has for it. On NVIDIA the
  image is unchanged.
- **Integrated Intel GPUs: crashes after a few seconds or minutes** (#21, #9: `vkEndCommandBuffer ... failed: -2`,
  `pipeline creation failed: -2`, a crash inside `igvk64.dll`). The game's 3.2 GB of memory were shared with the GPU,
  which on an integrated GPU (half the system RAM: ~4 GB with 8 GB) left too little for its textures and work. On an
  integrated GPU 1.5 GB of its memory are now left free (`LARECOMP_VK_GMEM_RESERVE_MB` changes it).
- **The Battle Tower no longer crashes** after choosing a team (#18, `2002-6905`): the console's word filter was
  asked its version through a path 0.2.0's fix didn't cover.

### Expansion Pass
- **A DLC can be brought as its folder** (#19): extract each DLC's RomFS (a `keyfile.dat`) with the tool you used for
  the game into `extracted/aoc/0100abf008969001/` (The Isle of Armor) and `extracted/aoc/0100abf008969002/` (The Crown
  Tundra); the game packs it at the next start. The DLC areas come with the 1.3.x update, which the game must be set
  up from. Anything else put there (a loose `keyfile.dat`, `.nsp` / `.nca` packages) is named in the log.

### For testers and developers
- A crash on a file system error (`2002-xxxx`) lists the last 8 files read in the log, a mod's with its size on the
  disk (#17).

## 0.3.0 (2026-11-15)

Better graphics and a real PC mouse: anti-aliasing with TAA or NVIDIA DLAA, ambient occlusion, sharper sun shadows,
the camera turned by moving the mouse, and the menus' options clicked where they are. On the reference PC (RTX 3080)
all of it holds 60 fps at 1440p and at 4K.

### Graphics
- **Anti-aliasing: TAA and NVIDIA DLAA** (Graphics → Anti-aliasing: Off / SMAA / TAA / DLAA). The scene is jittered a
  fraction of a pixel each frame and resolved against the frames before it along the camera's motion, on the game's
  HDR image before its bloom: edges, fences, windows and foliage stop stair-stepping and shimmering. DLAA is NVIDIA's
  model in TAA's place (RTX cards; NVIDIA's `nvngx_dlss.dll` comes in the zip); without an RTX card and driver DLAA
  runs as TAA. It follows the game's dynamic resolution (the scene in 80% of the image in some areas).
- **Ambient occlusion** (Graphics → Ambient occlusion: Off / Low / Medium / High): soft contact shadows under the
  characters, at the foot of walls, in windows and in the grass (Let's Go Recomp's SSAO, fitted to Sword's scene).
- **Sharper sun shadows**: the shadow map at 2x (default) or 4x (Graphics → Shadow resolution); shadows get a shape
  instead of a blur.

### Mouse
- **The camera follows the mouse**, no button held, like a PC game (Controls → Camera with the mouse: always, while
  the right button is held, or off; Mouse sensitivity sets its speed).
- **Click the menus' options**: in a menu with the game's cursor (the X menu, the bag, the party, submenus...) the
  mouse is a pointer, and a click on an option moves the game's own selection there and confirms it - done with the
  d-pad and A, as a controller would, so the game's logic is untouched. Out of menus the mouse is the camera again,
  by itself.
- Left button A (outside a menu's options: advances text), right B, middle X (the menu), the wheel up / down in lists,
  side buttons L / R (tabs, the box's pages).

### Fixes
- **Mods that replace hundreds of files no longer crash** with `2002-6063` (#17): every replaced file was kept open,
  and past Windows' 512 the next ones failed to open and were read as zeros.
- Fences recorded in the game's command lists are kept: the game waits for the GPU work it fenced (from Let's Go Recomp).
- Compute shaders are built ahead from the ones recorded on this PC: the ~230 ms hold the first time each was used is
  gone after the first session.

### For testers and developers
- `LARECOMP_LOG_FILES=1` names a mod's files too (`[fs] read (mod) <path>`); a mod file that cannot be opened is logged.
- Soft sun shadows (PCSS) are in, experimental and off (`pcss = <percent>` in larecomp.ini): not yet fitted to Sword's map.
- `tests/scenarios/xmenu*.json`, `LARECOMP_UI_CLICK` (a click in a scenario), `LARECOMP_UI_LOG` (a frame's menu panes).

## 0.2.0 (2026-11-14)

Smooth 60 fps in the open world, battles and Max Raids on the reference PC (Core i5-14600KF, RTX 3080, 2560x1440):
a Wild Area save that ran at 45 fps with a ~160 ms stall every ~2 seconds now holds 60 fps with a 17 ms 99th
percentile. Shaders are prepared on the start screen, and most of the open issues are fixed. The game code is rebuilt
by itself when this version is unzipped over 0.1.0.

### Performance
- **The log no longer stalls the game.** Every log line was written to the disk on the game thread that logged it;
  the game brings its network up and down every ~1.7 s, logging ~50 lines each time, and a slow disk, an antivirus or
  a console made each of those a stall of up to ~160 ms. Lines now go to a writer thread of their own; a crash still
  writes the last ones first.
- **Shaders are prepared on the start screen** (all but two CPU threads, below normal priority), with the share done
  and the time left above Play. Playing before it ends asks first, and the preparation then steps aside (idle
  priority, fewer threads).
- **Prepared shaders are kept** across rebuilds and updates until the shader translator itself changes (it was keyed
  by the build time: every new version prepared everything again).
- The program, pipeline and compute program tables grow instead of filling up: the render thread could spin for
  good once one was full (a freeze after a long session), and a compute program past the 256th was compiled again on
  every use.

### Crashes and freezes
- **The shader preparation no longer crashes in a loop at the same percentage** (#1, #6): a shader the NVIDIA driver's
  compiler crashes on is skipped at the next start.
- **GPU "device lost" in the starter cutscene on RTX 50 cards** (#2, #14): depth-compare lookups without a depth texture
  get a depth stand-in, and guarded forward branches in shaders become ifs (both from Let's Go Recomp, its #24).
- **The Battle Tower no longer crashes** (#7): the system's word filter (nn::ngc) is answered on the host; the game asked
  for system data the port doesn't have.
- **An incomplete game image is refused** with a clear message instead of crashing in the game (#10: a mod's romfs had
  been set up as the game's).

### Graphics
- **Invisible text on Intel UHD and other small GPUs** (#8, probably #3): when the driver refuses to import the whole
  game heap, a smaller part is imported instead of none (from Let's Go Recomp, its #49).
- The menu's font texture is made at the first frame (a driver crash on a small integrated GPU).

### Options
- **Anisotropic filtering** (the game's own, 2x to 16x) and **Show FPS** on the Graphics page.
- A **Western** controller layout: A on the bottom button and B on the right, X and Y where Nintendo has them (#15).

### For testers and developers
- Slow IPC requests, slow RomFS reads and long shader holds are logged (`[ipc] slow`, `[fs] slow romfs read`, `[hold]`).
- `tools/swsh/scenario.py --ini key=value` runs a scenario with any setting.

## 0.1.0 (2026-10-22, preview)

The first version of the port for *Pokémon Sword* / *Shield*, forked from
[Let's Go Recomp](https://github.com/raulzrrs/letsgo-recomp) 0.3.1 (its changes up to that version are in its own
changelog). Tested with *Sword* 1.3.2 and its Expansion Pass on a Core i5-14600KF with an RTX 3080 at 2560x1440;
*Shield* is not tested. The measurements behind each item are in [docs/engineering](docs/engineering/README.md) and
the cycle reports.

### Runs the game
- **Sword and Shield are accepted** by the setup (program ids), and *Sword* boots to the title, the intro and the
  overworld: the game's `setjmp` / `longjmp`, `friend:u`'s service objects, host files closed when the game closes
  them, and every shader instruction the game uses on the way (`.FMZ` multiplies, `I2I .SAT`, `SHF` modes, `HSETP2`,
  `IPA` with its own multiplier).
- **The 1.3.2 update and the Expansion Pass**: add-on content is read from `<data root>/aoc/<data id>.bin`.
- **60 fps** for the whole game, an option for 1.0.0 and 1.3.2 (`fps = 60`).

### Launcher and settings
- **Let's Go Recomp 0.6.0's start screen and F12 menu**, in Sword's colours and with a new icon: a launcher window with
  pages (Game, Graphics, Image and sound, Controls, Mods), the same graphics and image pages in game on F12. Options:
  resolution, fullscreen, 30 / 60 fps, SMAA, brightness / contrast / saturation (a new colour pass), volume, the
  controller layout (Nintendo / Xbox), the keys, and several mods at once. Let's Go's SSAO, GI, TAA, FSR 3.1 and frame
  generation read that game's own scene passes: not here.

### Graphics fixes
- The scene-change snapshot is no longer drawn upside down (NVN's mirror copy flags), and the rug at the foot of the
  stairs is no longer black (programs identified by the content of their code, hashed when they are drawn).
- Integer textures are sampled as integers; NVN barriers are honoured; depth clamp is applied.
- Draws **wait** for a shader that is still being built instead of being skipped (no missing objects).

### Performance
- **The open world went from about 33 to 60 fps** at 2560x1440: GPU copies no longer stall the render thread,
  texture readbacks land when the GPU is done with them, the game's floating-point code no longer goes through a slow
  path (flush-to-zero in hardware), static vertex and index data stays in video memory, and the render thread keeps
  only the copies that a write can actually reach.
- **Towns** went from about 65 to 100 fps without the frame cap (more submission slots; descriptor pools that grow).
- **First visits stall much less**: shaders with a computed branch are translated into code the driver compiles in
  milliseconds instead of up to a second, and at the first shader a frame has to wait for, the frame's other shaders
  are found and built in parallel (a town's first entry: 8.4 s → 1.4 s with an empty cache). Shader workers run below
  the game's threads, and the game memory the GPU reads is set up at boot instead of at the first effect that needs it.
- **Shader preparation on the first start**: every shader stage in the game's files (18,587, found in its packs and
  effect files: 97.5% of what a session draws with) is compiled in the background into its own pipeline part
  (graphics pipeline library, now on by default), so a first visit links instead of compiling. As a new install: a
  wild battle went from 50 frames over 50 ms to 9-12, a town's entry from 3.5-4 s of hitches to 0.8 s, and the first 6
  minutes of a new game from 7.75 s to about 0.6 s. About 6 minutes on 8 threads (a notice in a corner of the screen shows the progress) and 3 GB of disk;
  shaders on disk are compressed (zstd).

### Tools (for developers)
- A scenario harness with saved positions, regression checks and a supervisor (`tools/swsh/`, `tools/agent/`), a
  sampling profiler for the game and render threads (`LARECOMP_SAMPLE`), wait profiles (`LARECOMP_RT_PROF`,
  `LARECOMP_VK_WAITPROF`), and a way to measure true first-time shader compiles (`LARECOMP_DRIVER_CACHE_NONCE`).
  All in [docs/DEPURACAO.md](docs/DEPURACAO.md).
