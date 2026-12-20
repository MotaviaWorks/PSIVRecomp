# PSIV Recomp: the music workshop

A tool for music producers: it gives any of Phantasy Star IV's 52 songs a file of your own, says where that file
loops and how loud it sits, lets you hear it against the game's own, and packs the lot up — a `.zip` the port
installs and plays (`runtime/music.h`).

- **The page** (`index.html`): open it in your browser. Nothing to install, nothing to send anywhere.
- **The Windows app** (`app/`): the same page in a window of its own, which remembers your ROM, **plays the
  game's own songs out of it**, and saves your pack straight into the game's music folder.

Nothing of the game's is in here: the pack carries your music, and the original you work against is rendered from
your own cartridge as you listen.

## Making a pack

1. Open the workshop. Write the pack's name and author at the top. The name is used for the ZIP folder and read-me; both fields are recorded in `music.ini`.
2. **Add my files…**, or drop them on the page. A file whose name says which song it is goes to that song by
   itself: `8F.wav`, `8F my battle theme.mp3`, `meet them head-on (remix).flac`. Otherwise pick the song at the
   left first and drop the file on it. wav, mp3, flac, ogg, m4a — whatever the browser reads; the pack carries
   WAVs, which is what the port reads.
3. **Where it loops.** Game music goes round, and finding the seam is most of the work, so the waveform is an
   editor:

   - **A click puts the playhead** where you clicked and plays on from there; **[** makes that spot where the song
     loops back to and **]** where it loops from. Listen, press, listen again.
   - **The wheel zooms** in on the mouse — down to a few milliseconds, where the samples themselves are drawn.
     **+**, **−**, **Fit** and **To the seam** do it from the buttons; the right button (or shift) drags the view
     along, and the view follows the sound when it plays past the edge.
   - **The loop's own marks drag**, and so does the one where the file begins.
   - **Playing goes round the loop**, as the game will play it. **Hear the loop** jumps straight to the seam with
     the same 15 ms blend the port uses — what you hear there is what the game will play.
   - Give the song its **BPM** and the ruler counts bars, the loop says how many bars long it is, and **to the
     beat** holds every mark to the beat. (The BPM is written into the pack as a note to yourself; the port passes
     over it.)
   - A song that should play once: **No loop**.
4. **How loud.** The workshop measures the peak and the loudest three seconds. **Match the game's level** picks a
   gain in decibels so your song sits where the game's own music sits. Your file is not re-rendered: the gain is a
   line in the pack.
5. **Where it begins.** The port starts a file at its first sound, so silence at the head never holds up a battle.
   An MP3 carries about 25 ms of its encoder's silence; set **Starts at** if you want it exact.
6. **Export the pack**: a `.zip`. In the game's launcher: **Mods**, **Audio**, **Add a music or voice pack**, and
   pick it. In the Windows app, **Save to the game** writes it into the game's music folder in one press.

Things worth knowing:

- **You don't need all 52.** A pack of one song is a pack; the songs you leave alone play as the game always did.
- **The game's own song, from your ROM.** In the Windows app, **Hear the game's** renders the original with the
  port itself (`psiv --headless --song`) and plays it: the chip as the Mega Drive played it, or Algol, the chip
  remastered. The first time for a song takes about a second; after that it is kept. In a browser that button is
  off — render them yourself with `psiv --headless --rom YOUR.bin --song 8F --frames 2700 --wav 8F.wav`.
- **Where each song is heard** is under its name, where the game's own data says so: every field map holds the
  song of its place, and 135 scenes put one on themselves. The songs without a line are the ones the game starts
  from elsewhere — press **Hear the game's** and you will know them at once.
- **Wave Mode's medley**, at the foot of the list, is one file for a whole run of five battles; its cue times say
  where each battle's part begins (`wave cue 2 32.0`).
- **Your files are kept in this browser** as you work, and the settings with them. Export all the same: clearing
  the browser's data clears them.
- **Space** plays from the playhead, **L** hears the loop, **G** hears the game's, **[** and **]** set the loop,
  **+** / **−** / **F** zoom, the arrows step a beat (with shift, a bar), **Home** goes back to the start, and
  **Ctrl + S** exports (or saves to the game).
- **Theme**, at the top: light, dark, high contrast, or blue like the game's own windows.

### The Windows app

`MusicWorkshop.exe` (keep the `.dll` files beside it). It remembers your ROM and your PSIV Recomp folder; it finds
the game beside itself, or asks once.

To build it: `app\build.bat WEBVIEW2_FOLDER OUT_FOLDER`, with the compiler that comes with Windows.
`WEBVIEW2_FOLDER` holds three files of Microsoft's, from the Microsoft.Web.WebView2 package (they are named in
`build.bat`). `tools/package_editors.py ... music` makes the zip players download. `app/make_icon.py` draws the icon.

## What the `.zip` holds

```
music-<pack>/music.ini        which file is which song, where each loops, its gain and where it begins
music-<pack>/8F <name>.wav    your songs, 16-bit WAVs at their own rate (the loop is in the file as well, as a
                              smpl chunk, for anything else that reads it)
music-<pack>/READ ME.txt      what it is and how to put it in
```

`music.ini` begins with the pack's `name` and `author`, followed by the port's song entries (`runtime/music.h`):

```
name = My music pack
author = A. Composer

8F = 8F my battle theme.wav
8F loop 12.5 98.0      loop back to 12.5 s when it reaches 98.0 s
8F gain -3             dB
8F start 0.025         where the file begins
8F bpm 142.5           the workshop's own note (the port passes over it)
wave = Battle Medley.wav
wave cue 2 32.0        Wave Mode: battle 2's part of the medley begins at 32.0 s
```

## Checks

`node check.js index.html [PSIV_SOURCE_DIR]` reads the pack's own code the way the page does: the song list (with
the source folder, against the port's own Jukebox and `runtime/music.c`), `music.ini` written and read back, the
WAV the port reads, the loudness and the gain, the names, and the zip.
