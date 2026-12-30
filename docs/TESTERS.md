PSIV Recomp: beta
==================

A native port of Phantasy Star IV for Windows, macOS, Linux and Android. The game's
68000 code is translated into C and runs directly on your machine, with
optional extras: widescreen, modern text and battle menus, battle depth and
effects, a battle camera, living water and swaying trees, a Journal, cheats,
click/tap to walk. Voices (the story scenes and the party in battle, made
with VoiceDesign) and remixed music are optional packs, separate downloads.

New, and wanting ears: Settings > Sound > Sound effects: Algol plays the
game's own effects on the chip remastered -- clean, in stereo, with room
around them. Tell us which ones sound better, and which ones worse. (Modern
sounds, the row under it, will put new sounds in place of the game's as a
library of them is built; the synthesized ones of earlier versions are gone.)

**It ships none of the game.** You supply your own ROM.


Your ROM
--------

- **Phantasy Star IV (USA)**, the Mega Drive / Genesis cartridge. The Japanese
  cartridge, *Phantasy Star: Sennenki no Owari ni*, plays too; with both, the
  USA / Japan switch under the launcher's logo picks one.
- Any of these work: a raw dump (`.bin`, `.md`, `.gen`), an `.smd` copier dump,
  or the `.zip` or `.7z` it came in.
- The app opens on a launcher. The first time, **Start game** asks for the
  file. You can also put the file into the game's folder before you start,
  and it gets picked up there.
- It's checked (SHA-256 `511f35cc11f88316...`) and kept as `rom/psiv.bin`
  next to your saves, so it's only asked for once.
- Other releases (the Brazilian one), hacks and translated ROMs are refused:
  the port is built for those two cartridges' code. (A translation can come as
  a mod instead: see Mods.)


Installing
----------

**Windows (64-bit, Windows 10 or 11)**
Unzip the folder somewhere you can write to, for example `Documents\PSIV Recomp`,
then run `psiv.exe`. The beta isn't code-signed, so SmartScreen may say
"Windows protected your PC". Click **More info**, then **Run anyway**.

**macOS (Apple Silicon: M1 or newer, macOS 11 or newer)**
Unzip it and drag **PSIV Recomp.app**, from the folder it makes, into
Applications. The beta isn't notarized
by Apple, so the first time you open it macOS says it can't check it. Click
**Done**, open System Settings > Privacy & Security, scroll down to
"PSIV Recomp was blocked" and click **Open Anyway**. (On older macOS:
right-click the app, Open, then Open.) After that it opens normally.
Intel Macs aren't supported in this beta.

**Linux, including the Steam Deck (x86-64)**
Extract the archive and run `./psiv`. It needs glibc 2.35 or newer, so Ubuntu
22.04+, Debian 12+, Fedora 36+, Arch, or an up-to-date Steam Deck.
On a Steam Deck: in Desktop Mode, extract the archive and put your ROM in the
folder. Start `psiv` once, then add it to Steam as a Non-Steam Game.

**Android (64-bit ARM, Android 7 or newer)**
Install the `.apk`; your browser or file manager will ask you to allow installs
from it. The first time you choose Start game, pick your ROM in the file
picker (the `.zip` is fine).
Phones get an on-screen pad. Handhelds with built-in controls (Odin, Retroid and
the like) start without one; touch the screen to bring it up. Settings >
Controls has its size and opacity, and **Touch buttons: arrange** lets you drag
the d-pad, A B C, Start and the menu button to where you want them.


Controls
--------

| | |
|---|---|
| Keyboard | arrows = D-pad, Z / X / C = A / B / C, Enter = Start |
| | Esc = menu, Tab (hold) = fast forward, Backspace = go back 10 seconds (hold it: choose how far), F11 = fullscreen, F12 = screenshot |
| Gamepad | D-pad or left stick; west / south / east buttons = A / B / C; Start |
| | Select / Back = menu, right shoulder (hold) = fast forward, left shoulder = go back 10 seconds |
| Mouse | click to walk there; click a person or chest to walk up and talk or open it |
| | click battle commands and targets; right click = back |
| Touch | the on-screen pad; tap like a mouse click; the ≡ button = menu |
| | two fingers tapped away from the pad = go back 10 seconds; held half a second = the rewind menu |
| Android | Back = menu |

