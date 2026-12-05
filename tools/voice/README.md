# PSIV Recomp: the voice booth

A tool for voice actors: it shows each character's lines as the game shows them, records a take for each (or takes
a file recorded elsewhere), and packs the takes up, ready to send in for the voice pack. The game plays the takes
too, over the voice pack's placeholder lines.

- **The booth** (`index.html`): a page you open in your browser. Nothing to install.
- **The Windows app** (`app/`): the same page in a window of its own, which remembers your ROM, allows the
  microphone without asking, and saves your takes straight into the game.

**Where this stands:** the voice pack's lines are placeholders made with VoiceDesign, until real actors take
the parts. The booth exports what the pack's index needs (PSIV Recomp 0.8.0-beta and later play it), and the
assembled pack stays outside the repository, as the voice pack always has (it is SEGA's script, spoken).

## The booth

1. Download `index.html` (or the whole repository) and open it in a browser. It needs no internet.
2. Press **Open my ROM** and pick your own Phantasy Star IV (USA) ROM: the same file PSIV Recomp plays
   (`.bin`, `.md`, `.gen` or `.smd`). It is read in your browser and goes nowhere; none of the game is in the page.
3. Write your name at the top, as you want to be credited. Pick a role at the left, a line in the middle.
4. Press **Record** (or Space), read the box, press it again. The take is kept; the newest one is the one that
   goes out, and **Use this one** picks another. Or **choose a file** recorded elsewhere, or drop one on the
   page (`.wav`, `.mp3`, `.ogg`, `.flac`, `.m4a`).
5. **Export my takes**: a `.zip`. Send that in. The same `.zip` plays in your own game (below).

Things worth knowing:

- **A take covers a speaker's run of boxes.** The game shows a line in boxes, one after another; one take covers all
  of a speaker's boxes until another speaker comes up or the scene does something. Read them through. The other
  speakers' boxes are shown smaller, so you know what came before and what comes after.
- **The faces are the game's own.** Beside each role, above each speaker's boxes and over the booth, the booth
  draws the portrait the game puts up for them, read from your ROM as it runs (the 39 the game has; the roles it
  draws no face for -- the narrator, the townspeople, Seed, Le Roof, Daughter and the tower guardians -- get their
  initial instead). None of that art is in the page.
- **The picture the scene puts up.** Where the game draws one of its story panels over a scene, the booth shows it
  too, at the box it comes up over, read from your own ROM as the faces are. Three hundred of them, so most of the
  story's big moments have one. (An actor in the Discord asked for the scene's own context: this and the music below.)
