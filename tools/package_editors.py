"""Package the editors for players (on Windows): the sprite workshop, the translation editor, the voice booth and
the music workshop, each a Windows app and the same page for a browser on any system. No game data: they read the
player's own ROM (and, in the music workshop, the producer's own files).

  python tools/package_editors.py WEBVIEW2_FOLDER OUT_FOLDER [sprites|translate|voice|music]

WEBVIEW2_FOLDER holds Microsoft's three web view files (see tools/sprites/app/build.bat). Makes
OUT_FOLDER/Sprite-Workshop-<version>.zip, OUT_FOLDER/Translation-Editor-<version>.zip and OUT_FOLDER/Voice-Booth-<version>.zip,
or the one named (no system in their names: a launcher that looks for the game's own package among a release's files is
not to take these for it).
Each holds the app's own source too, as the repository has it (source/tools/...): the page is its own source, and the
app is built from those files."""
import os, re, shutil, subprocess, sys, tempfile, zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SPRITES = """Sprite Workshop, for PSIV Recomp {ver} and later
{line}

Redraw Phantasy Star IV's characters, portraits, enemies and their attacks, and play PSIV Recomp with them. The
Enforcer shows you round.

1. Windows: run SpriteWorkshop.exe (keep the .dll files beside it). It isn't code-signed, so Windows may say it
   protected your PC: More info, then Run anyway.
   macOS and Linux: open "Sprite Workshop.html" in your browser. It is the same page.
2. Press Open my ROM and pick your own Phantasy Star IV (USA) ROM, the same file PSIV Recomp plays. It is read on your
   machine and goes nowhere. None of the game is in here.
3. Pick someone and draw. Your work is kept as you go.
4. Give your mod a name (the i at the top) and press Save to the game. It asks where your PSIV Recomp is the first
   time (or unzip this folder into PSIV Recomp's own, and it finds it). Then, in the game's launcher: Mods, and switch
   yours on. From then on a running game shows each save a moment later. (In a browser: Export mod, and unzip it into
   the mods folder.)
5. To share your mod, export it as a zip. It holds only the pixels you changed; the rest is shown from each player's
   own ROM. Please don't share the game's own art: a picture you moved, copied or had drafted for you is made of the
   game's pixels until you redraw it.

What can be redrawn: the party and the townspeople as they walk (with more frames if you like), the party's
portraits (a still, or up to eight frames: a blink, the hair), the party as they stand in battle, the seven who go up
to an enemy as they strike it, the 310 story panels (the manga illustrations of the cutscenes) and the wide picture a
new game sets out on, 148 enemies in battle, standing and attacking, also in the moves they make together, and the
sprites their attacks are drawn with (the bolts, flames and bites) -- and an enemy's attack can be drawn on assembled,
the body and its sprites together as the game plays it, step by step. All but the enemies and their sprites can be
drawn at two or four pixels to each of the game's, and the port shows that detail wherever it draws the game larger.
Drawn it in another program? Load a picture takes a PNG, JPG, WebP, GIF or BMP of any size.
Not yet: Zio and the last boss's later forms. The Whole body pictures are for a battle camera still being tried: the
port does not show them.

Everything else: press How to, at the top of the workshop.
Show what you make, or report a problem: https://discord.gg/YmgWfQGJAr

Free software under the GNU GPL v3.0 (LICENSE.txt); the three Microsoft files under their own terms
(WebView2-license.txt). The page is its own source; the app's is in the source folder
(source\\tools\\sprites\\app\\build.bat builds it with the compiler that comes with Windows).
A fan project, not affiliated with or endorsed by SEGA.
"""

