# SwSh Recomp Multiplayer

> [!NOTE]
> **An unofficial version of [SwSh Recomp](https://github.com/raulzrrs/swsh-recomp) by raulzrrs**, with multiplayer
> between copies of the port added. The port itself is the work of raulzrrs and the projects it is built on: see
> [Credits](#credits). It is not made or endorsed by them. Report problems with this version here, not to them.

## Multiplayer (test version)

Trade with friends through Y-Comm's local communication, on the same home network or over the internet. It connects
copies of this version directly to each other. It does not connect to Nintendo's servers.

1. On the start screen, open **Multiplayer** and turn it on. Everyone enters the same **room name**.
2. On the same home network, that's all. Over the internet, one of you also enters the other's address: the
   [Tailscale](https://tailscale.com) address shown on that page, or a public one with UDP port 27770 forwarded.
3. Press **Play**. If Windows asks, allow the game on your network. **F12** > **Multiplayer** shows who is connected.
4. In the game, open Y-Comm and use local communication.

**Tested:** Link Trades and seeing each other in the Wild Area, between two copies on one PC, with *Sword*. **Not tested
yet:** two separate PCs, Tailscale, Link Battles, Max Raid Battles, *Shield*. Save in the game before you try it.

**Only play with people you trust.** The room name keeps groups apart, but it isn't a password, and what is sent between
players isn't encrypted by the game (Tailscale encrypts its own connections).

**To install with Recomp Launcher**, add this repository's link. It installs beside the original SwSh Recomp, with saves
and settings of its own. On a Steam Deck, see [Steam Deck](#steam-deck).

### What this version adds

Based on SwSh Recomp **0.3.3**, with version numbers of its own from 0.4.0 on. Everything below is new or changed here;
everything else is the original.

**For players**
- Local communication between copies of this version, over a home network or the internet. The original has no
  multiplayer.
- A **Multiplayer** page on the start screen: on / off, room name, a friend's address, and your own addresses to copy.
  Off by default.
- A **Multiplayer** tab in the F12 menu that shows who is connected.
- Three mods that come with it, on the start screen's **Mods** page, all off until you turn them on. They are made on your
  PC from your own game.
  - **Gym outfits** (Sword 1.3.2): press A at the changing room door in a Gym lobby to choose what you wear in Gym
    challenges, from any clothes you own.
  - **Black menus**: black menus and battle panels, and grey message boxes. It also hides the Y-Comm button and the stamps
    that pop up above it; Y-Comm still works.
  - **Black menus, X and Y swapped**: the same, with the X and Y button pictures swapped for an Xbox controller.
- Two faster text speeds, **Faster** and **Instant**, in the F12 menu's **Game** tab (1.3.2).
- At 60 fps, menus, battle scenes, messages and story scenes run at the right speed instead of too fast, the stadium crowd
  no longer flickers, and battles no longer stop after a gym leader's Pokémon Dynamaxes (1.3.2; in *Shield*
  only menus, messages and wild battles were tried).
- Each install gets a random player ID, and your character's name from the save is the name other copies are given. In
  the original every copy has the same identity, so two could not tell each other apart. The ID is kept in
  `larecomp.ini`: don't share that file.
- The game no longer freezes when it tries to show one of the console's connection error messages. The message goes to
  the log instead.
- A crash in battles, often as a Poké Ball hits, is fixed (1.3.2). The original has it too.
- Mods with bigger Pokémon models or textures no longer crash the Pokémon screen as soon as the game's 13.5 MB for them
  are full (1.3.2). Very big ones still can.
- Crash reports end with a summary: version, active mods, and whether the game ran out of memory.
- The start screen's page list works with the keyboard, its text fields open the on-screen keyboard with a controller,
  and long descriptions wrap instead of running off the window.

- A native **Linux** build, an AppImage made for the Steam Deck and Recomp Launcher ([Steam Deck](#steam-deck)).

**In the code**

| Part | Files |
|---|---|
| Virtual network: finds the other copies and carries the game's packets between them over UDP | `runtime/vnet.c` |
| Local wireless: hosting, finding, joining and leaving a session | `runtime/ldn_network.c`, `runtime/services/ldn.c` |
| The console's sockets and network status services | `runtime/services/bsd.c`, `runtime/services/network.c` |
| Player ID and name | `runtime/player.c`, used by `runtime/services/acc.c` and `am.c` |
| Error messages that no longer freeze the game | `runtime/hle/err.c` |
| The battle crash fix: texts shared between the game's threads | `runtime/hle/stringpool.c`, turned on in `runtime/hle/swsh60.c` |
| More memory for Pokémon models, and noticing when the game runs out | `runtime/hle/gameheap.c`, turned on in `runtime/hle/swsh60.c` |
| 60 fps at the right speed: menus, crowd, battles; story scenes; messages and the faster text speeds | `runtime/hle/swsh60.c`, `runtime/hle/storyscenes.c`, `runtime/hle/textspeed.c` |
| Included mods: making them from the player's game, and the launcher's switches | `runtime/includedmods.c`, `tools/swsh/included_mods`, `runtime/ui/launcher_lg.mm` |
| The outfit worn in Gym challenges | `runtime/hle/gymoutfit.c` |
| The crash report's summary | `runtime/dispatch.c`, `runtime/mods.c` |
| Multiplayer page and tab | `runtime/ui/multiplayer_ui.mm`, with changes to the other files in `runtime/ui` |
| Linux: the AppImage, setup without a window for Recomp Launcher, the Steam Deck's defaults | `runtime/platform/linux.c`, `runtime/main.c` (`--prepare`), `tools/make_appimage.sh`, `tools/release` |
| Settings and startup | `runtime/settings.c`, `runtime/main.c`, `runtime/services/fs.c`, `Makefile` |
| Tests, without the game: `tests/runtime/vnet_test.sh`, `tests/linux/appimage_test.sh` | `tests/runtime`, `tests/linux` |

**The release zip** is the original 0.3.3 release with `SwShRecomp.exe`, `lasrecomp.dll.a` and `README.txt` replaced,
and the `modbuilder` folder (makes the included mods) added.
[Compare the source with the original](https://github.com/raulzrrs/swsh-recomp/compare/main...TranquilKraken:swsh-recomp-multiplayer:main).

The rest of this page is the original project's, except for the Steam Deck section and the credits added for this version.

---

# SwSh Recomp

A native Windows port of **Pokémon Sword** and **Pokémon Shield** (Nintendo Switch), made by **static
recompilation**: the game's ARM64 code is translated into C and compiled for your PC, and a runtime stands in for the
Switch (system services, NVN graphics on Vulkan, audio, controllers). **It is not an emulator.** Built on
**[Let's Go Recomp](https://github.com/raulzrrs/letsgo-recomp)**, itself built on
**[LAS Recomp](https://github.com/peiikai/LASRecomp)** by Peiikai.

> [!IMPORTANT]
> **No game files are included.** You need your own legally obtained copy of *Pokémon Sword* or *Shield*, extracted
> (the `exefs` and `romfs` folders). This repository does not provide the game, its keys, or instructions on how to
> obtain them. A fan project, not affiliated with Nintendo, The Pokémon Company, Game Freak or Creatures.

> [!NOTE]
> **Work in progress.** Tested with *Sword* 1.3.2 and its Expansion Pass on one PC; *Shield* 1.3.2 has only been
> tried briefly (menus, messages, wild battles), and the game hasn't been played from start to finish on this port. Bug
> reports, fixes and test results from other PCs are very welcome ([CONTRIBUTING.md](CONTRIBUTING.md)).

<table>
<tr>
<td><img src="docs/shots/title.jpg" alt="Title screen"></td>
<td><img src="docs/shots/wild-area.jpg" alt="The Wild Area in the rain, on the bike"></td>
</tr>
<tr>
<td><img src="docs/shots/battle.jpg" alt="A wild battle"></td>
<td><img src="docs/shots/town.jpg" alt="A town's Pokémon Center"></td>
</tr>
</table>

*Rendered by this port at 2560x1440 (not Switch captures).*

## Features

- Native code; any internal resolution (2560x1440 and up, supersampled on smaller screens), any window size,
  fullscreen
- **SMAA** anti-aliasing, **16x** anisotropic filtering, **FSR 1** to render below the window size
- The game's **30 fps**, or **60 fps** for the whole game (experimental)
- Keyboard and any controller (Nintendo or Xbox button layout), keys rebindable
- Brightness, contrast and saturation; several **mods** at once (romfs, as LayeredFS: translations, textures)
- The **Expansion Pass** (The Isle of Armor, The Crown Tundra) from your own DLC data
- Every shader of the game prepared for your GPU on the first start, then kept on disk; the vertex data of static models
  kept in video memory

Measured on a Core i5-14600KF with an RTX 3080 at 2560x1440 (the reports are in
[docs/engineering](docs/engineering/README.md)): the open world and towns hold **60 fps** once their shaders are built,
with room to spare (75-100 fps when measured without the cap; the game itself runs at 30 or 60, its speed is tied to
the frame rate).

## Launcher

The start screen and the in-game settings (**F12**) are Let's Go Recomp 0.6.0's, in Sword's colours, with the options
this port has:

<table>
<tr>
<td><img src="docs/images/launcher-game.png" alt="Game page"></td>
<td><img src="docs/images/launcher-graphics.png" alt="Graphics page"></td>
<td><img src="docs/images/launcher-image.png" alt="Image and sound page"></td>
</tr>
</table>

![The F12 settings in the game](docs/images/f12-menu.png)

## Requirements

| | |
|---|---|
| OS | Windows 10 or 11, 64-bit; or Linux with glibc 2.35 or newer (SteamOS 3.5+, Ubuntu 22.04+) |
| CPU | x86-64 with AVX2, FMA and BMI2 (Intel Haswell / AMD Zen or newer) |
| GPU | Vulkan 1.3 |
| RAM | about 5 GB while playing |
| Disk | about 18 GB free (3 GB of it for the prepared shaders) |

## Supported games

- *Pokémon Sword* **1.3.2** (with the 1.3.2 update applied to the extracted files): the most tested
- the Expansion Pass DLC data (optional; set up by hand for now, see [Expansion Pass](#expansion-pass-optional))
- *Pokémon Shield* **1.3.2**: tried briefly, 60 fps included
- `.xci` / `.nsp` files must be extracted first

## How to play

1. Download `SwShRecomp-<version>-windows.zip` from [Releases](../../releases) and unzip it into a folder you can
   write to (not inside Program Files).
2. Open **`SwShRecomp.exe`** (if Windows warns, **More info** → **Run anyway**).
3. Click **Select game folder...** and pick the folder with your extracted game (`exefs` and `romfs`).
4. Wait while it copies the files and recompiles the game for your PC. This happens only once and takes a while
   (about 40 minutes on a 20-thread CPU, measured on a fresh install; longer with fewer threads).
5. Click **Play**.

Everything stays in that folder (settings in `larecomp.ini`, saves in `save-sword` / `save-shield`, shader caches, the
log `lasrecomp.log`). To
update, unzip a new release over it.

**On the first start** the game's shaders are prepared for your GPU in the background (about 6 minutes on an 8-core
CPU; the title screen runs slower meanwhile, and the game is playable). After that a first visit to a place mostly just
links what was prepared; what isn't in the game files is still compiled when first seen, which can hitch for a moment.

## Expansion Pass (optional)

The game's setup doesn't include the DLC: you put its files in place by hand, once. Each DLC is a single small file,
`keyfile.dat`. The new areas themselves are in the 1.3.2 update, so the game must be set up from 1.3.2.

1. **Set up the game first**, so the `extracted` folder exists. Then close the game.
2. **Extract each DLC's RomFS** with the tool you used for the game. You get one `keyfile.dat` for each DLC. Both have the
   same name, so keep them apart. `.nsp` and `.nca` files have to be extracted first.
3. **Open the game's data folder:**
   - Recomp Launcher, on Windows or a Steam Deck: **Open Data Folder** on the game's page
   - Windows, without it: the folder with `SwShRecomp.exe`
   - Steam Deck or Linux, without it: `~/.local/share/swsh-recomp-multiplayer`
4. **Make these folders inside `extracted`** and put each `keyfile.dat` in its own. Type the names exactly as shown, in
   small letters:

   ```
   extracted
   |-- exefs                    (already there)
   |-- romfs.bin                (already there)
   `-- aoc                      (make this folder)
       |-- 0100abf008969001     (make this folder: The Isle of Armor)
       |   `-- keyfile.dat
       `-- 0100abf008969002     (make this folder: The Crown Tundra)
           `-- keyfile.dat
   ```
5. **Start the game.** To check that it worked, look in `aoc`: there is now a `0100abf008969001.bin` and a
   `0100abf008969002.bin` next to the two folders.

With only one of the DLCs, make only its folder. If the DLC already works on another computer, copy its whole `aoc` folder
into `extracted` instead. *Shield* uses `01008db008c2d001` and `01008db008c2d002` (not tested).

## Steam Deck

> [!NOTE]
> **Not tried on a real Steam Deck, or with the real game on Linux, yet.** The setup, the recompiling and the start screen
> were tested on Linux with a stand-in for the game. Reports are very welcome.

You need the release's `SwShRecomp-<version>-linux-x86_64.AppImage` (releases up to 0.5.1 have only the Windows zip) and
your own game, extracted (`exefs` and `romfs`, with the 1.3.2 update), on the Deck or an SD card.

**With [Recomp Launcher](https://github.com/elripalda/RecompLauncher)**

1. Add this repository's link and install the game.
2. In its setup, pick the folder that holds `exefs` and `romfs`. It copies the files and recompiles the game for the Deck,
   once. **This can take hours**: keep the Deck plugged in and awake. About 18 GB must be free.
3. Press **Play**. The game opens by itself, full screen, in Desktop Mode or Game Mode. The first start prepares its
   shaders and runs slower until that is done.

An update of this port may recompile the game again, from the files it kept.

**Without it**, open the AppImage in Desktop Mode and use the start screen as on Windows. Everything is then kept in
`~/.local/share/swsh-recomp-multiplayer`.

- The buttons match the letters on the Deck (A is the bottom one). The **View and Menu** buttons together open the
  settings, where the game can also be closed.
- Start with 30 fps. It draws at the screen's size; shadows start at the game's own resolution. All of it can be changed.
- The start screen's folder and file windows may not open in Game Mode. Do that part in Desktop Mode.
- The Expansion Pass goes in by hand, after the setup: see [Expansion Pass](#expansion-pass-optional).
- Saves (`save-sword`, `save-shield`), settings and `lasrecomp.log` are in the game's `recompdata` folder in Recomp
  Launcher. If something goes wrong, open an issue with that log.

## Known issues

- During the first start's shader preparation the game runs slower, and a few shaders (those not in the game files)
  still hitch the first time they are seen
- At 60 fps the pauses between menu animations are shorter than at 30 fps. With Sword 1.0.0, 60 fps also runs menus,
  battle scenes, messages and story scenes too fast, and a battle may stop after a gym leader's Pokemon Dynamaxes (use
  30 fps there)
- The Expansion Pass has to be put in place by hand: see [Expansion Pass](#expansion-pass-optional)
- Memory use grows slowly over long sessions (being investigated)
- Only tested on an NVIDIA GPU (RTX 3080): AMD (the Steam Deck's too), Intel and integrated GPUs are not tested yet; reports
  are welcome
- Nintendo's online services are not supported; for playing with friends, see [Multiplayer](#multiplayer-test-version)

Crashes: please open an issue with `lasrecomp.log` ([CONTRIBUTING.md](CONTRIBUTING.md)). What changed in each
release: [CHANGELOG.md](CHANGELOG.md).

## Building from source

Step by step in [docs/COMPILAR-WINDOWS.md](docs/COMPILAR-WINDOWS.md), and for Linux in
[docs/STEAM-DECK.md](docs/STEAM-DECK.md) (both in Portuguese). The technical documentation is
in [docs/engineering](docs/engineering/README.md) (architecture, runtime and graphics audits, performance baseline,
known issues, the study of how other Switch recomp ports handle shaders); how each problem was solved is in
[docs/HISTORICO.md](docs/HISTORICO.md). The history of the Let's Go port this one grew from is kept in
[docs/letsgo](docs/letsgo).

## Credits

**For this version (multiplayer)**
- **[SwSh Recomp](https://github.com/raulzrrs/swsh-recomp)** by **raulzrrs**: the port this version is a copy of. Its
  full history is kept in this repository
- **[switchbrew](https://switchbrew.org)**: documentation of the console's local wireless, sockets and network services
- **[PKHeX](https://github.com/kwsch/PKHeX)** by **Kurt (kwsch)** and contributors: the save format, used to read the
  character's name
- Multiplayer by **[TranquilKraken](https://github.com/TranquilKraken)**, written with Claude Code (Anthropic)

**The original project's credits**
- **[LAS Recomp](https://github.com/peiikai/LASRecomp)** by **Peiikai**: the recompiler and runtime this port is
  built on
- **[Let's Go Recomp](https://github.com/raulzrrs/letsgo-recomp)**: the Pokémon port this one was forked from, and its
  0.6.0 launcher and F12 menu (the F12 menu by **Iván Serrano, [@Vancete](https://github.com/Vancete)**)
- Techniques studied in the other Switch recomp projects (OpenSmash, mk8-recomp, SuperMarioWonderRecomp, SkyRecomp,
  WindowSmash, HWDER, EoWRecomp): see [docs/engineering](docs/engineering/recomp-project-comparison.md)
- Libraries: SDL 3, FFmpeg (LGPL), Dear ImGui, Vulkan Memory Allocator, shaderc, SMAA, AMD FidelityFX FSR 1, the
  Baloo 2 font (OFL), Capstone, Unicorn, PyInstaller, Zig

## License

The code in this repository is under the [MIT license](LICENSE), like LAS Recomp; third-party components keep their
own licenses. It grants no rights to the game. *Pokémon*, *Pokémon Sword* and *Pokémon Shield* are trademarks of
their respective owners.
