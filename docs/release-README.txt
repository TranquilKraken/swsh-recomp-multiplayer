SwSh Recomp Multiplayer
=======================

An unofficial version of SwSh Recomp by raulzrrs, with multiplayer between copies of this version added (test version).
How to use it, and its source code: https://github.com/TranquilKraken/swsh-recomp-multiplayer
Report multiplayer problems there, not to the original project. The rest of this file is the original project's.


A native Windows port of Pokemon Sword and Pokemon Shield (Nintendo Switch) by static recompilation.
Project page, full documentation and source code: https://github.com/raulzrrs/swsh-recomp

NO GAME FILES ARE INCLUDED. You need your own legally obtained copy of Pokemon Sword or Shield, extracted (the exefs
and romfs folders).

Supported: Pokemon Sword (title id 0100ABF008968000) version 1.3.2, the most tested, with or without the Expansion
Pass. Pokemon Shield (01008DB008C2C000) 1.3.2 has only been tried briefly. Cartridge or eShop, any region; extract the
game with the 1.3.2 update applied. Packed files (.xci, .nsp, .nsz, .nca) must be extracted first.

Requirements
------------
- Windows 10 or 11, 64-bit; or, for the AppImage, Linux with glibc 2.35 or newer (Steam Deck: SteamOS 3.5 or newer)
- A CPU with AVX2, FMA and BMI2 (Intel Haswell / 2013 or newer, AMD Excavator / Zen or newer); checked at startup
- A GPU whose driver supports Vulkan 1.3; see vulkan.gpuinfo.org for yours
- RAM: about 5 GB while playing
- About 18 GB of free disk space

How to play
-----------
1. Unzip this folder anywhere you can write to (e.g. D:\Games\SwShRecomp). Not inside Program Files.
2. Open SwShRecomp.exe. It is not code-signed: if Windows says "Windows protected your PC", click "More info" and
   then "Run anyway".
3. Click "Select game folder..." and pick the folder with your extracted game (the one that holds exefs and romfs,
   or any folder above it).
4. Wait while the game files are copied and the game code is recompiled for your PC. This happens only once and
   takes a while (about 40 minutes on a 20-thread CPU, longer with fewer threads).
5. Click Play.

On the first start the game's shaders are prepared for your graphics card in the background (about 6 minutes; the
game runs slower meanwhile). After that, new places hitch much less. They are kept on disk (cache\, about 3 GB).

Steam Deck and Linux (the AppImage; not tried on a real Steam Deck yet): install it with Recomp Launcher, or make it
executable and open it in Desktop Mode. Steps 3 to 5 are the same, and recompiling can take hours on a Steam Deck: keep it
plugged in. Its files are in Recomp Launcher's folder for the game (recompdata), or in
~/.local/share/swsh-recomp-multiplayer.

Options (start screen, and F12 in the game): resolution, fullscreen, 30 / 60 fps, anti-aliasing (SMAA, TAA, NVIDIA
DLAA), ambient occlusion, shadow resolution, brightness, contrast, saturation, volume, the controller layout (Nintendo /
Xbox), the keys, the mouse, and mods (several at once). In the game, F12 > Game also has two faster text speeds, Faster
and Instant (version 1.3.2). More in larecomp.ini.

NVIDIA DLAA (RTX cards) uses NVIDIA's DLSS model, nvngx_dlss.dll, included next to SwShRecomp.exe (NVIDIA DLSS,
Copyright NVIDIA Corporation, redistributed under the NVIDIA DLSS SDK license: github.com/NVIDIA/DLSS). It needs a
current NVIDIA driver; elsewhere the DLAA choice is hidden and TAA does the job.

Included mods (start screen, Mods page; all off until you turn them on):
- Gym outfits: choose what you wear in Gym challenges, at the changing room door in Gym lobbies. Sword 1.3.2 only.
- Black menus: black menus and battle panels, and grey message boxes. It also hides the Y-Comm button in the corner of
  the screen, and the stamps and player names that pop up above it. Y-Comm still works, and its menu still shows stamps.
- Black menus, X and Y swapped: all of the above, and the button pictures show X as Y and Y as X. For an Xbox controller
  with the Western layout. Only one of the two black menus can be on.
They are made on your PC from your own game when you press Play with one on, which takes a second or two.