The launcher has **Continue** and **Load game** once you have a save (your
party stands under the logo; Load
game shows every save with the party's faces, and the auto save on a page of
its own), **Start game**, **Bonus** (the Boss Arena: the story's boss
fights again with the party you had then, each on the clock; Wave Mode: five
battles in a row; the Jukebox), **Mods**, the switch between **Enhanced** (the port's
additions) and **Classic** (the original game, unchanged), **Settings** and
**Quit**. Under the logo are two switches: **USA / Japan** (the cartridge played, with
both installed) and Enhanced / Classic. Load game, Mods, Bonus, Settings and the Journal list their pages
down the left, with Back in rose under them. In the game, Settings are in the menu too (Esc, Select, Back or ≡), on seven pages: Game,
Display, Sound, Battles, Controls, Cheats, and Buttons (what each button and key does, with your
gamepad's own names for them, **and every one yours to change**: pick it, press the new key or
button -- one that already does something swaps places with it -- and Reset to defaults puts them
all back), listed down the left. Turn pages with the shoulder buttons,
Tab, a tap on a page's name, or Up from a page's first row and then Up / Down; the line at the bottom says what the
highlighted setting does. On the Display and Battles pages, Smoothing, Water, Trees, Depth, Fog,
Camera, Weather and Effects show a short preview: the setting off, beside it as you have it. The
game makes these once from your ROM, in the background, about half a minute after its first
start (they go in `previews/`, about 25 MB). Not on Android yet. **World map** (Game page; off
unless you turn it on) puts a small map in the corner while you walk Motavia, Dezolis or Rykros;
M, R3 or a tap on it opens the whole map (the game and its music run on under it), where you can
drag, zoom, read the places' names, and click a spot to have the party walk there. *Explored* shows only where you have been.
**Smoothing** (Display page) has three choices: Off, Soft (it now looks the same with a text box
or a menu up as without, and in battles) and Scale2x, which rounds off the pixels' stair-steps
without blurring, in battles too; **V-Sync** (Display page; off unless you turn it on) makes each picture wait for the
display: no tearing, and on a 60, 120 or 240 Hz screen every picture stays equally long.
**Mode: Classic** (on the Game page) switches every
addition off and gives you the original game. The Sound page has a slider
each for the volume of everything, the music, the effects and the voices;
Battle voices and Scene voices are switches of their own there (both come
with the optional voice pack: the game itself has no voices), and Music
pack plays a music pack (or files of your own) in place of the game's songs.
In the field, Start opens the game's System menu (save, message and battle
speed, buttons) in the new look.

New in 0.9: the launcher **opens** on a short montage made from your own ROM's pictures, and
**Continue** dives down the planet to the spot where you saved (Display page > Menu transitions:
Dramatic or Plain; the dive's maps are made in the background after the first start, not on
Android yet). **Wide shape: 21:9** (Display page) fills an ultrawide monitor with more of the
world, in battles too. **Text: Modern bold** (Game page) draws the game's text in a bold face,
and with either Modern the dialogue's letters roll in as the game types them.

New in 0.9.1: the menus come in **seven languages**. The flag at the top of the launcher (or L)
picks English, Español, Português (Brasil), Français, 日本語, 中文 or Русский, and switches on a
translation of the game in that language if you have one installed; a first start asks for your
language, then for your ROM. They are drafts: corrections are welcome. The launcher's logo is the
game's own, read from your ROM. **Continue** brings the planet up as a globe and falls to the spot
where you saved while the music of that place comes up (on Android too now). **Menu font: The
game's own** (Game page) draws the port's menus in the game's letters, and **Text roll-in** has a
row there. On the Battles page, **Encounter** is an experiment: other ways for the field to give
way to a random battle. The Cheats page has **Half the random battles** and **Meseta from
battles**. The opening film, an opening of its own in place of the title's narration, is a separate
download: Mods > Install mod takes its zip.

New in 0.9.2, on the Battles page: **Party cards** are blue, or each in the color behind that
member's portrait, and HP and TP are written in their meters. **Party moves** shows whoever goes up
to strike an enemy on the way there and back: Chaz leaps, Rika dashes in several images of herself,
Rune is gone in a flash and there. **Shadows: Soft** makes the solid black shadows see-through. **3D
backdrops** are places rebuilt in 3D: the Bio-Plant, Dezolis and Rykros so far. (The moves, the
shadows and the backdrops are off until you turn them on.) In the camp's Macros screen, T or the
pad's free face button opens **Macro templates**: ready-made macros for whoever is in the party, and
Fill A to H sets all eight at once; a combination is listed there once you have pulled it off
yourself. The game's own macros follow the party when the story changes it (Game page > Macros).
Names the cartridge had to cut short are in full now: Charge Cannon, not CHARGCNNON. **The opening
film** is told in 3D space, and the Cinematic opening goes on with a flight down to the town where
the story starts; if you have its zip from 0.9.1, there is nothing to download again. On the Buttons
page, Del (or the pad's Y) leaves one of the port's own actions without a button.

New in battles (Battles page): a battle **opens** on a close-up of the
enemies and the view draws back to the party; **Strike zoom**, an experiment,
cuts in close when one of the party goes up to an enemy; Zio's stage has a
new **backdrop**, a sea of fog drawn by the port, the Hydrofoil's battles
have the open sea, and the last battle's rings are a slow tunnel. Each has a switch. And the
menu (Esc) no longer stops the game in the story: its music plays on, and
nothing you press reaches the game (Game page > This menu, for the old way;
the Boss Arena and Wave Mode still stop under it).

The menu's **Journal** says where the story stands and what to do next (with a
hint if you're stuck), and keeps the story so far. The **Cheats** page (all off
unless you choose them): full HP or TP, no random battles, maximum meseta,
double or quadruple experience, enemies at 1 HP.

