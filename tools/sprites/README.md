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
   yours play side by side, at the game's pace. **Show** puts the game's, yours or both on stage; the zoom buttons
   (or Ctrl + the wheel over the stage, or a double click) look closer, and the picture drags about. Both stages
   zoom and move together.
4. Press the **i** beside **Export mod**, write your mod's name, your name and a line about it (the launcher's
   **Mods** page shows all three), and press **Export mod**. Unzip the file into
   the `mods` folder beside your saves (the launcher's **Mods** page makes it when you open it), and switch the mod on
   there. Mods work in Enhanced only.

**How to**, at the top of the workshop (or the **?** key), walks through all of this in short.

**The Windows app** does three things more. It remembers your ROM. **Save to the game** (Ctrl + S) writes the mod
straight into your game's `mods` folder: it asks where your game is the first time, and before it goes over a mod that
was there already (**Your mod**, behind the **i** at the top, says where it goes and picks another folder). A game that is running with the mod on shows each save a moment later. And it keeps your drawing in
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
- **Save as PNG / Load a picture** pass a character's frames to another drawing program and back as one
  picture: a row a facing (down, up, right, left), a column a picture. See [Loading a picture](#loading-a-picture).

## Drawing

- **Pencil, Fill, Pick colour** work with the chosen colour; **Game's own** paints the game's pixels back. A right
  click takes the colour under it, whatever the tool.
- The **Pencil** and **Game's own** each have a brush under the tools: a size, 1 to 64 pixels across ([ and ]), and
  a shape. **Hard** is round and **Square** square, both crisp. **Soft** fades out toward its edge, through the
  in-between colours you have and an even dither between them. **Spray** speckles the colour, thicker in the middle.
  **Dither** lays it in an even pattern that lines up from stroke to stroke (at half, a checkerboard). With Shift,
  [ and ] set the strength of the last three: how much colour Soft puts down at its middle, how thick Spray is, how
  much of Dither's pattern is the colour. None of them brings in a colour of its own.
- **Smudge, Blur and Sharpen** (S, B, H) are after Photoshop's, made for pictures of a few colours. Smudge pushes
  colours along as you drag, like a finger through wet paint, and pushes the see-through about too. Blur softens the
  edges you drag over with the in-between colours you have; Sharpen goes the other way, a pixel between a light and
  a dark taking the nearer of the two. Each stroke of those two works a pixel once: go over it again for more. All
  three put down only the swatches' colours (yours from the wheel among them) and those the picture already has.
  While one is in hand, its size and strength show under the tools ([ and ], and with Shift for the strength).
  Sharpen starts at half, which leaves the game's shading be.
- **Select** (M) works on a part of the picture. Drag a box round it, then drag inside the box to move the part. The
  round handle turns it by any angle (with Shift, by steps of 15 degrees). Under the tools are quarter turns, turning
  it upside down, 5 degrees at a time ([ and ], and with Shift a quarter turn), and **Erase** (Delete). With no box
  drawn, the turns take the whole picture (Ctrl + A puts the box round all of it).
  - Moving a part leaves nothing where it was. Hold Alt (or Ctrl) as you start to drag to leave a copy behind.
  - The arrow keys move the part a pixel, with Shift eight. **Flip** turns it left to right.
  - **Copy** and **Paste** take the part, not the whole picture, while a box is up; Ctrl + X cuts it. A pasted part lands
    where it came from, on any frame of anyone, ready to move.
  - What is see-through in the part covers nothing. Turning never brings in a new colour, and each turn starts from the
    part as it was lifted, so turning it back and forth wears nothing away.
  - Every step can be undone. **Done**, Esc, a click outside the box or another tool puts the box away.
  - An enemy's attack as the Frames strip assembles it has no Select: pick one of the poses, or the sheet of sprites.
- **Undo** and **Redo** (Ctrl + Z, Ctrl + Y) cover the picture you are on.
- **Onion skin** shows the picture before this one in blue (with **Both**, the one after too, in orange)
  wherever this one is empty, so you can see where a leg or an arm was. The walk is a loop, so the first
  picture's "before" is the last.
- **Copy**, **Paste** and **Flip** (Ctrl + C, Ctrl + V) carry a whole picture to another frame, another
  facing or another character, or turn it left to right.
- The cross at the left moves the picture a pixel at a time (Shift + the arrow keys). What leaves one edge comes in
  at the other, so nothing is lost.
- The Left and Right arrow keys step through the pictures.
- **Canvas** + and - zoom in for fine work (the + and - keys, or Ctrl + the wheel over the picture, which zooms
  about the pointer); **Fit** (the 0 key) shows the whole picture. Hold Space and drag, or drag with the middle
  button, to move about.

## More pixels

**Pixels a game pixel**, under the canvas, gives it two or four times the pixels along each side:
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
takes a colour from the picture. **Load a picture** matches its colours to whichever set is showing and to your
own, and can add new ones (see [Loading a picture](#loading-a-picture)).

The **wheel** at the end of the swatches holds every other colour. Pick a hue round the wheel and its strength
out from the middle, set the brightness on the bar (or type a hex), and press **Add colour**: it joins the
character's swatches as one of their own (the swatch with a pin in its corner), up to 223 of them. Choose one of
yours and open the wheel again to **Change this colour** (everything drawn in it changes) or **Remove** it (what
was drawn in it becomes the nearest of the game's colours); a double click on its swatch opens the wheel too, and a
right click removes it. Copy and Paste carry your colours to another character.

The port draws your colours as they are, and keeps them in step with the game's fades: each follows the game
colour nearest it. PSIV Recomp 0.8.0-beta knows nothing of them and draws that nearest game colour instead.

## Loading a picture

**Load a picture**, beside Save as PNG, takes a PNG or a JPG (or a WebP, GIF or BMP) from another drawing program,
at any size:

- **All the pictures**, laid out as Save as PNG lays them. A sheet saved here and drawn on elsewhere, at its own
  size and in the swatches' colours, goes straight on.
- **One picture**, where there is more than one: a picture the size or the shape of one frame goes on the frame you
  are on.

Anything else shows a panel first: your picture, and beside it the picture as it will be drawn. It is brought to the
pictures' size at the **Pixels a game pixel** chosen there (a big picture starts at the most it holds, up to 4; one
picture goes on at the others' own), and a shape not quite theirs is cropped about its middle. Each pixel becomes the
nearest of the swatches' colours or, with **New colours**, of those and up to 16 or 64 new colours of its own, found
in the picture where the swatches are furthest from it. They join the character's own colours, as the wheel's do. A
redraw brought down to size needs them to keep its shading; a sheet that only needs tidying does not. A JPG a whole
number of times the pictures' size, a sheet from here, starts at None (new colours would only keep the JPG's blur);
anything else starts at Up to 64, and a PNG gets only the colours it has that the swatches don't.

A JPG has nothing see-through. Where the game's picture has nothing, the colour most of the picture has there is
taken for its background and left out. **Load it** puts the picture on; one Ctrl + Z takes it all back.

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
and the party's fifteen colours. **Save as PNG / Load a picture** pass one to another drawing
program and back (see [Loading a picture](#loading-a-picture)): a redraw of any size, too.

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

## Scenes

Under **Scenes** are drawings the game shows in one scene only, with art and an animation nobody else uses:

- **Alys punching Dorin**: six drawings of 40 x 32, from Grandfather Dorin's house in Tonoe. If you redraw Alys's
  walk, redraw these as well, or the game's Alys throws the punch.
- **Dorin, punched**: Dorin as it lands, 24 x 24. The yellow spark at the fist is part of this picture, not of Alys's.

**Side by side** plays the scene at the game's pace. You may draw anywhere in the picture, past the game's own drawing
too, and at 2 or 4 pixels to each of the game's. A file has each drawing once, in the order they first show; its key is
V and where the animation is in the ROM. They show in PSIV Recomp 0.9.2-beta and later; an earlier one passes the file
by and shows the game's own.

## In battle

Under **In battle** is each of the party as the battle screen shows them, from behind: one picture, 48 x 48,
and one frame — the game sets that. **Pixels a game pixel** works here as it does for a
walker: draw at 2 or 4 pixels to each of the game's (96 x 96, 192 x 192) and the port draws that detail over
the picture it has enlarged for the screen. With the modern battle view the party stands in view the whole
fight; with the game's own view you see them when the camera comes to them.

The port shows yours wherever that block still stands as the game built it. While a member acts, the game
puts its attack's frames into those tiles and its own picture shows; when they are back in line, yours
returns. All five are drawn in one palette line of fifteen colours, the same for everyone on the row.

(The workshop finds each member's picture in your ROM from a table of where their tiles are and how their
block is laid out, measured in staged battles: `tools/sprites/stance_table.py`, `stances.json`.)

## Party attacks

Under **Party attacks** are the seven who go up to an enemy to strike: Chaz, Hahn, Rune, Gryz, Rika, Raja and Seth. They
leave the row and stand at the enemy whole, drawn as sprites, and those drawings are read from your ROM:

| Who | Drawings |
| --- | --- |
| Chaz | eight: the sword raised, over the head, after the blow; a dagger drawn back, held up, thrust out; two for the Earth skill |
| Hahn, Seth | three: a dagger drawn back, held up, thrust out |
| Rune | five: the staff drawn back, raised, after the blow, and his cape falling and at rest |
| Gryz | ten: the axe raised, over the head, after the blow, his cloak falling and at rest; the same five with a dagger |
| Rika | five: the claw drawn back, raised, after the blow, and her cape falling and at rest |
| Raja | three: the staff drawn back, raised, after the blow |

A weapon in the left hand is the same drawings turned over, so what you draw is turned over too. Alys, Kyra, Demi and Wren
attack from their place in the row (**In battle**), so they have none.

Each is on a canvas of 96 x 80, the **Ground** line where the feet stand. You may draw anywhere on it, past the game's own
drawing too, at 1, 2 or 4 pixels to each of the game's, in your own colours. The bright slash is the weapon's own picture:
the game draws it over these, and it is not in the workshop. **Side by side** plays the attack you are on, at the game's
pace with a rest between.

The file's key is K and the member (K0 Chaz, K2 Hahn, K3 Rune, K4 Gryz, K5 Rika, K8 Raja, KA Seth), its pictures in the
order above. They show in versions after 0.9.1-beta,
with Party moves on or off; an earlier one passes the file by.

## Whole body

Under **Whole body** is a taller canvas for each of the party, 48 x 92. The battle draws a member only down to the
waist (the status window hides the rest), so the top 48 rows are the game's picture and the 44 below it are empty, for
whoever wants to draw the rest. Two lines beside the canvas mark the **Waist** and the **Ground** the feet stand on.

Each member has every pose the battle has of them, from two (Chaz, Rika, Seth) to eight (Kyra): standing, casting, and
their own (slashers, arms raised, the androids' guns). They are read from your ROM by the table the game loads them
with. Draw the standing one first: below the waist, a pixel you have not drawn on in another pose is the standing
picture's, so the legs are in all of them. A hand that hangs clear of the body is left out where that arm is raised;
one that touches the body stays, and is yours to take out in that pose. The game's part may be redrawn as well, in each
pose, and the pictures may have 2 or 4 pixels to each of the game's.

**PSIV Recomp does not show these yet.** They are for a battle camera that is still being tried. A file's key is W and
the member (W0 Chaz .. WA Seth), its pictures in the order of the poses; the port passes such a file by.

## Story panels

Under **Story panels** are the 310 manga illustrations the cutscenes are told in, read out of your ROM.
Each is one picture, from 56 x 56 up to 184 x 136 — and, like a walker, it can be drawn **2 or 4 pixels to
each of the game's** (a big panel at four times is 736 x 544). The port keeps the picture at the game's size
for the cells themselves and draws the finer detail over the enlarged frame, so how much of it shows depends
on how large the game is drawn: at the game's own size you see the coarser picture, which is what the
workshop shows you when you step down to 1.

A panel is drawn in **two layers**: the one in front (the figures, usually) over the one behind (the
scenery), each with a palette line of its own. So a panel has up to thirty colours, and the swatches say
which layer each belongs to: **1 to 15 are drawn in front, 17 to 31 behind**. A pixel left as nothing shows
whatever the game draws behind the panel. Draw in either layer's colours and the port puts the picture back
on both planes, as the game built it.

The port shows your panel wherever that panel still stands where the game put it, and the game's own
elsewhere — so a panel you haven't touched is the game's, as always.

First in the group is **The journey begins**, the wide picture a new game sets out on: Alys and Chaz over the
valley, with "AW 2284 ..." written across it. The game does not draw it as a panel, so it differs a little: it
is 320 x 128, in **one layer of fifteen colours**, and the narration always stands in front of it. Its file is
`S200`. PSIV Recomp shows yours in versions after 0.9.1-beta.

One practical note: a panel at four times the game's pixels is a few hundred kilobytes, and the browser
keeps your work as you go in a store of a few megabytes. If the line under the picture says your work is not
being kept, export the mod — the zip is the real copy.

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

An enemy and its attack sprites are one creature, and the workshop treats them so: while you are drawing either,
the rail beside the picture lists the others — **Standing**, then **Attack** (or Attack 1, Attack 2 where an enemy
has sheets in two palettes) — and a click moves between them. A dot marks the ones you have changed.

### The attack, assembled

The game does not draw an attack as one picture. The body takes its attack poses (tiles copied into the block), and
the claws, bolts and flames are separate sprites, made from the attack's own art and placed by the attack routine:
some on the body, some flying to the party. So the workshop was given a film of every attack — each enemy staged
alone and watched as it attacked, frame by frame, the body's pose and every sprite with its place against the block
(`tools/sprites/attack_film.py`, `film.json`; numbers only, the pictures come from your ROM). 146 enemies have one.

- **The side-by-side plays it.** Every few seconds the enemy attacks as the game draws it: the body in its pose, the
  sprites where they go, from your poses and your sheets as they stand.
- **The Frames strip shows the attack's steps**, after the poses: one for each moment something changes, with how
  long it holds. Click one and you are drawing on the attack *assembled*. Choose a layer under the picture — **the
  body**, or **the sprites** (of one palette line, where an enemy uses two); the other is dimmed. A pixel is still
  one of the game's pieces, a cell of the body's pose or a tile of the attack's art, and a stroke goes through to
  it: it changes in every step that piece appears in, and on the sheet.
- **Hover a sprite** and the strip marks the other steps that tile is drawn in. That is the one thing the game
  decides for you: a tile it reuses is the same picture everywhere. Where the body stands (no attack pose), the
  body's pixels go to its first standing pose.
- **The body as the game really has it.** Each step records what every cell of the block showed: its own tile in
  some pose, another of the enemy's tiles the game pointed the cell at, one of the pieces' frames, a tile of the
  attack's art (those belong to the sprites layer), nothing at all (the game blanks part of the body and draws it
  with sprites — Locusta rears up that way) — or a tile of an extra block eight enemies load for the attack's body
  (Locusta's lowered head in the telegraph). Those extra tiles have no sheet yet (the C-Ray Tube's have, see the next
  point): they are drawn as the game has them and dimmed, and a stroke there does nothing.
- **The moves enemies only make together** are the last attack of everyone in them, and its steps say which move it is:
  Charge Cannon (C-Ray Tube, Sat.Minion), Detonation (Commndball, Float Mine and Floatmine), Combine (Arthropod and
  Wiredine, who join into the Life Deleter) and Fusion (Zol Slug, and the Meta Slug they become). They were filmed in
  the game's own groups (`teams.json`). Whatever an enemy is only drawn with there is on its sheets after the rest, so
  what you drew on a sheet before stays where it was. The falling mines are sprites, so they have a sheet of their own
  beside the poses, and the middle of the opened C-Ray Tube is on its sheet too.
- Some things stay off while you are on a step: moving, flipping, copying and pasting whole pictures, Save as PNG
  and Load a picture — those work on a pose or a sheet. Undo takes the stroke back from every piece it touched.

An enemy whose body never changes when it attacks — Locusta is one — is all sprites, and its sheet alone made no
sense; assembled, it does.

Under **Attacks** are the same sprites gathered in a list of their own: the bolts, flames, claws, bites and blasts they
send at the party, for 145 enemies. Each has a sheet with every sprite of its attacks on it once, in the colours the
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
else's (it asks before they go over something you drew). Your own colours go in the same file, after the pictures.

The file's format, for the curious: `runtime/spritemod.h` in the port.

## Building the Windows app

`app\build.bat WEBVIEW2_FOLDER OUT_FOLDER`, with the compiler that comes with Windows. `WEBVIEW2_FOLDER` holds three
files from Microsoft's `Microsoft.Web.WebView2` package: `Microsoft.Web.WebView2.Core.dll`,
`Microsoft.Web.WebView2.WinForms.dll` and the x64 `WebView2Loader.dll` (not kept in this repository). The page goes
inside the program.
