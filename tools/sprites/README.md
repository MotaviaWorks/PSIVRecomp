# PSIV Recomp: the sprite workshop

Redraw sprites for PSIV Recomp and share them as a mod. It is one page (`index.html`) you open in a browser on
any system, and a small Windows app around the same page. Nothing to install, and it needs no internet. The
Enforcer shows you round.

**Where this stands:** its mods play in PSIV Recomp 0.8.0-beta and later. It covers everyone who walks on the field
(the eleven of the party, four of the story's people: Zio, Saya, Professor Holt and the Principal, and forty kinds of
townspeople), the party's portraits, 148 enemies in battle, standing and attacking, and the sprites their attacks are
drawn with. The party in battle and the story's illustrations are not in it yet.

## How to use it

1. Open `index.html` in a browser, or run `SpriteWorkshop.exe` on Windows (keep the `.dll` files beside it).
2. Press **Open my ROM** and pick your own Phantasy Star IV (USA) ROM: the same file PSIV Recomp plays
   (`.bin`, `.md`, `.gen` or `.smd`). It is read on your machine and goes nowhere.
3. Pick a character at the left: the party first, then the story's people, then the townspeople (they have
   no names in the game, so they are numbered; the picture tells you who is who). Each group folds away by
   the caret on its heading. A townsperson you redraw changes
   everywhere that kind of person appears. Their frame is in the middle to draw on; at the right the game's walk and
   yours play side by side, at the game's pace.
4. Write your mod's name, your name and a line about it, and press **Export mod**. Unzip the file into
   the `mods` folder beside your saves (the launcher's **Mods** page makes it when you open it), and switch the mod on
   there. Mods work in Enhanced only.

**How to**, at the top of the workshop (or the **?** key), walks through all of this in short.

**The Windows app** does three things more. It remembers your ROM. **Save to the game** (Ctrl + S) writes the mod
straight into your game's `mods` folder: it asks where your game is the first time, and before it goes over a mod that
was there already. A game that is running with the mod on shows each save a moment later. And it keeps your drawing in
a file as you go (`%LOCALAPPDATA%\PSIV Sprite Workshop`), where a browser's own storage fills up after a few large
pieces. It opens no other page and fetches nothing. It uses the Edge web view (WebView2) that comes with Windows 11 and
most Windows 10s.

## Frames

The game's walk is a cycle of four frames a facing (standing, a step, standing, the other step), each held
for nine ticks (eight for the townspeople). **Pictures a frame** lets you keep that, or draw two or four pictures
for each frame: the port shows them one after another inside the time the game holds its own, so the walk
takes exactly as long as before and only looks smoother. In the row of frames, a mark under a picture
shows where each of the game's frames begins.

- **Copy frame before** starts a picture from the one before it: the usual way to draw an in-between.
- **Draft the in-betweens** fills every picture between the game's frames for you, for all four facings: what
  is the same in a frame and the next stays, and what differs slides across a little at a time. No colours
  are mixed. It is a rough start to tidy by hand, not a finished walk: the game has only three drawings a
  facing to go on. A mod made this way holds shifted pieces of the game's own frames, so think before
  sharing one that you have not redrawn.
- **Mirror the other side** draws Right from Left, or Left from Right. (The game itself draws
  Right as Left mirrored.)
- **Save as PNG / Load a PNG** pass a character's frames to another drawing program and back as one
  PNG: a row a facing (down, up, right, left), a column a picture. Colours are matched to the nearest of
  the sprite's fifteen.

## Drawing

- **Pencil, Fill, Pick colour** work with the chosen colour; **Game's own** paints the game's pixels back. A right
  click takes the colour under it, whatever the tool.
- **Undo** and **Redo** (Ctrl + Z, Ctrl + Y) cover the picture you are on.
- **Onion skin** shows the picture before this one in blue (with **Both**, the one after too, in orange)
  wherever this one is empty, so you can see where a leg or an arm was. The walk is a loop, so the first
  picture's "before" is the last.
- **Copy**, **Paste** and **Flip** (Ctrl + C, Ctrl + V) carry a whole picture to another frame, another
  facing or another character, or turn it left to right.
- The cross at the left moves the picture a pixel at a time (Shift + the arrow keys). What leaves one edge comes in
  at the other, so nothing is lost.
- The Left and Right arrow keys step through the pictures.
- **Canvas: Large** doubles the canvas for fine work.

## More pixels

**Pixels for each of the game's pixels** gives the canvas two or four times the pixels along each side:
32 x 64 or 64 x 128 in place of the game's 16 x 32. Going finer keeps what you drew, each pixel becoming a
block; going coarser makes each block the colour most of it has, and asks first.

The port draws the finer detail where it enlarges the game's picture for the screen. How much of it shows
depends on the screen: the port makes its picture at up to four times the game's size, so a 64 x 128
sprite shows in full on a 1080p screen or larger, and a smaller window shows it reduced. The game itself
still works with the sprite at 16 x 32: where it puts a roof or a tree in front of a character, it hides
them by its own pixels.

## Colours

Under the picture, choose **the character's own colours** (only those the game's sprite of that character
uses, so a redraw stays in the character's look) or **all fifteen** of their palette. Pick colour
takes a colour from the picture. Loading a sheet matches its colours to whichever set is showing.

## What the game sets

- A sprite stands in the game's 16 x 32 pixels, in fifteen colours and see-through. The party share one
  palette and the townspeople another, the same in every town, so a colour means the same for everyone
  in a group. Saya, Zio and townspeople 36 and 37 the game draws with the party's colours, and the editor
  shows them so.
- The picture shows where the game's own sprite would be.

## Portraits

Under **Portraits** each of the party has two pictures. Each starts as a single still:

- **large**, 80 x 80: the game's Status page picture. In Enhanced the port shows this one wherever it
  draws a face large enough: the dialogue's portrait with modern text, the battle's party bar, the menus.
  This is the one to redraw first.
- **small**, 48 x 48: the game's dialogue portrait. The port shows it where it draws a face small.

They take two or four pixels for each of the game's as the sprites do (up to 320 x 320 for a large one),
and the party's fifteen colours. **Save as PNG / Load a PNG** pass one to another drawing
program and back; its colours are matched to the nearest of the swatches showing.

**A portrait that moves.** Under **Frames**, give a portrait 2 to 8 frames and it plays in the game: a
blink, the eyes, the hair. A new frame starts as a copy of the last, so you change only what moves. Two
times set the pace: how long each frame shows, and how long the first one rests before the others play.
For a blink, let the first rest a few seconds and the others pass quickly; for hair that keeps moving,
no rest. The side-by-side plays yours as the game will, the onion skin shows what differs from the frame
before, and the PNG holds the frames side by side. In the game each of the party
plays a little out of step with the others, so they do not all blink at once.

Limits for now: where the port leaves the dialogue's portrait to the game (the text set to the game's
own font, and the Talk command chosen from the menu), the game's own portrait shows, not a mod's; and
Alys's wounded portrait and the story's illustrations are not in the editor.