Mods (new in 0.8)
-----------------

A mod is a folder in `mods`, beside your saves. The launcher's **Mods** page
lists what is there (it makes the folder the first time you open it) and
switches each mod on or off; a change shows at once, and the game and your
saves are not touched. Mods work in Enhanced.

- **Install one:** **Install mod**, at the top right of the Mods page, takes
  its `.zip` or `.7z` and puts it in the section it belongs to, switched on.
  (Or unzip it into `mods` yourself, so that `mods/its name/` holds its files.)
- **Make one with sprites:** **Sprite Workshop**, a separate download with
  each release (a Windows app, and the same page for a browser on any system).
  It opens your own ROM and lets you redraw the party and the townspeople as
  they walk, the party's portraits (a still, or up to eight frames: a blink,
  the hair), the party as they stand in battle and as they go up to strike,
  the 310 story panels, 148 enemies in battle, standing and attacking, and
  the sprites their attacks are drawn with (the bolts, flames and bites). It
  also takes a picture drawn in another program (Load a picture). A mod can
  carry colours of its own, beyond the game's.
- **Make one with music or voices:** the **Music Workshop** (a file of your
  own for any of the game's songs, with its loop) and the **Voice Booth** (for
  voice actors: each line with its scene), separate downloads too.
- **Make one with a translation:** the **Translation Editor**, the same way.
  A translation needs Text: Modern. The settings, this launcher and the
  Journal stay in English for now.
- Both keep your work as you go, and **Save to the game** writes it straight
  into `mods`; a running game shows it a moment later.
- A mod holds only the pixels you changed, or your words. Please don't share
  the game's own art or script in one (a frame you moved, copied or had drafted
  for you is made of the game's pixels until you redraw it).

Not redrawn yet: Zio and the last boss's later forms.

Gamepads rumble -- and phones vibrate -- when blows land, on critical hits,
when enemies are destroyed, and at the field's big moments (doors, explosions,
breaking ice). Settings > Controls > Rumble turns it down or off. If your gamepad doesn't
rumble, `psiv.log` says whether the game found it able to.


Where things are kept
---------------------

- **macOS:** `~/Library/Application Support/PSIV Recomp` (in Finder: Go >
  Go to Folder, and paste that). Put a ROM there to skip the file picker.
- **Windows and Linux:** next to the program: `psiv.ini` (settings), `saves/`,
  `screenshots/`, `psiv.log`. If that folder can't be written to, they go to
  `%APPDATA%\PSIV Recomp` (Windows) or `~/.local/share/psiv-recomp` (Linux) instead.
- **Android:** `Android/data/com.psilok.psiv/files` on the device's storage,
  which you can reach over USB.
- **Auto save** (Settings > Game, on by default): the game also saves for you
  on the world map and in towns, never in a dungeon, into a save of its own
  (`saves/psiv-auto.srm`). Your own saves are never touched.
- Saves are the cartridge's own battery saves, made the way the game makes them.
  An emulator's `.srm` save of this game works too: put it in `saves/` as
  `psiv.srm`.


Reporting a problem
-------------------

Please send:
- `psiv.log`, and `psiv-crash.txt` if there is one (both are in the folder above);
  for crackles or gaps in the sound, the `audio:` lines in `psiv.log` say when
  your output device ran short;
- the version: the menu shows it bottom left;
- your device or PC, and what you were doing;
- your save (`saves/psiv.srm`) if the problem is somewhere in the game.


Not in this beta
----------------

- Intel Macs.
- Save states: the game's own saves only. (Rewind goes back up to two minutes, ten
  seconds a press: Backspace, the left shoulder, or "Go back 10 seconds" in the menu.
  Hold the key or the button and a menu shows how far back you can go, with a picture of each moment.)
- Algol, the chip remastered, and Proto Algol, the first Algol, are new (Settings > Sound > Music).
- Voices and remixed music: optional packs, separate downloads. The voice
  pack has the voiced story scenes and the party's voices in battle (those
  were part of the game up to 0.5; from 0.6 they come with the pack). To
  install either pack, choose Mods > Audio > Add a music or voice pack on
  the launcher and pick its `.zip` (a voice pack's `.zip` put in the game's
  folder before starting still installs itself).


Credits and legal
-----------------

Phantasy Star is a trademark of SEGA. This is an unofficial fan project and is
not affiliated with or endorsed by SEGA. You need your own copy of the game.

PSIV Recomp is Copyright (C) 2026 MotaviaWorks, free software under the GNU
General Public License v3.0 (`LICENSE.txt`), with no warranty. Its source:
https://github.com/MotaviaWorks/PSIVRecomp

Built with SDL3 (zlib), ymfm (BSD-3-Clause), floooh's z80.h (zlib),
stb_truetype (MIT / public domain), the LZMA SDK's 7z decoder (public domain)
and the Noto Sans font (SIL OFL 1.1). Their licences are in the `LICENSES` folder.
