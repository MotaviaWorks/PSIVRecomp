# PSIV Recomp

<img src="res/psiv.png" alt="The port's icon: a four-point star" width="96" align="right">

A native port of **Phantasy Star IV: The End of the Millennium** (Mega Drive /
Genesis, USA) built by static recompilation. Work in progress: see
[docs/PLAN.md](docs/PLAN.md) for the architecture and milestones and
[docs/IDEAS.md](docs/IDEAS.md) for planned enhancements.

This repository contains no game data. You need your own dump of the USA
cartridge (`GM MK-1307-00`).

**See it in motion:** [PSIV Recomp 0.7, everything new since 0.5](https://youtu.be/ZD-N4brP0k4) (a video, 4:38).

**How it's made:** built by PsiLok with Claude (Anthropic), which wrote most
of the code; the design, direction, testing, music and art are PsiLok's.
Commits made with Claude say so in a `Co-Authored-By` line.

## Setup

Requires Python 3.10+, and git with submodules.

```
git submodule update --init
python tools/prepare_rom.py "path/to/your/dump.smd"   # .smd, .bin, .md or .gen
python tools/build_disasm.py                           # rebuild + verify, writes build/disasm/ps4.lst
python tools/validate_decoder.py                       # decoder vs every instruction in the game
python tools/resolve.py                                # function map + indirect-jump targets -> analysis/
python tools/emit.py                                   # recompile to C -> build/gen/
build.bat                                              # Windows (VS Build Tools); elsewhere: cmake -S . -B build/native && cmake --build build/native
build\native-Release\psiv.exe                          # play (run from the project folder)
```

### Third-party code (fetched into `third_party/`, not committed)

| Folder | What | Source |
|---|---|---|
| `SDL3-3.4.20/` | Window, input, audio (Windows only; Linux uses the system SDL3) | `SDL3-devel-3.4.20-VC.zip` from github.com/libsdl-org/SDL releases |
| `third_party/SDL3_shadercross-3.0.0-windows-VC-x64/` | HLSL-to-DXIL compiler for the optional CRT-GDV-Mini filter (Windows only; build-time only) | Latest successful Windows MSVC x64 CI artifact from the [SDL_shadercross workflow](https://nightly.link/libsdl-org/SDL_shadercross/workflows/main/main/SDL3_shadercross-VC-x64.zip), not a tagged release |
| `ymfm/src/` | YM2612 FM chip (BSD-3) | github.com/aaronsgiles/ymfm, commit in `ymfm/COMMIT`: `src/ymfm.h`, `ymfm_fm.h/.ipp`, `ymfm_opn.h/.cpp`, `ymfm_adpcm.h/.cpp`, `ymfm_ssg.h/.cpp`, `ymfm_misc.h/.cpp` |
| `chips/` | Z80 CPU (zlib) | `chips/z80.h` from github.com/floooh/chips, commit in `chips/COMMIT` |
| `lzma/` | Reading a `.7z` (public domain) | LZMA SDK 26.06, `lzma2606.7z` from 7-zip.org/sdk.html (github.com/ip7z/7zip releases): from its `C/`, `7zArcIn.c 7zBuf.c 7zBuf2.c 7zCrc.c 7zCrcOpt.c 7zDec.c 7zStream.c Bcj2.c Bra.c Bra86.c BraIA64.c CpuArch.c Delta.c Lzma2Dec.c LzmaDec.c Ppmd7.c Ppmd7Dec.c` and every `.h`; version in `lzma/VERSION` |

For the optional CRT-GDV-Mini filter on Windows, download the latest successful
Windows MSVC x64 CI artifact from the [SDL_shadercross workflow](https://nightly.link/libsdl-org/SDL_shadercross/workflows/main/main/SDL3_shadercross-VC-x64.zip),
not a tagged release. The locally tested package was
`SDL3_shadercross-3.0.0-windows-VC-x64`. Extract it under `third_party/` so the
executable is at
`third_party/SDL3_shadercross-3.0.0-windows-VC-x64/bin/shadercross.exe`. CMake
looks for Python 3.7+ and this executable when `PSIV_CRT_GDV_MINI` is enabled;
set `-DPSIV_CRT_GDV_MINI=OFF` to disable the filter explicitly. The HLSL shader
is compiled to DXIL during the build and embedded in `psiv.exe`, so
SDL_shadercross is not needed at runtime. The filter currently uses the SDL GPU
renderer with Direct3D 12. If the build-time tools are unavailable, the filter
is omitted; if the required GPU renderer or DXIL shader support is unavailable
at runtime, the game uses its normal renderer and does not offer the filter.

The PSG is implemented in `runtime/sound.c`. Android and the portable Linux
build also need the SDL3 3.4.20 source (`SDL3-3.4.20.tar.gz`, same releases
page), kept outside the repo. The modern text's font, Noto Sans (SIL OFL 1.1),
is committed in `res/fonts/` with its licence, and its Bold for the launcher's
headings.

### Platforms and packages

| | Build | Package for testers |
|---|---|---|
| Windows | `build.bat` (static C runtime: no redistributable needed) | `python tools/package.py windows build\native-Release dist` |
| Linux | `cmake -S . -B build/linux -G Ninja && ninja -C build/linux` (system SDL3) | below |
| Linux, portable | SDL3 built static from source, then `-DPSIV_PORTABLE=ON -DPSIV_TOOLS=OFF -DCMAKE_PREFIX_PATH=<its prefix>` | `python3 tools/package.py linux <build> dist` |
| Android | `tools/build_android.sh <SDL3 source>` on Linux (SDK, NDK r30, build-tools 36, JDK 17; no Gradle) | the `.apk` it makes |
| macOS | SDL3 built static from source with `-DCMAKE_OSX_DEPLOYMENT_TARGET=11.0`, then the same for the port with `-DPSIV_PORTABLE=ON -DPSIV_TOOLS=OFF -DCMAKE_PREFIX_PATH=<its prefix>` | `python3 tools/package.py macos <build> dist` (on the Mac: sips, iconutil, codesign, ditto) |

- **The launcher:** the app opens on it -- Continue (when there is a save:
  the last one made, wherever it is in the twelve slots; the game is
  started and taken through its own title to that save unseen, about a
  quarter of a second, by `savepages_continue` in `runtime/savepages.c`:
  the game's own loading, nothing skipped), Load game (any of the saves,
  taken the same way: a panel of the slots, a page of three at a time with
  tabs for the pages, each slot with what it holds -- the party's faces
  from your ROM, the leader and their level, the world, the meseta; two of
  the game's own sounds with it, played from your ROM by its sound driver
  as the launcher's music is: `$F3` as the panel opens, `$CC` as a save is
  chosen, the fade to black waiting for it), Start game, the mode (Enhanced /
  Classic, a switch), Settings (the same seven pages as in the game), Quit --
  over a drifting field of stars: the logo on the left (the game's own,
  read from the title screen of your ROM, with the port's IV and RECOMP
  beside it as on its title screen, each pixel kept sharp; until a ROM is
  installed, and with `ui.logo = art`, PsiLok's own artwork,
  `res/launcher/logo.png`, built into the program by
  `tools/make_launcher_logo.py`; a warm backlight behind either) with the
  port's name under it, the choices on the right;
  in a window taller than it is wide the logo stands over the choices
  (`launcher()` in `runtime/main_sdl.c`). The game boots only when Start
  game is chosen. The launcher's music is Her Last Breath (the game's song
  $A4), played from your ROM by the game's own sound driver running on its
  own (`frame_song_start` / `frame_song_tick` in `runtime/frame.c`): the
  machine is reset before the game starts, so it boots as it always did.
  With your own music on and a file for song A4 in the music folder, that
  file plays instead (the driver still runs under it, as in the game). The
  pair of notes at the top right switches the music off and on -- a click
  or a tap, M, or the pad's north button -- and the choice is kept
  (`audio.launcher_music` in `psiv.ini`); off, it fades out in a quarter of
  a second; on, it starts from the top. A first run with no ROM installed
  is silent. `psiv_headless --song A4 --frames N --wav FILE` records any
  song the same way. Beside the notes, the Discord button (a click or a
  tap, or D) opens the project's Discord server in your browser
  (`DISCORD_URL` in `runtime/main_sdl.c`; the mark is drawn from
  `runtime/discord_mark.h`, made by `tools/make_discord_mark.py`. Discord
  and its logo are trademarks of Discord Inc.).
  `psiv --play` skips it (for frontends and shortcuts); the game-frame
  testing hooks (`--menu`, `--test-keys`, `--test-click`, `--test-rumble`,
  `--capture`) skip it too, unless a `--menu-script` drives the launcher.
- **First run:** the launcher opens on a screen of its own (since 0.9.1):
  the menus' language first (English, Español, Português (Brasil), Français,
  日本語, 中文, Русский; the system's own is highlighted, and the screen changes
  language as the highlight moves), then, with no ROM installed, what the ROM
  is and **Choose the ROM file** or **Later**. It shows while `ui.language` in
  `psiv.ini` is empty and no ROM is installed (`rom/psiv.bin`,
  `rom/psiv-jp.bin`), so a player who already has one never sees it. A dump
  in the home folder or `rom/` installs itself at startup (the ROM step is
  then skipped); otherwise the ROM step, or later Start game, asks for it in
  a file dialog (Android: the system picker), and cancelling returns to the
  launcher.
  `.smd`, raw, or either inside a `.zip` or `.7z` (`runtime/unzip.c`, `un7z.c`); checked by
  SHA-256 and kept as `rom/psiv.bin`. Testing hooks: `--test-pick FILE`
  answers the dialog, `--no-dialogs` sends message boxes to the log.
- **Home folder:** next to the program when writable (the zip, the tarball),
  else `SDL_GetPrefPath` (`%APPDATA%\PSIV Recomp`, `~/.local/share/psiv-recomp`);
  Android: `Android/data/com.psilok.psiv/files`; a dev build: the project root.
- **Portable Linux:** libstdc++ and SDL3 are linked in, so it needs only glibc;
  `runtime/glibc_compat.c` binds the functions newer glibcs re-versioned to
  their old versions, so it runs on glibc 2.35 (Ubuntu 22.04) while being built
  on a current distro. Check: `objdump -T psiv | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1`.
- **Android:** `libmain.so` (the port) under SDL3's activity
  (`android/java`), landscape, an on-screen pad (`runtime/touch.c`) that hides
  when a gamepad or key is used; Back opens the menu. The pad's size and
  opacity, and where each control stands, are set in Settings > Controls
  (`touch.size`, `touch.opacity`, `touch.layout`; "Touch buttons: arrange"
  shows the pad alone to be dragged about). The APK is signed with
  `~/.psiv-keys/psiv-alpha.jks` (made on first build, password beside it):
  keep that key, since Android only installs updates signed with the same one.
- **macOS (Apple Silicon, 11+):** `PSIV Recomp.app`. Its home is the pref
  path, `~/Library/Application Support/PSIV Recomp`, since a downloaded app
  runs from a read-only copy (App Translocation). The fonts sit in
  `Contents/Resources`, which is SDL's base path in a bundle. The app is
  signed ad hoc, not notarized. `runtime/coro_arm64.S` assembles for Mach-O
  too.
- `docs/TESTERS.md` is the README that goes into every package.

### Controls

| Mega Drive | Keyboard | Gamepad |
|---|---|---|
| D-pad | arrows | D-pad / left stick |
| A / B / C | Z / X / C | West / South / East |
| Start | Enter | Start |

Every one of these, and the port's own (fast forward, go back 10 seconds,
auto-advance, random battles, the world map), can be changed in Settings >
Buttons: pick the key or the gamepad button (or click it), then press the
new one -- one already doing something else swaps with it, and Move takes
four keys in turn (up, down, left, right). Esc or the pad's Back leaves it
as it was; Reset to defaults, at the top right, puts them all back. Any of
the port's own can also be left without one -- Del on the highlighted one,
or the pad's Y (Triangle) -- so that a shoulder leaned on does nothing. The
D-pad and left stick always move, the arrow keys always work the menus, and
Esc, Back and F10-F12 keep their jobs. They're saved in `psiv.ini`, under
`[keys]` and `[pad]`.