## Enemies

Under **Enemies** is everyone the party fights, named as the game names them. An enemy that moves has **poses**: pose 1
shows each of its moving parts at its first frame, pose 2 at its second, and so on. Draw over every pose. In the game
each part keeps its own clock, so the parts drift out of step: the port then puts the picture together from the poses,
an 8 x 8 square at a time, and the side-by-side shows just that.

**Attack poses.** 33 enemies move their body when they attack: a gun fires, a claw goes up, a mouth opens. Their attack
poses come after the standing ones, past a gap in the row of poses. In an attack pose you draw only the part that
moves; the rest is dimmed and shows your pose 1, which is what the game shows around it. The side-by-side plays the
enemy's attacks every few seconds. An attack pose you leave as the game's keeps the game's whole picture on the screen
while that attack plays, so the game's moving part never lands on your drawing.

- Only the enemy's own colours are offered: the game uses the rest of their palette for the flashes of weapons.
- Relatives (Helex, Monsterfly, Forced Fly) share a shape and differ in colours. Redraw each, or **Copy** one's pose and
  **Paste** it on another: the colours become the other's.
- Struck, yours flashes white as the game's does. While an enemy does something the editor does not have (its end, and
  a few of the attacks of Igglanova, Guilgenova, Tower, Commndball and Infantworm), the game's own picture shows.
- They are drawn at the game's own pixels for now. Not offered: Zio and the last boss's later forms, most of which the
  game draws another way. The bosses' "(2)" are the ones met in the story's battles.

## Attacks

Under **Attacks** are the sprites the enemies' attacks are drawn with: the bolts, flames, claws, bites and blasts they
send at the party, for 137 enemies. Each has a sheet with every sprite of its attacks on it once, in the colours the
attack draws it in (an enemy whose attacks use two palettes has two sheets). Draw on the sprites; the rest of the sheet
is dimmed. In the game the sprites move and change as ever, and each shows your drawing wherever the game draws it.

- The game builds its attacks' sprites from tiles, and some share them: a small spark may be the corner of a large
  flash. A sheet shows each tile once, in the largest sprite it is part of, so redrawing it redraws every sprite made
  from it.
- What is on a sheet was found by watching each enemy attack in the game, about eighteen rounds each. An attack an
  enemy hardly ever uses may be missing; its sprites then show the game's own.
- A few attacks load other art into the same tiles while they play (a burst, a second flame): those sprites keep the
  game's own.
- **Copy** and **Paste** carry a sheet to another of the same size, as with the poses.

## What a mod holds

A folder with a `mod.txt` (its name, author and a line about it) and a `.spr` file for each character you
changed. A pixel you left as the game has it is stored as "the game's own": the port shows the game's
pixel there, read from the player's ROM. So a touched-up sprite holds only your changes. A picture that was moved,
copied from another or drafted in between is made of the game's own pixels until you redraw it: do that before you
share it. **Open sprite files** loads a mod's `.spr` files back in, yours or someone
else's (it asks before they go over something you drew).

The file's format, for the curious: `runtime/spritemod.h` in the port.

## Building the Windows app

`app\build.bat WEBVIEW2_FOLDER OUT_FOLDER`, with the compiler that comes with Windows. `WEBVIEW2_FOLDER` holds three
files from Microsoft's `Microsoft.Web.WebView2` package: `Microsoft.Web.WebView2.Core.dll`,
`Microsoft.Web.WebView2.WinForms.dll` and the x64 `WebView2Loader.dll` (not kept in this repository). The page goes
inside the program.