TRANSLATE = """Translation Editor, for PSIV Recomp {ver} and later
{line}

Translate Phantasy Star IV for PSIV Recomp, and play it in your language.

1. Windows: run TranslationEditor.exe (keep the .dll files beside it). It isn't code-signed, so Windows may say it
   protected your PC: More info, then Run anyway.
   macOS and Linux: open "Translation Editor.html" in your browser. It is the same page.
2. Press Open my ROM and pick your own Phantasy Star IV (USA) ROM, the same file PSIV Recomp plays. It is read on your
   machine and goes nowhere. None of the game is in here.
3. Type your translation beside each line. Your work is kept as you go.
4. Write your language's name and press Save to the game. It asks where the game's mods folder is the first time (the
   launcher's Mods page makes it when you open it). In the launcher: Mods, and switch yours on. It needs Text: Modern.
   From then on a running game shows each save a moment later. (In a browser: Export pack, and put it in a folder of
   its own in the mods folder.)
5. A language the game's font does not cover needs a font with it: put a .ttf, .otf or .ttc in the mod's folder.
6. To share it, export a pack. It holds your words only. Please don't share the game's own script.

Not translated yet: the settings, the launcher and the Journal.

How everything works: https://github.com/MotaviaWorks/PSIVRecomp/tree/main/tools/translate
Questions: https://discord.gg/YmgWfQGJAr

Free software under the GNU GPL v3.0 (LICENSE.txt); the three Microsoft files under their own terms
(WebView2-license.txt). The page is its own source; the app's is in the source folder
(source\\tools\\translate\\app\\build.bat builds it with the compiler that comes with Windows).
A fan project, not affiliated with or endorsed by SEGA.
"""

VOICE = """Voice Booth, for PSIV Recomp {ver} and later
{line}

Give Phantasy Star IV's characters your voice: read their lines, record a take for each, and send the takes in
for the voice pack. The game plays your takes too.

1. Windows: run VoiceBooth.exe (keep the .dll files beside it). It isn't code-signed, so Windows may say it
   protected your PC: More info, then Run anyway.
   macOS and Linux: open "Voice Booth.html" in your browser. It is the same page; the browser asks for the
   microphone the first time.
2. Press Open my ROM and pick your own Phantasy Star IV (USA) ROM, the same file PSIV Recomp plays. It is read on your
   machine and goes nowhere. None of the game is in here.
3. Write your name at the top. Pick a character, pick a line, press Record (or Space), read the box, press it again.
   Or drop in a file you recorded elsewhere. The newest take is the one that goes out; Use picks another.
   In battle a character has five moments (attack, hurt, casting, falling, victory): short sounds, several takes
   of each if you like.
4. Export my takes makes a .zip. Send that in (the MotaviaWorks Discord, #voice-acting). To hear it in your own
   game: the launcher, Mods, Audio, Add a music or voice pack, and pick the .zip: your takes play over the voice
   pack's placeholder lines wherever you have one. In the Windows app, Save to the game does that in one press
   (it asks where your PSIV Recomp is the first time).
5. Your takes are kept on this computer as you go, but the .zip is what lasts: export now and then.

The .zip holds your voice only: no sound or words of the game's. Everything else: press How a take works, at the
bottom of the booth.
Questions, and the cast list: https://discord.gg/YmgWfQGJAr

Free software under the GNU GPL v3.0 (LICENSE.txt); the three Microsoft files under their own terms
(WebView2-license.txt). The page is its own source; the app's is in the source folder
(source\\tools\\voice\\app\\build.bat builds it with the compiler that comes with Windows).
A fan project, not affiliated with or endorsed by SEGA.
"""

MUSIC = """Music Workshop, for PSIV Recomp {ver} and later
{line}

Your music in Phantasy Star IV: give any of the game's 52 songs a file of your own, and the port plays it
in the game, in battle, everywhere that song is heard.

1. Windows: run MusicWorkshop.exe (keep the .dll files beside it). It isn't code-signed, so Windows may say it
   protected your PC: More info, then Run anyway.
   macOS and Linux: open "Music Workshop.html" in your browser. It is the same page.
2. Drop your files on the workshop. A file named after the song it replaces finds its place by itself
   (8F.wav, "8F my battle theme.mp3", "meet them head-on (remix).flac"); otherwise pick the song at the left and
   drop the file on it. wav, mp3, flac, ogg and m4a all go in -- the pack carries WAVs, which is what the game reads.
3. Say where it loops. Game music goes round, and finding the seam is most of the work, so the waveform is an
   editor: click it to put the playhead there and play on from it, then press [ for where the song loops back to
   and ] for where it loops from. The wheel zooms in on the mouse, down to the samples themselves; the loop's own
   marks drag; playing goes round the loop as the game will play it. Hear the loop plays the seam with the blend
   the port uses. Match the game's level sets a gain so your song sits where the game's own music sits; nothing
   is re-rendered.
4. In the Windows app, Open my ROM once and Hear the game's plays the original of any song out of your own
   cartridge (the chip, or Algol: the chip remastered), to work against.
5. Export the pack makes a .zip. In the game's launcher: Mods, Audio, Add a music or voice pack, and pick it.
   (In the Windows app, Save to the game puts it straight in the game's music folder.) The Jukebox under Bonus
   Modes plays any song from your pack, and Settings > Music pack turns the whole thing on and off.

The .zip holds your music only: nothing of the game's is in this program. Everything else: press How a pack works,
at the top of the workshop.
Questions: https://discord.gg/YmgWfQGJAr

Free software under the GNU GPL v3.0 (LICENSE.txt); the three Microsoft files under their own terms
(WebView2-license.txt). The page is its own source; the app's is in the source folder
(source\\tools\\music\\app\\build.bat builds it with the compiler that comes with Windows).
A fan project, not affiliated with or endorsed by SEGA.
"""