The app opens on the launcher: Continue and Load game (with a save), Start
game, Bonus, Mods, Settings, Quit, in bold capitals with an offset trail
behind them; under the logo two switches, USA / Japan (the cartridge played,
when the build has both) and Enhanced / Classic, reached with Up / Down past
Quit (or Left from the list) and flipped with Left / Right; PsiLok's
MotaviaWorks mark in the bottom right corner (arrows or the stick, Enter or C;
the launcher names no keys).
Hold Tab to fast-forward, F10 pause, F11 fullscreen, F12 screenshot
(`screenshots/`). **Esc** (or the pad's Back/Select) opens the system menu:
resume, go back 10 seconds, the journal, settings, return to menu (the
launcher again, after a Yes; the game starts over from what is chosen
there), quit. In the story the game goes on under this menu, its music
with it: nothing you press reaches it, and a voiced scene waits on its
page (Settings > Game > This menu: Pauses the game, for the old way; F10
always pauses; the Boss Arena and Wave Mode always stop under it, their
fights being timed). Settings are on
seven pages -- Game, Display, Sound, Battles, Controls, Cheats, Buttons --
listed down the left, the page's settings beside them (up to nine rows, or
ten a little closer, before a page scrolls). Up from a page's first row goes
to the list (Up / Down turn the pages there, Right or Enter goes back in;
Back, in rose under the list, is Down from the last page, or Esc anywhere);
Tab / Page Up / Page Down, the shoulder buttons, or a click or tap on a
page's name turn them anywhere; the line under the list says what the
highlighted setting does. Load game (its pages of saves, then the auto
save), Mods (its sections), Bonus (the Boss Arena, Wave Mode, the Jukebox)
and the Journal (Now, Story so far, the Hunters' Guild) are laid out the same
way: their pages down the left, Back in rose under them (a click or a tap;
Esc anywhere), the page beside; their old keys still turn the pages, and on
Mods Left / Right do. Start game's Back is under its two cards. Battery saves go to `saves/psiv.srm`;
`psiv --save FILE` plays another, an emulator's `.srm` too (BizHawk, Gens,
Kega Fusion), written back in its own layout.

**Rewind** (Backspace, the left shoulder, or "Go back 10 seconds" in the
Esc menu; Settings > Game > Rewind; PsiLok's design): the picture and the
sound fade to white, and fade back in on the game as it was about ten
seconds before -- one state kept every ten seconds, the last two minutes of
them; again while it fades back in, ten seconds more. A note in the corner
says how far it went. Held half a second, the key or the button opens
**Go back** instead: those states, newest first, each with a small picture
of the game at that moment and how long ago it was; one chosen goes back
there by the same fade, and Esc stays (the game waits under it). A state is the whole machine (the 68000 and its RAM,
the VDP, the Z80, the YM2612 and the PSG, the bus) and the game's own C
stack: the recompiled game keeps its place in the C call chain, so it runs
on a stack of its own (`runtime/coro.h`: a routine in assembly per platform,
x86-64 Windows and System V, AArch64) and comes back to the program's stack
at each frame, where its stack is copied. The battery save stays as it is.
`psiv_headless --rewind-test S:R` keeps a state at logical frame S and puts
it back at R: the game then goes on from S byte for byte as it did (RAM,
VRAM, CRAM, VSRAM, registers, and the chips' sound, sample for sample;
checked on Windows, Linux and the Odin 2).

**Journal** (the Esc menu's Journal; PsiLok's idea): where the story has got
to and what to do next, read from the game's own event flags
(`runtime/journal.h`: reads only, so the game is unchanged, Classic too).
*Now* shows the current step and, only when asked for, a hint: where to go,
who to talk to, what to use. *Story so far* recaps every step reached, the
newest first, each beside one of the game's own story panels from that part
of the story (the manga illustrations of its cutscenes: 307 of them, read
from your ROM when the page is shown -- `romart_panel`: Nemesis art, two
layers of Enigma-mapped cells, a palette each; a `panel HEX` line names a
step's in `journal.txt`). A step's panel is one the party has seen by then;
a step with no cutscene is its words alone. *Hunters' Guild*, once Aiedo has
been visited, lists the
guild's jobs: offered, under way (what to do next, and a hint), to report
back for the fee, or done. The words are the port's own, written to give
nothing away before it happens: `runtime/journal.txt`, made into
`runtime/journal_data.h` by `tools/make_journal.py`.
`tools/journal_check.py SAVE.srm ...` shows the step each save is at (saves
in story order never go back a step); `psiv_headless --journal N` prints
the journal at logical frame N.

**Rumble** (Settings > Controls > Rumble: off / light / normal / strong; `pad.rumble`):
the Mega Drive had none, so the port reads the moments from the game's
memory (`runtime/rumble.c`, reads only, so the game is unchanged): a blow
landing, felt with the target's hit reaction (heavier when it's the party's
hurt, stronger the more HP it takes when the game has worked that out yet),
a critical hit with its white flash, an enemy destroyed, a party member
falling, the final bosses' deaths, the big techniques, and the field's
doors, stone slabs, elevators, breaking ice and barriers, explosions and a
ship's engines, each shaped to the length of its sound. It plays on a
gamepad's two motors; on a phone, or a handheld whose controls can't
rumble, on the device's vibration motor, a short pulse per effect. Mode:
Classic leaves it as set (nothing on screen or in the sound changes).
`psiv_headless --rumble-log` lists the effects as they come
(`PSIV_RUMBLE_SOUNDS=1`: every sound request too); `psiv --test-rumble F`
attaches a virtual gamepad that logs what it's asked to play.

### Volume

The Sound page in the Esc menu sets how loud things are: **Volume**
(0-200%) for everything, then **Music volume**, **Effects volume** and
**Voice volume** (0-100% each, in 5% steps). Each is a slider: Left / Right
step it (held, they keep going, on a gamepad too), a click or a tap on the
bar puts it there, and the mouse can drag it. The music is the game's songs
on either chip, or your own files; the effects are the game's own (on the
chips: the channels its sound-effect tracks hold at that moment,
`runtime/sound.c`), the port's or your samples, and the battle weather; the
voices are the party's in battle and the voiced scenes. Music and effects
work in Classic too. All at 100% the sound is exactly what it was without
them (`runtime/mixbus.h`); `psiv_headless --levels M:E:V` renders with them
(percent).

### Enhancements

Settings in the Esc menu (saved to `psiv.ini`). **Mode: Classic** is the
original game, unchanged; **Enhanced** turns on the additions.