Everything stays in this folder: settings (larecomp.ini), saves (save-sword\ or save-shield\), the game files
(extracted\), shader caches
(cache\) and the log (lasrecomp.log). To move or back up the game, move or copy the whole folder.

Expansion Pass (optional)
-------------------------
The game's setup doesn't include the DLC: you put its files in place by hand, once. Each DLC is a single small file,
keyfile.dat. The new areas themselves are in the 1.3.2 update, so the game must be set up from 1.3.2.

1. Set up the game first, so the "extracted" folder exists. Then close the game.
2. Extract each DLC's RomFS with the tool you used for the game. You get one keyfile.dat for each DLC. Both have the
   same name, so keep them apart. .nsp and .nca files have to be extracted first.
3. Open the game's data folder:
   - Recomp Launcher, on Windows or a Steam Deck: "Open Data Folder" on the game's page
   - Windows, without it: the folder with SwShRecomp.exe (this one)
   - Steam Deck or Linux, without it: ~/.local/share/swsh-recomp-multiplayer
4. Make these folders inside "extracted" and put each keyfile.dat in its own. Type the names exactly as shown, in
   small letters:

     extracted
     |-- exefs                    (already there)
     |-- romfs.bin                (already there)
     `-- aoc                      (make this folder)
         |-- 0100abf008969001     (make this folder: The Isle of Armor)
         |   `-- keyfile.dat
         `-- 0100abf008969002     (make this folder: The Crown Tundra)
             `-- keyfile.dat

5. Start the game. To check that it worked, look in "aoc": there is now a 0100abf008969001.bin and a
   0100abf008969002.bin next to the two folders.

With only one of the DLCs, make only its folder. If the DLC already works on another computer, copy its whole "aoc"
folder into "extracted" instead. Shield uses 01008db008c2d001 and 01008db008c2d002 (not tested).

Controls
--------
Keyboard: WASD move, Space/Enter = A, Q/Backspace = B, Tab = X (menu), R = Y, Z/C = L/R, 1/3 = ZL/ZR, = and - = Plus/Minus,
arrows = D-pad, numpad 8/4/5/6 = right stick (camera), Esc = close. All keys can be changed on the start screen.
Controllers: any controller SDL recognizes (Xbox, PlayStation, Switch Pro...).
Mouse: moving it turns the camera (the window holds the mouse; F12, Esc or Alt+Tab let it go). In a menu with the
game's cursor it is a pointer: click an option to choose it. Left = A, right = B, middle = X (menu), wheel = up / down,
side buttons = L / R.

Troubleshooting
---------------
- "That's not Pokemon: Let's Go or Sword / Shield": pick the folder of your own extracted game.
- Packed game files (.xci / .nsp) must be extracted first.
- "The game code builder is missing": your antivirus may have quarantined lasgen\lasgen.exe (a PyInstaller
  program, sometimes flagged by mistake). Restore it or add this folder as an exception.
- An included mod "couldn't be made from your game files": the reason is in lasrecomp.log. If it says modbuilder is
  missing, your antivirus may have quarantined modbuilder\modbuilder.exe, in the same way.
- The game closes or doesn't start: see lasrecomp.log in this folder and report it on the project page.

Legal
-----
Fan project, not affiliated with Nintendo, The Pokemon Company, Game Freak or Creatures. MIT licensed (LICENSE.txt),
based on Let's Go Recomp (https://github.com/raulzrrs/letsgo-recomp) and LAS Recomp by Peiikai
(LICENSE-LASRecomp.txt, https://github.com/peiikai/LASRecomp).
This version is based on SwSh Recomp 0.3.3 by raulzrrs (https://github.com/raulzrrs/swsh-recomp), who did not make or
endorse it. Multiplayer and the included mods by TranquilKraken, written with Claude Code (Anthropic), using
switchbrew's documentation (https://switchbrew.org) and PKHeX's description of the save format
(https://github.com/kwsch/PKHeX).
Bundled: SDL3 (zlib), FFmpeg (LGPL 2.1, built with only the decoders the game needs; source: https://ffmpeg.org),
shaderc (Apache 2.0), libiconv (LGPL), Zig (MIT), Python (PSF
License, in lasgen and modbuilder), the DejaVu fonts (AppImage only), the Baloo 2 font (SIL OFL 1.1, Baloo2-OFL.txt), and the
GCC / MinGW-w64 runtime libraries (GPL with the runtime library exception).