EDITORS = [('sprites', 'Sprite Workshop', 'SpriteWorkshop.exe', SPRITES), ('translate', 'Translation Editor', 'TranslationEditor.exe', TRANSLATE),
           ('voice', 'Voice Booth', 'VoiceBooth.exe', VOICE), ('music', 'Music Workshop', 'MusicWorkshop.exe', MUSIC)]


def add_source(top, folder):
    """the app's own source as the repository has it, so the build script works from there as it is"""
    def put(rel):
        to = os.path.join(top, 'source', *rel.split('/'))
        os.makedirs(os.path.dirname(to), exist_ok=True)
        shutil.copyfile(os.path.join(ROOT, *rel.split('/')), to)
    put('tools/%s/index.html' % folder)
    for f in sorted(os.listdir(os.path.join(ROOT, 'tools', folder, 'app'))):
        put('tools/%s/app/%s' % (folder, f))
    put('tools/sprites/app/WebView2-license.txt')          # (the translation editor's build takes it from there too)


def main():
    if len(sys.argv) not in (3, 4) or (len(sys.argv) == 4 and sys.argv[3] not in ('sprites', 'translate', 'voice', 'music')):
        sys.exit(__doc__)
    web, out = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
    only = sys.argv[3] if len(sys.argv) == 4 else None
    ver = re.search(r'set\(PSIV_VERSION_BASE "([^"]+)"\)', open(os.path.join(ROOT, 'CMakeLists.txt'), encoding='utf-8').read()).group(1)
    os.makedirs(out, exist_ok=True)
    for folder, name, exe, words in EDITORS:
        if only and folder != only:
            continue
        with tempfile.TemporaryDirectory() as tmp:
            top = os.path.join(tmp, name)
            subprocess.run([os.path.join(ROOT, 'tools', folder, 'app', 'build.bat'), web, top], check=True, stdout=subprocess.DEVNULL)
            if not os.path.exists(os.path.join(top, exe)):
                sys.exit(f'{exe} was not built')
            shutil.copyfile(os.path.join(ROOT, 'tools', folder, 'index.html'), os.path.join(top, name + '.html'))
            title = words.split('\n', 1)[0].format(ver=ver, line='')
            with open(os.path.join(top, 'READ ME.txt'), 'w', encoding='utf-8', newline='\r\n') as f:
                f.write(words.format(ver=ver, line='=' * len(title)))
            with open(os.path.join(top, 'LICENSE.txt'), 'w', encoding='utf-8', newline='\r\n') as f:
                f.write(open(os.path.join(ROOT, 'LICENSE'), encoding='utf-8').read())
            add_source(top, folder)
            dest = os.path.join(out, f'{name.replace(" ", "-")}-{ver}.zip')
            with zipfile.ZipFile(dest, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
                for here, dirs, files in os.walk(top):
                    dirs.sort()
                    for f in sorted(files):
                        full = os.path.join(here, f)
                        z.write(full, name + '/' + os.path.relpath(full, top).replace(os.sep, '/'))
            print(f'{dest} ({os.path.getsize(dest) // 1024} KB)')


if __name__ == '__main__':
    sys.exit(main())