- **The music.** Under the name of the line is the song that plays there: the one the scene itself puts on (the
  game's scripts change the music mid-scene in 135 places), or else what is heard where the line is spoken, which
  comes from the game's own field maps. A line's place is often several places at once -- a town, its shops, the
  cave beside it -- so the others are offered beside it, to play instead. And because the game starts most of its
  story music from the scene's own events rather than from the words it shows, a line often says nothing about
  what plays under it: then **any song of the game's** can be picked and played under it. **In the Windows app, Hear it plays it out of your own ROM**: PSIV
  Recomp can play a song with no game around it (`psiv --headless --song`), so the booth has it render the song the
  scene wants, keeps it, and plays it. Nothing of the game's is shipped; it is made from your cartridge on your own
  machine, the way the booth reads the script and the pictures. (It finds PSIV Recomp beside itself, or
  in a folder above it; else it asks where it is, once.) In a browser, press **Your music files…** and pick your own audio files, named as the game's
  music folder names them (`8F.wav` and the like, or a `music.ini` saying which file is which song) — or render them
  yourself: `psiv --headless --rom YOUR.bin --song 8F --frames 2700 --wav 8F.wav` (add `--algol` for the port's own
  clean instruments). Either way the music stops the moment you press Record, so it never lands in a take.
- **The party, everyone else, the narrator, the townspeople.** Roles are the game's portraits: the eleven of the
  party, then everyone with a portrait of their own (Zio, Holt, Saya, the principal ...), the narrator (the title's
  story, the prologue, the panorama, the ending) and the lines with no portrait, by place. A few speakers without a
  portrait are named (Seed, Le Roof, the towers' guardians, Daughter).
- **In battle** a party member has five moments: attack, hurt, casting, falling, victory. Short sounds, not
  sentences. Keep several takes of each: the game keeps up to eight and picks one at random, never the same twice
  running.
- **Trim and level** (ticked by default): when the takes go out, the silence at their ends is cut and their loudest
  moment brought to the pack's level. Untick to send them as they are. Takes are kept as they were recorded.
- **Open takes or the voice pack**: a `.zip` exported earlier carries on from where it was (yours, or someone
  else's to add to); the voice pack's `.zip` opens its placeholders, and **Hear the placeholder** plays the one
  for the line in the booth, for the timing and the tone.
- **Your takes are kept in the browser.** Export now and then all the same: clearing the browser's data clears
  them, and the `.zip` is how you move to another computer.
- **Ctrl + Enter** goes to the next line to record; **P** plays the take that goes out.
- **Theme**, at the top: light, dark, high contrast, or blue like the game's own windows.

### The Windows app

The same page in a window of its own: `VoiceBooth.exe` (keep the `.dll` files beside it). It remembers your ROM, lets
the page use the microphone without asking, and **Save to the game** (Ctrl + S) writes your takes straight into
the game's `voices/takes` folder, where a running game reads them again by itself (it asks where your PSIV Recomp
is the first time, or finds it when its folder is inside the game's).

To build it: `app\build.bat WEBVIEW2_FOLDER OUT_FOLDER`, with the compiler that comes with Windows.
`WEBVIEW2_FOLDER` holds three files of Microsoft's, from the Microsoft.Web.WebView2 package (they are named in
`build.bat`). `tools/package_editors.py` makes the zip players download.

## Hearing your takes in the game

On the launcher, **Mods**, **Audio**, **Add a music or voice pack**, and pick the `.zip` the booth exported. It goes
into `voices/takes/<your name>/`, and the Scene voices row says how many pages are in your own takes. Your takes
play where you have a line, the voice pack's placeholders everywhere else; a line the pack has not is added. In
battle, a moment you have any take for is yours alone. Scene voices and Battle voices on the same page switch them
off and on, and the voice pack's Delete leaves your takes be.

Without the voice pack installed, your takes play alone.

## What the `.zip` holds

```
README.txt
voices/takes/<name>/scenes.txt          the index the game reads (runtime/scenevox.h): clip, a tab, the page's
                                        letters and digits; "-" for a page that carries on the clip before
voices/takes/<name>/takes.txt           name, date, and a line per take: file, the line's number, the role, seconds
voices/takes/<name>/scenes/*.wav        the story's lines: <line>_<box>_<role>.wav
voices/takes/<name>/narration/*.wav     the narration's cues: t24.wav, p1.wav, a1.wav ...
voices/takes/<name>/battle/*.wav        <role>_<moment>_<n>.wav, as the pack's
```

The WAVs are 16-bit mono at 24 kHz, as the pack's. The index names the pages by their letters, as the voice
pack's does: that, and your voice, is all the `.zip` carries. The line numbers in `takes.txt` are the translation
editor's (`D07.01A` is dialogue bank 7, line $1A), with the box the take starts at.

## For the assembler

A take replaces the pack's clip on the page its key names, and the following `-` rows turn the pack's pages into
carry-ons; the port finds the page from the last match on, so two pages with the same words in different scenes
are told apart by the story's order. `takes.txt` says which line each file is, for putting the takes into the
pack's own folders. `dist/voice-pack/make_voicepack.py` builds the pack.

## Checks

`node check.js index.html ROM voices/scenes/scenes.txt` reads the pages out of the ROM the way the page does and
looks for every page the voice pack's index names among them (and the speaker in each clip's file name against the
page's role): none should be missing. `app/make_icon.py` draws the app's icon.