**Previews.** Smoothing, Water and Trees (Display) and Depth, Fog, Camera,
Weather and Effects (Battles) show what they do: a short clip with the
setting off beside one as chosen. The game makes them once, from the
player's own ROM, the way the Boss Arena gathers its bosses' pictures: it
runs itself windowless (`psiv --headless --preview-scene battle|field ...
--clip FILE`, the headless front end built in) one clip at a time in the
background at a low priority, and keeps them in `previews/` (13 clips,
about 25 MB; `runtime/clip.h`: RGB565, each frame against the last,
deflated). The battle is the Boss Arena's tenth party on Uzo's grass,
Motavia, fighting a random battle; the field is Uzo's coast. Not on Android
yet (only the planets' maps are made there, see Menu transitions).

**Menu transitions** (Display: Dramatic, the default, or Plain). The
launcher opens on a montage, a nod to the comics before a superhero film:
the game's own story panels and a few of its monsters, drawn from your
ROM, each blown up and out of focus somewhere on the screen and shrinking
away into the black as it comes sharp, ever quicker -- a new pick each
time, and only from the start of the story (Motavia, up to Zio). Out of
it comes the MotaviaWorks mark (PsiLok's artwork), a solid block now, in one
of three ways, the next of them each start: two Rappies peck it out of the
sand of Motavia (the desert of the game's own battles) and ride it up; it
flies in over the planet with the two aboard, stops short, and they go on
without it (once the planets' maps are made, see below); or it lands, an M
with MOTAVIA under it, a Rappy runs at it and over it goes, a W with WORKS,
and once more, the M again. "a fan project by ...
and fans" comes round the name, with "Not affiliated with or endorsed by
SEGA." in small print at the bottom; then the view goes in through the
mark, where the menu already is (10 to 11 seconds; any press cuts to the
menu in a white flash). The desert, the planet, the Rappies and every sound
are read from your ROM; the mark's shape and its lettering are made from
`res/launcher/mw-*` by `tools/make_mw_mark.py` (`runtime/mwlogo.c`). The launcher's own song plays from its first note (the one
chosen for the launcher, if its music is on). A save started -- Continue, or one picked in Load game -- dives down the
map of the planet it was made on, from the planet whole to the spot it was
made at, through clouds on the way down, the party's leader standing there
(a save made in a town, a cave or a tower: at its door on the world map),
and the game comes up out of a flash -- or, for a save made in a place,
dissolves in as its door draws nearer. Any button, click or tap cuts it short. The planets' maps are
made like the previews, only once the option is on (three clips, about
3.5 MB, in a few seconds): `--preview-scene walk --walk-world N --map-pic 0:whole`
(the walk set down on planet N, and the whole of its world map recorded in
place of the walk). The scenes: `scene_open` and `scene_start` in
`runtime/main_sdl.c` (the save's spot: `save_place`; the dive is a globe by default, `globe_draw`: the planet comes up
from under the screen as a lit ball, the spot marked on it, and opens out into the flat map as the view falls on
the spot -- `save_dive = map` in `psiv.ini` for the flat dive through clouds). The dive is shown over the game
itself: the launcher goes to black, the game goes through its title to the save unseen and unheard, and as the
save's place asks for its song the game is held and the dive plays with only the game's sound driver running, the
place's music rising from nothing and going on into the game without starting twice (`dive_watch`, `scene_play`;
`dive_music = menu` for the launcher's song over a dive shown before the game starts). Until the maps are made, and for a save made in space, a
save starts as it always did. On Android the game is a library and can't run
itself a second time, so the headless front end ships as a program of its
own among the app's libraries (`lib/arm64-v8a/libpsivmaker.so`, from
`tools/build_android.sh`) and the game starts that to make the maps.

**Experiments of 2026-12-20** (each a setting; say what you think of them).
*Encounter* (Battles: Original, the default, Shatter, Slash or Swirl; `battle_transition = rush` in `psiv.ini` for a
fifth): how the field gives way to a random battle. The game's own white bars, or the field's last picture
breaking like glass, cut apart by three slashes, winding into its middle, or streaking out from it, over white,
for 0.8 s; the game runs on under it and the battle's close-up waits for it (`enc_watch`, `enc_draw` in
`runtime/main_sdl.c`; `depth_intro_cover`). Random battles only. In the launcher: *Menu particles* (Display: Off,
Motes, Streaks, Embers; `ui.particle_angle` for their direction) are lights flying across the sky behind the menus;
*Menu highlight* (Display: Gold bar, or Glowing box) frames the highlighted choice of the main menu in a box with
its words alight, lights running round it and sparks flying off; and the main menu's words come in one after
another when it appears (`ui.menu_sequence = off` to have them all at once).

**The opening film** (a download of its own,
`PSIV-Opening-Film-0.9.2.zip`; the one of 0.9.1 does as well: Mods > Install
mod takes it, or unzip it into the home folder so `opening/` sits beside
`psiv.ini`): a
film in place of the title's narration, to PsiLok's arrangement of the
game's title theme. With it installed, Start game asks for the **Original
title** or the **Cinematic opening** (which ends in the new game's first
scene), and the launcher plays it when left alone for 30 seconds (any press
ends it). The prologue's words are read from your ROM and drawn in the
frame (a translation mod's, if it has them), and the voice pack's narrator
speaks them when Scene voices is on. It is told all in space, flown through
in 3D (PsiLok's idea): the struggle of ancient times and the seal closed on
it, the worlds, the ages going by; the Algo system's brilliant days round
Mother Brain, their end and Parma's, the lights going out and, a thousand
years on, coming back. The planets are your ROM's own world maps laid on
balls, and as the title comes the camera comes to rest exactly where the
game's title screen was taken from, its background laid out in space, with
the names of the game's makers at its foot. That takes a graphics card and
the launcher's maps, which the first start makes. Without them, or with
`enhance.film_space = off`, the pack's drawn film plays instead, with the
logo, the title cards, the townspeople and Professor Holt drawn into it from
your ROM (the pack holds none of the game's art); `mixed` has its drawn
pictures stand before the space (with the pack's `opening.over`, 0.9.2 on).
The player: `film_play` in `runtime/main_sdl.c`, the ROM's pictures
`runtime/filmart.c`, the space `runtime/filmspace.c`, the whole of it told
there `runtime/legend.c`.

**The flight to Aiedo** (PsiLok's idea): after the Cinematic opening a new
game goes on with eighteen seconds in 3D, over the star Algol, on to Motavia
with Dezolis hanging beyond it, down through the clouds and into Aiedo, in at
the door of the house where the story starts. The planets are your ROM's own
world maps laid on balls, the town its own map. No music, only what there is
to hear on the way, made by arithmetic (it follows the Effects volume). Any
button skips it; `enhance.new_game_tour = off` leaves it out, and so does
Menu transitions: Plain. `runtime/tour.c`, its sound `runtime/toursound.c`;
`tour_play` in `runtime/main_sdl.c`.

The additions:

- **Battle depth** (F9: off / subtle / strong): battles drawn as layers at
  different depths under a gently moving camera that leans in on attacks.
  Sprites on a party member (a blow landing, a glow in a caster's hand) move
  with the party, and sprites that touch move as one, so no picture comes
  apart.
- **Battle fog** (F8: off / light / heavy): drifting mist between the enemies
  and the party, tinted from each battle's background.
- **Battle weather** (off / light / heavy), by where the battle is (the port
  works out which of the game's 32 battle backgrounds it uses): rain or a
  storm in some of Motavia's grassland, beach and sea battles -- darker skies,
  lightning, the rain and the thunder heard -- snow on Dezolis, mist clouds
  drifting over Rykros, its towers and the carnivorous trees, and rocks
  floating in the Air Castle and at the Edge. Drawn at three depths under the
  battle camera: behind the enemies, between them and the party, and in front
  of everyone (`runtime/weather.c`; the sounds are synthesized like the
  port's sound effects). In a vehicle's battle it falls beyond the dashboard.
- **Battle effects** (off / subtle / full): the game's own attack and
  technique sprites light the scene in their colours, sparks and a flash
  where hits land, embers rising from fire, a lens flare at bright moments.
- **Battle camera** (Battles page, Camera: on / off; needs battle depth):
  when an enemy attacks someone, the view turns to face them, and the party
  slides along instead of overlapping (`runtime/depth.c`).
- **Battle opening** (Battles page, Opening: Close-up / Plain): a battle
  opens on a close-up of the enemies, in a flash, then the view draws back
  and the party comes up into it; about a second, and the menus wait for
  it. An entrance the game stages itself in the dark (Dark Force) is left
  as it is.
  Zio at Nurvus has an opening of its own: the close-up stays on him while
  he casts his Magic Barrier, then draws back as the party comes in.
- **Strike zoom** (Battles page: on / off; an experiment): when one of the
  party goes up to an enemy to strike it, the view cuts in close on them
  for as long as they are there, and back. Needs the modern battle menus.
- **Backdrops** (Battles page, Backdrops: New / Original): where the port
  has a backdrop of its own it is drawn in place of the game's. So far
  Zio's stage: a sea of blue fog under a black sky, welling up at his feet
  and flowing out from them, to every edge of the view (the game's own is
  320 wide with a black notch under it); and the Hydrofoil's battles: the
  open sea under a sky, with a horizon, drifting clouds and waves running
  toward the cockpit, wherever the boat is (the game shows the backdrop of
  the place it happens to be in: a desert's mountains, a beach); and the
  last battle: the game's diamond rings as a tunnel behind the boss, flowing
  slowly outward to every edge of the view and down behind the party, in the
  game's own colours as its palette turns (the game's is a flat sheet that
  ends in a dark band above the party's feet).
- **3D backdrops** (Battles page: off / on, off by default): places of the
  game rebuilt in 3D for the port, in place of the flat picture behind a
  battle: the Bio-Plant and the rooms that share its background, Dezolis (in
  the blizzard and after it) and Rykros. They are in the game's own size of
  pixel and in layers, near and far parts moving apart as the view does, and
  they take the game's fades and flashes; the plant's lamps blink as the
  game's do. The plant's floor is shiny and mirrors the enemies and whoever
  goes up to strike them. A battle in a vehicle keeps the game's picture, and
  so do the combinations Black Hole and Holocaust, which put one of their own
  there for a while. The art is the port's own, nothing in it comes from the
  ROM: `res/backdrops/`, packed into the program by `tools/make_backdrops.py`.
- **Shadows** (Battles page: original / soft): the game draws the shadows
  enemies stand in, and those of the party who go up to strike them, in solid
  black. Soft makes them see-through, with a soft edge, on whatever ground is
  behind. They are part of the enemies' own pictures, so the port tells them
  apart by their shape (`runtime/shadowfind.c`); an enemy whose black is its
  own keeps it, as Dark Force does, and one drawn without a shadow gets none.
- **Battle voices** (Sound page: on / off): the party speaks in battle -- a
  shout as they attack, a grunt when hit, a breath as they cast, a cry when
  they fall, a cheer when they win (`runtime/battlevox.c`). The voices are
  not part of the game: they come with the optional voice pack (made with
  VoiceDesign), which installs them as
  `voices/scenes/battle/<name>_<moment>_<n>.wav` in the home folder; files of
  your own in the home folder's `voices/` take their place. Without either
  the battles have no voices.
- **Scene voices** (Sound page: on / off, a switch of its own, so the battle
  voices can be off and the scenes spoken, or the other way round): voiced
  story scenes from an optional pack in
  `voices/scenes` (`runtime/scenevox.c`: each line is found by the text on
  screen, and a flashback turns the scene to sepia); the pack is not part of
  the port. A pack may bring quips (`quips.txt`: a clip, who says it, the
  words): when the pack is installed or Scene voices is switched on, one of
  the party has a word to say about it, shown under the settings while it
  sounds. **Voice pack** (Sound page) installs one: choose its `.zip` in the
  file picker (Android's too) and it is unpacked into `voices/scenes` and
  played at once; a pack's `.zip` left in the home folder installs itself at
  the start, once (`voices/scenes/pack.txt` remembers it). Only `.wav` and
  `.txt` files under the folder holding `scenes.txt` are written
  (`unzip_each` in `runtime/unzip.c`); `--test-voice-pack FILE` answers the
  picker for tests. **Takes of your own** (`tools/voice`, the voice booth: a
  page and a Windows app for voice actors) go in `voices/takes/<name>/`, each
  folder an index of the same form laid over the pack's (`scenevox_overlay`:
  a page the pack has takes the take's clip, one it has not is put in after
  the last page matched); in battle a moment a takes folder has any take for
  is its alone. A booth's `.zip` (its index under `takes/<name>/`) is added
  the same way as the pack and unpacked into its own folder; the folders are
  read again when their index changes (a running game hears a take as soon
  as the booth saves it). **Auto-advance** (V / the north button) moves a
  voiced scene on once each line is said. `psiv_headless --voices DIR` /
  `--scene-voices DIR`.
- **Living water** and **trees** (Display page: on / off each): the sea,
  rivers and pools get ripples, light, glints and foam, and the field's
  trees sway in the breeze with light flickering through their leaves, both
  drawn at full resolution over the game's own tiles (`runtime/fieldfx.c`;
  `psiv_headless --water S`).
- **Journal** (in the Esc menu): where the story stands and what to do next,
  with a hint if you're stuck; the story so far; and the Hunters' Guild jobs
  once the guild is known. **Journal notes** (Game page: on / off) put a note
  in the corner when the story moves on (`runtime/journal.c`, its text in
  `runtime/journal.txt`, made into `journal_data.h` by
  `tools/make_journal.py`; `tools/journal_check.py` checks it).
- **Cheats** (Cheats page; all off unless chosen): everyone's HP or TP kept
  full, no random battles or half as many, meseta kept at 999,999, double or
  quadruple experience and meseta from battles, enemies at 1 HP. They work on the game's RAM between frames,
  never on its code (`runtime/cheats.c`; `psiv_headless --cheat NAME`).

- **Music** (original chip / Algol / Proto Algol): *Algol* is the chip,
  remastered (`runtime/algol2.c`). The game's music driver still runs and
  still writes the YM2612 and the PSG; Algol plays those writes on the
  YM2612 again, in floating point -- each FM patch's four operators, its
  algorithm and feedback, the chip's envelope generator rate for rate, so
  every instrument the composer made sounds and moves as it does on the
  console -- without the chip's 9-bit output and the step in its DAC. The
  PSG's squares are drawn band-limited, and the drums are the game's own
  samples from your ROM, played at the driver's own rates. Then some studio
  polish: each part doubled a few cents apart and spread across the stereo
  field (the bass in the middle, with a sub under it), and a reverb.
  `psiv_headless --algol` renders with it; `PSIV_ALGOL2_DRY=1` leaves the
  polish out, and the clean chip then measures within about a decibel of the
  original on the soundtrack's songs.

  *Proto Algol* is the first Algol (`runtime/algol.c`): it decodes those
  writes into notes
  (pitch, instrument, loudness, pan) and plays them on new instruments --
  unison saw leads, brass, strings, a bass with a sub, a driven guitar,
  plucks, FM bells and keys, an organ, soft square leads -- each of the
  game's FM patches voiced by the instrument closest to its sound, with a
  synthesized drum kit in place of the drum samples (voices and effects
  sampled in the game are played cleanly from your ROM), reverb, chorus and
  a stereo delay. Parts the game doubles on several channels are merged.
  Sound effects keep the original chips, on the channels they borrow.
  The tense songs -- the title, Meet Them Head-On and the battle and boss
  themes -- get hard rock drums: a kick with a beater knock, a snare with a
  crack, deeper toms, brighter cymbals, a room and a punchy bus compressor,
  and a hi-hat on the eighths locked to the song's own backbeat. In the
  louder sections a ride takes over from the hat, with a crash on the way
  in: Meet Them Head-On's melody, the title's break, the second half of
  Defeat at a Blow, the middle of The King of Terrors (`RIDE_MAP` in
  `algol.c`, positions in driver ticks from the song's start, found with
  `python tools/algol_sections.py 8F`, which lists a song bar by bar).
  `algol.ini` in the working folder overrides the instrument of any patch
  (`PSIV_ALGOL_LOG=1` lists them) and the drums of any song (`song 8F =
  rock` or `= standard`); `psiv_headless --proto-algol` renders with it.

- **SNES instrument banks -- paused** (2026-11-06): not in `psiv.ini` for
  now; `PSIV_MUSIC_BANK=ROM` turns it on for development and
  `psiv_headless --algol-bank ROM` still renders it (`runtime/snesbank.c`,
  docs/IDEAS.md).

- **First-person dungeons -- paused** (2026-11-05): not in the menu or
  `psiv.ini` until it plays well; `PSIV_FIRST_PERSON=1` turns it on for
  development, and `psiv_headless --fpview S` still renders it. What it is:
  the dungeons seen from the
  leader's eyes, like the mazes of Phantasy Star I, built live from the
  game's own map and tiles (`runtime/fpview.c`): the walls are its solid
  cells faced with the wall fronts it draws in its 3/4 view, the floor is the
  map itself in perspective, and its palettes and animations carry over.
  Up walks forward, left / right turn that way, down turns back (each held
  key keeps its direction); menus and dialogue are drawn on top and take the
  pad as usual. A battle that starts there is fought in that view: the
  corridor behind the enemies, the party seen through the battle menus.
  People, chests and the game's other objects stand in the corridor as
  pictures turned to you, drawn from the game's own object list and art,
  near or far (the game itself only draws what is on its screen); people
  show the side of them that faces you, and a thing set into a wall (the
  Machine Center's elevator doors) is painted onto it. What the game draws
  over the party in its 3/4 view -- a pillar's shaft, an arch over a
  passage, a wall's top edge -- stands up from the floor line beneath it at
  the art's own scale: the Soldier's Temple's pillars rise at full height
  beside its walls, its arch hangs over the doorway. Doors open as in the
  game (each door changes the map, and the view follows it: the Machine
  Center's elevator slides open). Towns and the planets' surfaces keep the
  game's view. `psiv_headless --fpview S` takes shots of it
  (`PSIV_FPVIEW_ANYWHERE=1`: in towns too, for testing). Inspired by
  Gen1Recomp's 3D mode.

- **Click to walk** (Controls page: on / off): a click on the field sends the party
  there, by the shortest way the game's own collision allows
  (`runtime/walkto.c`): the d-pad is held a step at a time, as you would.
  Click a person, a chest or a door to walk up to it, face it and press C
  (talk, open, examine); click a wall, water or a mountain to get as near as
  you can; click a cave or a town's entrance to go in. It works in first
  person too (the floor or the person under the cursor). A marker shows
  where you're going; your own keys take over at once, a right click stops.
  While text is up, a click is C (next) and a right click B. In battles
  (the modern menus) a click picks what it is on -- Command / Macro / Run, a
  command, a technique, skill or item (on any page), an enemy or a member of
  the party as the target -- by walking the game's own cursor there a press
  at a time and pressing C; a right click is B (back).
  `psiv_headless --click F:X,Y[,R]` clicks frame pixel (X, Y) at logical
  frame F (R: the right button).

- **World map** (Game page: off / explored / everything; off unless chosen;
  `runtime/worldmap.c`): a map of Motavia, Dezolis and Rykros while you walk
  them. A small one sits in the corner of the picture; **M**, R3 (the right
  stick pressed in) or a click or tap on the small one opens the whole map
  over the game, which runs on under it: the music plays, a walk across the
  world goes on (the party's ring moves), and your keys and buttons are the
  map's until it is put away. A battle, a window or an event puts it away
  by itself. Beside the world's name it says whether random battles are
  on or off; E, L3 or a click on that switches them there too. Drag it, or
  steer the cross with the arrows or the d-pad: the map comes along as the
  cross nears its edge, so the cross reaches every row, the top and bottom
  of Dezolis and Rykros included. Zoom with the wheel, + / -, the shoulder
  buttons or a pinch (whole steps, so the pixels stay sharp: out as far as
  the closest step that still shows the whole world, in to about the game's
  own size), and the towns, caves and towers are named. Click a spot (or
  Enter / C where the cross points) and the party walks there over the
  game's own collision, however far: a battle on the way and they walk on
  after it; onto a place's way in (the dot over its name) and they go in; your own d-pad or
  buttons take over at once. *Explored* shows only what the party has seen,
  the rest hatched dark, and walks only over what it shows; it is kept in
  `saves/explored.bin` (one record for the install, noted even while the map
  is off, and cleared when a new game begins). Nothing of the game ships for
  it: the planets' layouts are read from your ROM, where the game keeps each
  in sixteen slabs and loads four at a time (Rykros' from RAM), the art from
  the chunk table, the tiles and the palette of the game as it runs. What
  the story changes on a planet shows once the party has been near it. On
  foot only: from a vehicle the map shows, but a click doesn't walk.
  `psiv_headless --worldmap L:PREFIX[:MODE]` saves its pictures and lists the
  places it names; `--worldmap-go L:X:Y` sends the party to a map pixel.

- **Diagonal walking** (Controls page: on / off): with two directions held
  the party walks diagonally, a cell across and a cell up or down in one
  step, and the others follow the leader's path. The game takes a diagonal
  as left or right; its steps keep a distance and a speed for each axis
  though, so the port sets both (two hooks in `FieldObj_Move`, see
  `tools/emit.py`; `runtime/walkto.c`). A diagonal step needs the cell
  across, the cell up or down and the cell between them to be plain floor
  with nobody there: no wall's corner is cut, and doors, exits, shop
  counters and people are still met straight on. Against a wall the party
  slides along it. The walk shown is the left or right one (the game has
  four). On foot only. `psiv_headless --diagonal` turns it on.

- **The title screen**: a Roman numeral IV beside the game's logo and RECOMP
  under it, so the port's title screen is not mistaken for the original's.
  They are the port's own pixel art (`res/title/`, `tools/make_title_art.py`),
  drawn over the picture in the title's own colours, and they come and go
  with the logo. Classic mode shows the title as it was.

- **Twelve save slots**: the cartridge's 8 KB hold three, and the game's
  windows list three, so the port keeps four pages of three, each a save
  file in the cartridge's own layout (`saves/psiv.srm`, then `psiv-2.srm`
  to `psiv-4.srm`: any of them still loads in an emulator). In the game's
  Save window Left and Right turn the page; in its Continue and Erase
  windows, where the slots stand side by side, Right past the third or
  Left past the first does. A line at the top says which slots are
  showing. The game's own code lists, loads and saves what is in the
  cartridge; the port only changes which page that is (five hooks, see
  `tools/emit.py`; `runtime/savepages.c`). The page last used is kept in
  `psiv.ini` (`saves.page`); at the title, a page with no save gives way
  to one that has. Classic mode keeps to the first page. Every save file --
  these, the auto save and the world map's explored record -- is written
  whole or not at all (`write_whole`): into a new file beside the old one,
  flushed onto the disk, then renamed over it. A write that cannot finish
  leaves the old save exactly as it was and is tried again a second later;
  if it still cannot be written, a note says so over the game, since the
  game's own "Saved in slot 1." only means it wrote its own memory. Where a
  folder takes no new file but the save itself can be written, it is written
  in place, as it was before.
- **Save in dungeons** (off / on): the game's own Save, on its Start menu,
  works underground too. The game refuses it there: `WinSystem_Main` tests
  `Dungeon_Teleport_Index` (`$FFED51`), then names five maps besides. That
  byte belongs to the map, not to the save -- every map load writes it
  again from the map's own header -- so a save made in a dungeon comes back
  whole, the escape teleport with it. While the Start menu is open the port
  lends the game a zero there and puts the real value back as the menu
  closes; the five maps the game names (the Academy's basement and its two
  lower floors, Anger Tower's second floor, the Inner Sanctuary) stay
  blocked, so the story's own traps stay shut. Off by default: the game
  forbids this so a worn-out party cannot be stranded with no way out.
- **Auto save** (on / off; `runtime/autosave.c`): the game saved for the
  player as they go, in a save of its own beside the others
  (`saves/psiv-auto.srm`, the cartridge's layout with its one save in the
  first slot: it loads in an emulator too) -- a thirteenth save that the
  game's own windows never list. The game's save is a copy of one block of
  its RAM (`$FFF100-$FFFAFF`) with where the party stands noted in it, so
  it is made without the game's menu: the same block, the same four words
  noted in the copy, byte for byte what the game's Save writes at that
  spot; nothing of the game's RAM is written. It is made only where the
  game itself would let you save -- the party free on the field and
  standing on a cell, no window, event, battle or vehicle, and not in a
  dungeon -- once the party has come to another map (into a town, out of
  one: after the game has placed them there) and every five minutes of
  walking the world. A note says "Auto-saved". The launcher's Continue
  takes whichever save was made last, yours or this one (`saves.last`: 13),
  and Load game has a tab for it; to load it the port puts it in the
  cartridge's place for the quarter second the game takes, then the page
  of saves comes back, so the game's Save window lists your own saves as
  ever. Off in Classic mode.

- **Mods** (the launcher's Mods page; Enhanced only): a mod is a folder in
  `mods/`, beside the saves, switched on and off there and in force at once.
  It can hold *sprites* (`.spr` files, `runtime/spritemod.h`: the party and
  the townspeople as they walk, with up to four pictures to each of the
  game's frames and four pixels to each of its own along a side; the party's
  portraits, still or moving; the enemies in battle, standing and attacking,
  and the sprites their attacks are drawn with), a *face* for the game's own
  letters (a `.psivfont` file, `runtime/hdtext.h`: a glyph for each of the
  game's codes, drawn where the game draws its own, so it shows with
  Settings > Text set to the game's own; `tools/fontface.py` draws one) and a
  *translation* (a pack, and a font if the language needs one:
  `runtime/translate.h`). The game goes on exactly as it does: the port draws
  other pictures and words where the game's would show, and nothing the game
  can read changes. A file saved anew while the game runs is read again a
  moment later. The sprite workshop (`tools/sprites`) and the translation
  editor (`tools/translate`) make them, from the player's own ROM; a file
  holds only the pixels its author changed, or the words they wrote, and a
  pixel left as the game has it is shown from the player's ROM.
  The page is in four sections, down its left -- Translations, Visuals, Audio,
  Misc -- and a mod shows in each one it has something for (a `type =` line in
  its `mod.txt` puts it in one). **Install mod**, at the top right (Up from a
  section's first row), adds one from a
file and puts it where it belongs; one that shows nothing the launcher knows
(no pack, sprites, face or sounds, no `type =`) asks which section it goes in
and writes that in its `mod.txt`. Each section's last row adds one too (an
unknown one goes in that section):
  a mod's `.zip` (its folder, as in `mods/`), a translation pack (`.txt`), a
  fan translation's patch (`.ips`, `.bps`), the music pack, the voice pack,
  a voice actor's takes or the opening film (each unpacked where it is read
  from: `music/`, `voices/scenes/`, `voices/takes/<name>/`, `opening/`). Any of those archives may be a
  `.7z` instead of a `.zip` (`runtime/un7z.c`, with the LZMA SDK's decoder:
  LZMA, LZMA2, PPMd and 7-Zip's filters, solid or not; not an encrypted one,
  and a solid block of at most 1 GiB, as it is unpacked in memory). Added
  means switched on; one translation is on at a time. Audio also holds the
  music pack's and the voices' switches (Settings > Sound's own).
- **Music pack** (on / off; it was "Your music"): audio files of your own -- a remix, say -- play
  in place of the game's songs. Put WAVs (16/24-bit or float, any rate) in
  `music/` (git-ignored), named by the song's ID: `music/8F.wav` for Meet
  Them Head-On (`PSIV_MUSIC_LOG=1` prints each song's ID and name as it
  starts: 8F battles, 95 bosses, AA Zio, A0 Dark Force, 96 vehicle battles,
  AC the title, 8C the Motavia field). Or name them in `music/music.ini`,
  which also sets the loop (the WAV's own loop markers count too; with neither,
  a file that ends while the game's song goes on starts again), where a
  file starts (by default at its first sound) and its level:

  ```
  8F = Meet Them Head-On (my remix).wav
  8F loop 19.76 212.08      ; at 212.08 s, back to 19.76 s
  8F gain -2                ; dB
  ```

  The game's sound effects keep playing on the chips; the file starts with
  its song, follows the game's fade-outs and pauses, and stops when the music
  does. Over Algol or the original chip alike. `psiv_headless --custom-music
  DIR` renders with it.

- **Sound effects** (original / algol) says what plays the game's own
  effects; **Modern sounds** (on / off) whether the port's modern sounds take
  the place of the ones that have one. (One setting until 0.6 -- modern / your
  samples / original; a psiv.ini from then keeps what it had.) *Algol* is the
  game's own effects on the chip remastered -- all of them, battle and field
  alike. Nothing is replaced: the driver plays each effect as it always did,
  note for note, and the channels it holds are played by Algol's clean FM and
  PSG instead of the chips (`algol2_render_split`, `sound.c`), whatever plays
  the music (the chip, Algol, Proto Algol or a music pack). Each voice gets a
  polish by its effect's kind (`XPOLISH` in `runtime/algol2.c`: menus small
  and close; weapons and blows in a room, with a low sine under the heavy
  ones; casts and healing the widest, in a hall; fire, wind and thunder wide,
  in the hall, with weight; doors and machines in the room): a detuned double
  spread in stereo, the PSG's noise wide, and two reverbs of the effects' own.
  Without the polish (`PSIV_ALGOL2_DRY=1`) the 65 effects that sound match the
  chip's within 0.6 dB, envelope for envelope; with it they are as loud as the
  chip's on average (-1.5 to +1.1 dB). `psiv_headless --sfx-algol` plays them
  in headless runs; `PSIV_SFX_POLISH="cents,spread,room,hall,sub"` gives every
  kind the same polish, for trying things.
  The *modern sounds* are a library of new sounds that comes with the game
  (`res/sounds` in the repo, `sounds` beside the program): `XX_1.wav` to
  `XX_4.wav` for sound ID XX, one picked at random each time, their levels in
  `sounds.ini` (`XX = gain dB, overlap, gap`), and what they are made from in
  `CREDITS.txt` -- public-domain (CC0) recordings, layered and cut to each
  original's length. It is being built: an effect it has no sound for yet is
  the game's own, so until it has some the row changes nothing.
  (The first modern set -- 32 effects synthesized at startup by
  `runtime/sfxsynth.c` -- was retired from the game on 2026-11-16: thin beside
  the chip remastered. `psiv_headless --sfx-synth` and `--sfx-dump DIR` still
  render it, and a `synth:NAME` line in your `sfx.ini` still plays one;
  `tools/sfx_census.py` counts which effects the test bot's battles ask for,
  `tools/sfx_study.py` sets an original and a replacement side by side as
  spectrograms, with their loudness.)
  With Modern sounds on, `sfx/sfx.ini` maps sound IDs to your own WAVs (a file,
  or a folder played at random) ahead of the port's; an effect neither has is
  the game's own, on the chip or on Algol. Your samples stay out
  of git. Headless: `--sfx DIR` (yours), `--sfx-library DIR` (a library).

- **Smoothing** (Display; Off / Soft / Scale2x, `video.filter` = nearest /
  linear / scale2x): Off keeps every pixel sharp, Soft blends them where the
  picture is scaled, and **Scale2x** rounds off the stair-steps without
  blurring anything: the Scale2x / Scale3x pixel-art filter
  (`runtime/scalex.c`, written from the rule's description), at twice, three
  times (Scale3x) or four times (Scale2x twice) the game's size, whichever
  the window calls for. Every frame of the game's picture goes through it.
  A battle with Depth on has no finished picture at the game's size to
  filter (its layers are put together at the display's scale, each through
  its own camera), so there each layer goes through the filter on its own
  first and the cameras read the enlarged layers (`depth_set_filter`,
  `runtime/depth.c`). The party's portraits the port draws itself (the
  battle windows, the side panels, the menus) follow the setting too
  (`ui_set_image_look`, `runtime/uikit.c`): blended for Soft, from a copy
  enlarged through the filter for Scale2x. For Soft, the graphics card does the blending for a
  frame it scales itself; a frame the port composes at two to four times the
  game's size (modern text or menus up, the field's water, a battle's depth)
  is softened to match before the port's text and menus are drawn over it
  (`runtime/smooth.c`), so the picture no longer turns sharp whenever a text
  box comes up. The port's own text, menus and panels stay crisp either way.

- **V-Sync** (Display; on by default, `video.vsync`): each picture waits for
  the display's refresh, so it never tears. Where the display refreshes a
  whole number of times for each of the game's pictures (60, 120, 180 or 240
  times a second, within 0.4 %), the game takes its pace from the display,
  and each picture stays exactly as long as the next. On any other (75, 144,
  165), and on one whose rate goes by the pictures (G-Sync, FreeSync), the
  game keeps its own time, 59.92 pictures a second. V-Sync is left off while
  fast forwarding, while the window is hidden, and on a display slower than
  the game; `psiv.log` says `v-sync: on` when it takes, and the pace it
  found. Off, a button is answered about a hundredth of a second sooner on a
  60 Hz display, and just as soon at 120 or 240 Hz. Until 0.9.3 it was off by
  default: a `psiv.ini` from then is switched on once.

- **Map motion** (Settings > Display; an experiment, Original by default):
  for a display faster than the game. The game moves the map two of its
  pixels 60 times a second; with Smooth the map glides at the display's own
  rate (120, 144, 240 a second) while the party walks (`video.between`,
  `runtime/between.c`). Nothing is guessed: the pictures in between
  are the frame's own, moved back along the way it came, with the figures
  that went another way put back in their places. Battles, menus and text
  stay as they are. V-Sync is then on by itself.

- **Widescreen** (Off / Natural / Side panels; 16:9 is 400 pixels wide, 424
  with the 4:3 TV shape): the field and battles show more to the left and
  right. The game only keeps what a 320-pixel screen needs in video memory, so the field's
  margins are drawn from the map it keeps in RAM instead (`runtime/widemap.c`:
  checked against the screen every frame, the planes' own content when they
  disagree, the edge chunks repeated past a map's edge); objects are no
  longer dropped near the old edges; battle backgrounds are mirrored outward.
  The title, intro and other screens built for 320 pixels keep their shape.
  `psiv_headless --wide-plain` shows the margins the old way, for comparison;
  `PSIV_WIDEMAP_LOG=1` logs how the screen and the map agree.
  **Wide shape: 16:10** (`video.wide_shape`) is for a Steam Deck and the other
  handhelds, tablets and laptops with such a screen: 358 pixels wide, 384 with
  the TV shape. That fills 1280x800 right to its edges, where 16:9 leaves a
  black bar above and below. (Side panels keep 16:9's width while exploring: a
  card any narrower couldn't be read.)
  **Wide shape: 21:9** is for ultrawide monitors: 532
  pixels wide, 568 with the TV shape. That reaches past the 383 pixels the
  VDP's 9-bit sprite x can address, so while a 21:9 frame is drawn the game's
  sprite builders keep pieces out to its edges and the port reads the x word
  they wrote whole (`vdp_sprite_x` in `runtime/vdp.h`); at 16:9 and below
  everything reads exactly as before.

- **Text** (Modern / Modern bold / Original): dialogue, menus and battle
  windows redrawn with a TrueType font (`enhance.text_font`, Segoe UI by
  default) at full resolution, in the game's own positions, colours and
  timing. Modern bold draws the game's text in a bold face instead (Segoe
  UI Bold on Windows, else the bundled Noto Sans Bold -- the launcher's
  headings' own; the port's menus keep the regular one). In the dialogue box
  the letters roll in as the game types them -- each comes up from under its
  line, fading in, and is in place a few frames later; the game's own typing
  speed and line breaks are untouched (Settings > Game > Text roll-in
  off for letters that are there at once). Text is
  recognised from what the game draws (its 8x8 window font and the 8x16
  dialogue font, read from the ROM), so the game itself is untouched.
  Needs `third_party/stb/stb_truetype.h` (public domain).

- **Side panels** (Widescreen: Side panels): in exploration the game keeps its
  original view and the margins show the party -- a card per member
  (portrait, level, HP / TP / EXP bars, status) and meseta with the
  inventory. At 21:9 the cards are wide (the portrait beside the bars) and
  the items fill two columns. Portraits, item names and level tables come from your ROM at
  startup; nothing from the game ships with the port.

- **Field menu** (modern / original; `runtime/fieldmenu.c`): the camp menu
  on the whole screen, in framed windows after the game's own. The main
  menu: the commands, the party with levels, HP and TP, the meseta.
  **Equipment**: the member's four slots, all seven stats with what each
  becomes while something is tried on, everything in the pack they could
  put on with its attack or defense, and a line on the item under the
  cursor and who can wear it; the party stands across the top there, so
  Left and Right choose the member (the game's list is one under the other:
  they reach it as Up and Down). **Items**: the pack with the game's pages
  of eight side by side (Left and Right turn them, as in the game), Use /
  Look / Discard, the party with HP, TP and how each is (who it would be
  used on), and a line on what the item does; the game's messages ("Monomate
  is used!") take the foot of the screen, its questions and the Telepipe's
  list of places come up in the middle. **Macros**: the eight letters
  across the top (Left and Right choose; one that is set stands out), the
  turns of the one chosen in the order they are played -- who, and what
  they do, spelled out ("Skill: Earth") where the game shows an icon; a
  turn that cannot be played as things stand is greyed -- and, while one is
  set up, who is still to be given a turn and the five commands as words
  across (the game's icons: Left and Right, as there); its lists of
  techniques, skills and items come up in the middle; T, or the face
  button the game leaves free on a pad, opens **Macro templates** (below). **Techniques** and
  **Skills**: the party across the top (Left and Right), the member's
  techniques that can be used outside battle with what each costs (their
  skills with the uses left) -- greyed when the TP or the uses are short;
  more than eight stand in two columns, the game's pages -- the party with
  HP and TP as the one to use it on, a line on what it does, and the amount
  restored beside the member's name ("+88") where the game opens a little
  window for it (items show it the same way); Ryuka's list of places comes
  up in the middle. **Status**: Status or Order, then the party across the
  top (Left and Right) and the member's three pages, turned as in the game
  by choosing again -- the profile (the portrait from your ROM, profession,
  level, age, HP and TP as bars, experience and what the next level needs,
  how they are, all seven stats and what they wear), every technique with
  its cost, every skill with its uses left; the profile of the member under
  the cursor shows before one is chosen. Order's two lists come up under
  the party's rows. **Shops and inns** (the same module: their windows are
  another of the game's groups): the meseta and the keeper's portrait on the
  left with Buy / Sell, the goods with their prices (greyed when the money
  is short) or, selling, the pack in the game's pages of eight, a panel on
  who could use the thing under the cursor and what it would do for them
  ("Attack +4", "cannot use", "wearing it"; how many are in the pack, or
  what it sells for), and the keeper's words at the foot; yes / no comes up
  in the middle. **Buying several** (GitHub issue 9): in the goods' list
  Left and Right, or the arrows on the cursor's row, set how many, up to
  what the meseta and the pack's free slots allow; the row shows "x3" and
  what they come to, and the keeper asks once ("3 x Telepipe: 390 meseta in
  all. Is that OK?"). The purchase is the game's own: as its item lands in
  the pack and its price leaves the meseta, the port puts the others after
  it the same way (the game's purchase is no more than that: the item into
  the first free slot, the price off). **Something found** (a chest): the game's windows where it
  has them, in the new frames, over the field as it is (held, not dimmed).
  **The Start button's menu** (the game's SYS window, another group): Save,
  Message speed, Battle speed and Buttons in full down the left, and beside
  them what the one under the cursor is about -- the three slots of the
  page of saves in memory, each with what it holds, read from the battery
  save itself (the party's portraits, the leader and their level, the
  world, the meseta), which of the twelve they are and Left / Right for
  the others; a speed as five steps from Fast to Slow; the six ways A, B
  and C can be laid out as a table -- with the game's own words at the foot
  ("Previous data will be erased. OK?", its yes and no beside them).
  **Talk**: the game's layout in the new frames. A window not laid out anew
  is drawn where the game has it, with the game's own words read back --
  its window font a tile a letter, a line of dialogue from the two tiles a
  letter is drawn into -- and a picture in it (a portrait) is drawn from
  the game's own tiles, a whole number of output pixels to each of its own.
  **The mouse** (and a finger; with `click_walk` on): a left click on a
  row picks it -- the game's own cursor is walked there a press at a time,
  its page turned first where the list has pages, then C -- and anywhere
  else it is C (the next message, the choice the cursor is on); a right
  click is B; the wheel moves the cursor a row. A button or a key held
  takes over from a click at once.
  The menu is still the game's: it runs its own
  windows and reads the pad, and the port draws from its memory (the stack
  of open windows, their cursors, the lists it built, the text in its
  plane), keeping the game's windows off the picture by drawing plane A
  from what the game saved from under them; the field behind is one
  picture, dimmed, taken as the menu opens and held until it closes (pieces
  of the game's windows that are in none of its records for a few frames
  would otherwise flash between the new ones). `PSIV_FIELDMENU_LOG=1` says
  whenever the menu is up and the port leaves it to the game, and why.

- **The party's larger pictures.** The game has two pictures of each of the
  party: the dialogue's 48 x 48, and a finer 80 x 80 it shows only on its
  Status page. The port reads the finer ones from your ROM too
  (`romart_profile`) and uses them wherever there is room for more than the
  small one holds (`ui_face`: from 64 output pixels across): the Status
  page (at the game's size), the battle windows, the save cards of the
  Start menu and of the launcher's Load game, and in dialogue, where the
  port sees whose portrait the game has put up (`hdtext.c`: the tiles at
  $55C matched to a member's) and draws their finer picture over it, in the
  same 48 x 48 and in the palette as it stands. Anyone else's portrait, and
  Alys's wounded one, stay the game's: it has no larger picture of them.
  Dialogue's needs Text: Modern. In battle the small and the larger picture
  dissolve into one another as the windows shrink under the command bar and
  grow again. At a size that is no whole multiple of 80 a picture is drawn
  evenly (enlarged: every pixel as wide as the others, only its edges
  shared; smaller: averaged) from a copy made once for that size and kept.
- **Battle menus** (modern / original): the battle windows replaced by menus
  drawn at full resolution -- a party bar with portraits and HP / TP meters,
  the figures in them (and each member's chosen action), the commands
  spelled out (Attack, Technique, Skill, Item, Defend) with a line on what
  each does, technique / skill / item lists with costs or uses left and a
  description of the one highlighted, a marker and name over the enemy being
  targeted. The whole party stays on screen in their places all battle long
  (the original shows only the member choosing, the one acting, or the one an
  enemy attacks): an attacker's place empties while they strike; a caster, an
  archer and the one an enemy attacks step under that enemy as in the
  original, so every attack and technique plays exactly as the game draws it,
  with whoever's place they step into standing behind them; and the game's
  messages move to the top of the screen. The cards run in the order the party
  stands. Whoever is choosing has a gold aura, an ally being targeted a cyan
  one; the commands sit in a strip under the party and the lists beside or
  above it, so no menu covers anyone. The game still runs its own menus: the
  port mirrors their state from RAM, so the controls are the original ones.
  Names come from your ROM, and those it had to cut short to fit their tiles
  are said in full (Cathode Ray Tube for C-RAY TUBE, Charge Cannon for
  CHARGCNNON, Leather Cloth for LTHR-CLOTH; `runtime/names.c`, after what the
  Japanese cartridge calls them), here, in the camp menu, in the shops and in
  the game's messages; the Original look keeps the cartridge's own. The
  descriptions are the port's own
  (`runtime/battledesc.c`). In a vehicle's battle there is no party: the
  cockpit's dashboard spans the view and stays still under the battle camera,
  its monitor's SP readout is redrawn sharp, and the menus lie across a bar at
  the dashboard's foot -- the vehicle and its SP, Attack / Weapons / Run, the
  vehicle's two special weapons with their uses left and a line on each, and
  which enemy to fire at. Needs the modern-text font.
- **Macro templates** (in the camp's Macros screen: T, its button, or the
  pad's free face button; `runtime/macros.c`): ready-made macros for whoever is in the party,
  worked out from what each one knows, their strength and TP by the ROM's own
  tables: everyone attacks, all enemies, one enemy, without TP, healing,
  raising the party, weakening the enemies, guarding. Each shows who does what
  and how many rounds it lasts before a letter is picked for it; Fill A to H
  sets all eight at once. Beside them the macros can be set by hand with every
  technique, skill and item in lists, and eight whole sets kept, shared with
  the Boss Arena and Wave Mode. The game's combinations are the player's to
  find: one is listed once it has come off in a battle (any battle, the Boss
  Arena's too), its members in the order that makes it likeliest, with how
  likely that is.
- **Macros** (follow the party / the game's way; Settings > Game): the story
  changes the party some twenty times, and the game then puts a plain Attack at
  the end of every macro. Following the party, whoever comes back takes their
  old turn in each macro again, and a ready-made one is made anew for the new
  party. What the port remembers for it, and the combinations found, are in
  `saves/psiv-macros.txt`; the save itself stays the game's own.
- **Party cards** (blue / portrait): the party bar's cards. Portrait gives
  each the color behind that member's portrait, which fades into it without
  its frame. The color is found in the picture, so a mod's portraits have
  theirs; one with no plain color behind it keeps the blue card.
- **Party moves** (off / on, off by default): one of the party who goes up to
  an enemy to strike is seen going there, leaning into the blow and coming
  back, where the game shows them at their place and then at the enemy. Most
  leap there and hop home; Rika dashes, in several images of herself; Rune is
  gone from one place in a flash of light and there in the other. Everyone
  standing breathes. The pictures are the game's own, put in motion; a mod's
  sprites of the standing party keep their colors. All of it is drawn inside
  the time the game takes anyway: no turn is a frame longer, and the game's
  memory is the same with it on or off. Needs the modern battle menus.

Planned (see `docs/IDEAS.md`): the rest of the sound set synthesized (rarer
techniques and enemy attacks, the field: doors, chests, stairs).

### Performance

The game itself needs very little. What costs time is the port's own picture
(battle depth, weather, the modern menus and text, the field's water): it is
drawn a pixel at a time at about the display's scale, up to four times the
game's size.

- **Several cores**: those passes run on up to eight threads (`runtime/par.h`,
  `par_sdl.c`); the game stays on one. `PSIV_THREADS=N` in the environment
  sets the number (1: none).
- **Only what changes**: the water, the trees, the menus and the film's words
  are drawn, and sent to the graphics card, only where they changed.
- **An even pace**: each picture is shown the same time after its frame
  began, whether it was quick to draw or not, and the buttons are read after
  that, just before the game asks for them. A frame that took too long is
  made up for at once.
- **A machine that is too slow even so** shows fewer pictures (up to three in
  a row are left out), and the game and its music keep their speed.
- **Picture detail** (`video.detail` in `psiv.ini`: `auto` / `full`): with
  `auto`, a machine that cannot draw that picture in a frame's 16.7 ms gets
  it at three or two times the game's size instead (the graphics card scales
  it up), so the game never slows down for it; it goes back up after ten
  seconds with room to spare. The log says when it changes.
- **Where the time goes**: start the app with `PSIV_PERF=1` in the
  environment and `psiv.log` gets a line about once a second: the average
  and the longest frame, how many ran over, and each part's share (the game,
  its lines, the sound, the port's picture, the upload, the window). Worth
  attaching to a report of slowness.
- **The music pack's files** are read on a thread of their own the first time
  each song plays (four stay in memory): the game keeps running, and the
  song comes in when its file is ready, a few hundredths of a second later
  for a 16-bit WAV. Read on the game's thread, a four-minute file stopped
  the game for most of a second, well past the 50 ms of sound kept queued.
- Linux: controllers are found through hidraw, not libusb (whose device scan
  could stop the game for half a second when a USB device came or went).

### Headless runs

`psiv_headless` runs without a window, as fast as possible, with scripted
input and PNG screenshots, e.g. start a new game and capture frame 1500:

```
build\native-Release\psiv_headless.exe --frames 1600 --press 250:S:4 --press 420:S:4 --press 560:C:4 --shot 1500:shot.png
```

`psiv_headless_trace` is the same with block tracing and return-address checks.

### Checking against BizHawk

The port is verified frame by frame against BizHawk (Genesis Plus GX core).
`tools/bizhawk/record.lua` logs, at every frame where the game waits for
vertical blank, the pad state, lag, stack pointer and SHA-256s of RAM, VRAM,
CRAM and VSRAM, plus the VDP beam-counter values the game read (its battle
random numbers mix them in, and they depend on cycle timing);
`psiv_headless --replay` plays the same input with the same counter values and
stops at the first difference.

```
python tools/bizhawk/check.py                  # record the scripted new-game run, then replay it
python tools/bizhawk/check.py --movie tools/movies/save_academy.movie   # an input movie (see below)
python tools/bizhawk/check.py --dump-at 858    # also dump both sides at that frame and diff the bytes
python tools/bizhawk/check.py --play           # play it yourself; close EmuHawk and the port replays it
```

`--play` opens EmuHawk with `tools/bizhawk/record_play.lua`, which restarts
the game from power-on (the port can only replay from reset) and records
every frame at normal speed. Continue works: the battery save BizHawk starts
with is kept next to the trace (`.start.sram`) and given to the port, and the
save it ends with is compared byte for byte. Keep the Lua Console window open
while you play; closing it stops the recording. A recorded session can be
replayed again with `check.py --trace FILE`, or turned into an input movie:
`python tools/movies/trace2movie.py FILE tools/movies/NAME.movie`.

Automated runs start from an empty or given save and put BizHawk's own save
file back before they exit. EmuHawk's location defaults to
`H:\Emulation\08 - Tools\BizHawk\EmuHawk.exe` (override with the
`PSIV_BIZHAWK` environment variable).

### Input movies

Scenarios are input movies by logical frame (`tools/movies/*.movie`), played
identically by the port and BizHawk: `L KEYS [N]` or `+D KEYS [N]`, KEYS from
`UDLRABCS` or `-`. A movie that starts from a battery save says
`# from-save: NAME`; the save is made by playing `NAME.movie` and cached in
`build/saves/`. `tools/movies/try.py BASE.movie "MOVES" --shots F,F` branches
new moves off a movie and takes screenshots, for authoring.

- `opening.movie`: power-on through the intro to free movement (6,830 frames)
- `save_academy.movie`: the opening, then save in slot 1 (7,091 frames)
- `academy.movie`: Continue from that save; Chaz is free in the Academy at 700
- `session1.movie`: a recorded 7-minute session with 7 battles (24,604
  frames); `battle1.movie` is its first 4,900 frames, up to the first battle.
  Both start from the save that session began with (`tools/movies/saves/battle1-start.srm`,
  kept locally, not in git)

`check.py --movie M --sram FILE` starts both sides from a battery save of
your own, in any layout the port reads.

### The test bot: battles and saves from anywhere in the game

`psiv_headless --bot SEED:WALK:N[:V]` plays by itself (`runtime/testbot.c`).
It Continues from the battery save, walks the world map back and forth
(`WALK` is `LR`, `UD`, `RL` or `DU`) until a random battle starts, and fights
N battles to the end through the game's own menus, which it reads from RAM.
Each battle has a plan: attacks, techniques, skills, items, a macro, running,
a mix, with a random usable entry and target each time. Then it saves in
slot 1. `V` boards a vehicle first (1 Land Rover, 2 Ice Digger, 3 Hydrofoil,
used as items from the field menu) for vehicle battles. `--bot-movie FILE`
keeps its input as a movie. `tools/bizhawk/bot.lua` is the same bot for
BizHawk (`check.py --bot 8:LR:7 --sram SAVE`): there the reference fights its
own battles, and the port replays them frame by frame.

`tools/battle_test.py FOLDER` runs it from every save in a folder:

- finds a walk that meets a battle without entering a town;
- lets the bot play, then replays its input with the port's additions on (two
  sets): the game must end in the same state, checked by its RAM (less the
  sound driver, the stack and the sprite table) and by the battery save it
  writes;
- screenshots every battle with the additions on;
- checks the save the bot wrote: its checksum, and that Continue brings it
  back;
- with `--bizhawk`, BizHawk plays too, one save at a time (EmuHawk starts
  minimized, and waits while yours is open), and its screenshots of the
  gravity techniques' raster effect are held against the port's.

Results go to `build/bot/` (`results.json`, `bizhawk.json`, the bot's logs and
the screenshots). `tools/battle_probe.py FOLDER` takes
a folder of saves (from anywhere in the game: keep collected saves out of
git, `imported saves/` is ignored), Continues each, walks until a random
battle and screenshots the battle menus: the commands, the technique and
skill lists, and a round of attacks. Its movies replay in `check.py`
(`--list` shows each save's world, place and party).

### Checking the sound

```
python tools/soundcheck.py --render --bizhawk   # every song: all 68000 sound writes vs BizHawk, tick by tick
python tools/soundcheck.py                      # chip state vs the VGM rips in vgm/ (rips have artifacts)
build\native-Release\psiv_headless.exe --frames 1500 --music 8F:30 --wav song.wav   # jukebox: render one song
```

`--music ID:F` plays any sound ID (`MusicID_*` in `ps4.constants.asm`) the
way the game requests it; `--ymlog` logs every chip write with the source CPU
and the sound-driver tick.

**The mix and the output.** The chips, the port's sound effects and your
music are summed in float; `runtime/mixbus.c` makes the 16-bit samples. With
only the game's own sound (Classic, and every reference check) that is the
same conversion as ever, bit for bit. With the port's sound in the mix, a
look-ahead peak limiter (1.2 ms, ceiling -0.8 dBFS, 80 ms release) turns the
whole mix down for a moment on a loud hit over loud music, instead of the
per-sample soft clipping it replaced (heard as distortion); `psiv_headless`
prints how much it worked. The app keeps ~50 ms queued for the output device
(twice its buffer and a frame) and holds it there by nudging the playback
speed (at most 0.5%, typically a few hundredths of a percent: the PC's timer
and the device's clock drift apart). On Windows the device is opened in its
own format and SDL resamples the game's 53267 Hz to it: asked for that rate,
Windows resamples itself, and every few minutes the device then takes less
than real time for most of a minute, the queue fills and frames of sound are
thrown away (heard as hitches); `PSIV_AUDIO_DEVICE=game` opens it at the
game's rate as before, `=own` in its own format on the other systems.
`psiv.log` gets an `audio:` line for any 30 s with a gap (underrun) or a
dropped frame, and a second for the two sides (the sound the game made and
the device took, how far apart the game's pushes and the device's calls
came); `PSIV_AUDIO_LOG=1` logs every 5 s, `=2` each refill and late push
too; `psiv --test-ff F:N` holds fast forward.

`prepare_rom.py` accepts raw and interleaved SMD dumps and refuses anything
that isn't the USA ROM (SHA1 `bc7ff6d6a8408f38562bc610f24645cad6c42629`).
`build_disasm.py` reassembles the disassembly with the bundled assembler on
Windows (`asl` on Linux) and fails unless the result is byte-identical.

## Layout

| Path | What |
|---|---|
| `disasm/ps4disasm` | Phantasy Star IV disassembly (submodule, [squidfeatures/ps4disasm](https://github.com/squidfeatures/ps4disasm), originally by lory90) |
| `tools/` | ROM prep, rebuild, listing parser, 68000 decoder, program model, resolver, C generator |
| `tools/sprites/` | For artists: the sprite workshop, a page for a browser (`index.html`) and a Windows app around it (`app/`). It reads the walking frames, the party's portraits and the enemies out of your ROM, shows the game's and yours side by side, and exports a mod that holds only what you changed; see its `README.md` |
| `tools/translate/` | For translators: an editor that opens in a browser (`index.html`) and its command-line twin, and a Windows app around it (`app/`), which read the game's text out of your ROM and write a pack of your translation alone to share; a pack in a mod's folder shows in the game (Text: Modern); see its `README.md` |
| `runtime/` | CPU (`m68k.*`), bus, VDP + renderer (`vdp.*`), frame loop, SDL3 and headless front ends; touch controls, rumble, zip reader, glibc compatibility |
| `third_party/` | SDL3 for Windows builds, ymfm, z80.h, stb, the LZMA SDK's 7z decoder (fetched, never committed) |
| `res/` | The app's icon: an original four-point star in the game's window colours, drawn by `tools/make_icon.py` (which also writes `runtime/icon.h` and Android's launcher icons); `fonts/`: Noto Sans and Noto Sans Bold (OFL); no game art |
| `android/` | Android manifest, resources and activity (`tools/build_android.sh`) |
| `analysis/` | Generated analysis: `functions.json` (every function entry and why), `indirect_targets.{json,md}` (addresses and labels only) |
| `docs/` | Plan, ideas, and the testers' README (`TESTERS.md`) |
| `rom/`, `build/`, `dist/` | Your ROM, build output and packages (never committed) |
| `mods/` | Your mods, a folder each, switched on and off on the launcher's Mods page (never committed). `tools/spritemod_proof.py` writes placeholder sprites for testing |
| `vgm/`, `mp3/` | Your soundtrack references for the sound milestone (never committed) |

The disassembly is for informational and educational use; commercial use is
prohibited by its author.

## License

PSIV Recomp is Copyright (C) 2026 MotaviaWorks and is free software under the
[GNU General Public License v3.0](LICENSE). It contains none of the game:
Phantasy Star is a trademark of SEGA, this is an unofficial fan project not
affiliated with or endorsed by SEGA, and players supply their own ROM.

The libraries it builds with keep their own licences (copies ship in each
package's `LICENSES` folder): SDL3 (zlib), ymfm (BSD-3-Clause), floooh's
`z80.h` (zlib), stb_truetype (MIT / public domain) and Noto Sans (SIL OFL 1.1).
The optional CRT-GDV-Mini shader in `res/crt_gdv_mini.hlsl` retains the
upstream guest(r) copyright notice, DariusG credit and GPL-2.0-or-later terms.
