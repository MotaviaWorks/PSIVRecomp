"""The port's own words (its menus' labels, hints and descriptions) for the translation tools: read out of the sources,
so a new one is in the list the next time this is run.

    python port_words.py            writes them into index.html and psiv_translate.py (both hold them, between marks)
    python port_words.py --list     only prints them
    python port_words.py --lang     the menus' languages (the launcher's flag): lang/template.txt, every one of the
                                    words to translate, and runtime/ui_lang_data.h, the lang/<code>.txt files built in

An entry's id is P and the FNV-1a hash of the English words, so it stays the same wherever the words move to. A
translation of one with %d, %s ... must have the same ones in the same order (runtime/translate.c takes no other).
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SOURCES = [('Field menu and shops', 'fieldmenu.c'), ('Battle menus', 'battleui.c'), ('What techniques, skills and items do', 'battledesc.c'),
           ('Side panels', 'panels.c'), ('Macro templates', 'macros.c')]
# strings in those files that are no words on the screen
NOT = set("""text snprintf MACRO HUMAN PSIV_FIELDMENU_LOG PSIV_BUI_LOG party enemy full read size record display plain
record. in into""".split()) | {' (heal)', '%s.new', 'save %d %016llx '}
SKIP = re.compile(r'#include|getenv|fprintf\(|(?<!sn)printf\(|sscanf\(|aside\(|fopen|strn?cmp\(|strstr|SDL_Log|MSG_LOG')


def without_comments(t):
    out, i = [], 0
    while i < len(t):
        if t.startswith('/*', i):
            j = t.index('*/', i) + 2
            out.append('\n' * t.count('\n', i, j))
            i = j
        elif t[i] == "'" and i + 2 < len(t) and (t[i + 2] == "'" or t[i + 1] == '\\'):
            j = t.index("'", i + (3 if t[i + 1] == '\\' else 1)) + 1
            out.append(t[i:j])
            i = j
        elif t[i] == '"':
            j = i + 1
            while t[j] != '"':
                j += 2 if t[j] == '\\' else 1
            out.append(t[i:j + 1])
            i = j + 1
        else:
            out.append(t[i])
            i += 1
    return ''.join(out)


def unescape(s):
    raw = re.sub(r'\\x([0-9A-Fa-f]{2})', lambda m: chr(int(m[1], 16)), s)
    raw = raw.replace('\\"', '"').replace('\\n', '\n').replace('\\\\', '\\')
    try:
        return raw.encode('latin-1').decode('utf-8')
    except UnicodeError:
        return raw


def fnv(s):
    h = 0x811C9DC5
    for b in s.encode('utf-8'):
        h = (h ^ b) * 0x01000193 & 0xFFFFFFFF
    return h


# The launcher and its Settings (main_sdl.c): its words are among many strings that are none (paths, setting keys, the
# log's), so it is read more carefully -- not the settings' notes for psiv.ini, not the Jukebox's song titles (the
# game's songs by the names the disassembly gives them), nothing in a call that is no words on the screen
LAUNCHER = ('Launcher and Settings', 'main_sdl.c')
LAUNCHER_OUT = [(re.compile(r'static Setting settings\[\] = \{'), re.compile(r'#define NSETTINGS')),
                (re.compile(r'JUKEBOX_TITLES\[\] = \{'), re.compile(r'\};')),
                (re.compile(r'static const Lang LANGS\[\] = \{'), re.compile(r'^\};'))]   # (the languages' own names)
LAUNCHER_SKIP = re.compile(r'#include|getenv|fprintf\(|(?<!sn)printf\(|fopen|strn?cmp\(|strcasecmp\(|strstr|SDL_Log|'
                           r'setting\w*\(|save_setting|path_in_home|SDL_GlobDirectory|file_exists|SDL_LoadFile|SDL_SetHint|'
                           r'SDL_GetHint|MSG_LOG')
LAUNCHER_NOT = {'PSIV Recomp', 'Phantasy Star IV', 'out of memory', 'fatal error',
                'dug up', 'flown in', 'tipped over'}           # (the three openings, by the names --test-open-kind has for them)


def launcher_words(seen):
    lines = open(os.path.join(ROOT, 'runtime', LAUNCHER[1]), encoding='utf-8').read().split('\n')
    for a, b in LAUNCHER_OUT:                                  # (blanked, so the lines stay where they were)
        i = next(k for k, l in enumerate(lines) if a.search(l))
        j = next(k for k in range(i, len(lines)) if b.search(lines[k]))
        lines[i:j + 1] = [''] * (j + 1 - i)
    t = re.sub(r'"\s*\n\s*"', '', without_comments('\n'.join(lines)))
    out = []
    for line in t.split('\n'):
        if LAUNCHER_SKIP.search(line):
            continue
        for m in re.finditer(r'"((?:[^"\\]|\\.)*)"', line):
            s = unescape(m[1])
            bare = re.sub(r'%[-+ 0#]*\d*(?:\.\d+)?l*[a-zA-Z%]', '', s)
            if not re.search(r'[A-Za-z]{2}', bare) or s in seen or s in LAUNCHER_NOT:
                continue
            if re.fullmatch(r"[a-z0-9_.%/\-:+*?]+", s) or re.fullmatch(r"[^ ]*[/\\;][^ ]*", s) or re.fullmatch(r"[\w\-]*\.\w{2,4}", s) or s.startswith('/') or re.match('--[a-z]', s) or re.fullmatch(r'\w*_\w*', s):
                continue                                       # (a key, a value, a path, a file's ending, a command line, a name)
            seen.add(s)
            out.append((LAUNCHER[0], 'P%08X' % fnv(s), s))
    return out


def words():
    """[(heading, id, text)]"""
    out, seen = [], set()
    for heading, name in SOURCES:
        t = without_comments(open(os.path.join(ROOT, 'runtime', name), encoding='utf-8').read())
        t = re.sub(r'"\s*\n\s*"', '', t)                       # (a string over two lines is one)
        for line in t.split('\n'):
            if SKIP.search(line):
                if 'snprintf(' not in line or re.search('getenv|MSG_LOG', line):
                    continue
                line = line[line.rindex('snprintf('):]
            for m in re.finditer(r'"((?:[^"\\]|\\.)*)"', line):
                s = unescape(m[1])
                bare = re.sub(r'%[-+ 0#]*\d*(?:\.\d+)?l*[a-zA-Z%]', '', s)
                if not re.search(r'[A-Za-z]{2}', bare) or s in NOT or s in seen:
                    continue
                seen.add(s)
                out.append((heading, 'P%08X' % fnv(s), s))
    return out + launcher_words(seen)


# The menus' languages: lang/<code>.txt, a pack of P lines with each one's English in a note above its words. The
# launcher's flag picks one (runtime/main_sdl.c, LANGS); the files here are built into the program, and one of the
# player's own in the lang folder of the port's home takes the place of the one built in.
LANG_DIR = os.path.join(HERE, 'lang')
LANG_CODES = ['es', 'pt-BR', 'fr', 'ja', 'zh', 'ru']


def lang_entries(path):
    """{id: text} of a lang file (or any pack's P lines)"""
    out, id_, body = {}, None, []
    def close():
        if id_:
            text = '\n'.join(body).strip('\n')
            if text:
                out[id_] = text
    for raw in open(path, encoding='utf-8-sig').read().split('\n'):
        raw = raw.rstrip('\r')
        m = re.fullmatch(r'\[(P[0-9A-F]{8})\]\s*', raw)
        if m or re.fullmatch(r'\[(D\d\d\.[0-9A-F]{3}|T[0-9A-F]{6})\]\s*', raw):
            close()
            id_, body = (m[1] if m else None), []
        elif id_ and not raw.startswith('#'):
            body.append(raw)
    close()
    return out


def lang_text(w, language, tr, draft):
    """a lang file: every word, its English in a note, its translation (or nothing, where there is none yet)"""
    out = ['# PSIV Recomp translation pack: the menus in %s, for the launcher\'s flag.' % language,
           '# Each entry: the English in the note above it (a line that begins with #), the words under it. %d, %s ...',
           '# stay as they are, in the same order. An entry left empty stays English.']
    if draft:
        out.append('# A DRAFT, not yet read by a native speaker: corrections are welcome (tools/translate, the Port section).')
    out += ['format = 1', 'language = ' + language, '']
    heading = None
    for h, i, s in w:
        if h != heading:
            out += ['# ---- ' + h, '']
            heading = h
        out += ['[%s]' % i] + ['# ' + l for l in s.split('\n')] + [tr.get(i, ''), '']
    return '\n'.join(out)


def c_string(s):
    b = s.encode('utf-8')
    out, col = ['"'], 1
    for i, c in enumerate(b):
        if c == 0x0A:
            out.append('\\n"\n"')
        elif c in (0x22, 0x5C):
            out.append('\\' + chr(c))
        elif 0x20 <= c < 0x7F:
            out.append(chr(c))
        else:
            out.append('\\%03o' % c)                        # (octal: never runs into the letters after it)
    out.append('"')
    return ''.join(out)


def build_lang(w):
    os.makedirs(LANG_DIR, exist_ok=True)
    with open(os.path.join(LANG_DIR, 'template.txt'), 'w', encoding='utf-8', newline='\n') as f:
        f.write(lang_text(w, '(the language)', {}, False) + '\n')
    known = {i for _, i, _ in w}
    parts = []
    for code in LANG_CODES:
        p = os.path.join(LANG_DIR, code + '.txt')
        if not os.path.exists(p):
            continue
        tr = {i: t for i, t in lang_entries(p).items() if i in known}
        lang = re.search(r'^language\s*=\s*(.+?)\s*$', open(p, encoding='utf-8-sig').read(), re.M)
        body = 'language = %s\n\n' % (lang[1] if lang else code) + ''.join('[%s]\n%s\n' % (i, t) for i, t in sorted(tr.items()))
        parts.append((code, len(tr), body))
        print('%s: %d of %d' % (code, len(tr), len(w)))
    h = ['/* The menus\' languages built in (tools/translate/lang/<code>.txt; made by tools/translate/port_words.py --lang:',
         ' * not to be edited here). Each: P lines only, the notes left out. */',
         '#ifndef PSIV_UI_LANG_DATA_H', '#define PSIV_UI_LANG_DATA_H', '',
         'typedef struct { const char *code; int lines; const char *text; } UiLangData;',
         'static const UiLangData UI_LANG_DATA[] = {']
    for code, n, body in parts:
        h.append('    {"%s", %d,' % (code, n))
        for k in range(0, len(body), 2000):                   # (MSVC: no string literal over 16 KB, so in pieces)
            h.append('     ' + c_string(body[k:k + 2000]))
        h.append('    },')
    h += ['    {0, 0, 0}};', '', '#endif', '']
    with open(os.path.join(ROOT, 'runtime', 'ui_lang_data.h'), 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(h))


def main():
    w = words()
    if len({i for _, i, _ in w}) != len(w):
        sys.exit('two of them have the same hash')
    if '--lang' in sys.argv:
        build_lang(w)
        return
    if '--list' in sys.argv:
        sys.stdout.reconfigure(encoding='utf-8')
        for h, i, s in w:
            print(h, i, repr(s))
        print(len(w))
        return
    body = '\n'.join('%s|%s|%s' % (h, i, s.replace('\n', '\\n')) for h, i, s in w)
    for name, a, b in (('index.html', '<script id="portwords" type="text/plain">\n', '</script>'),
                       ('psiv_translate.py', 'PORT_WORDS = """\\\n', '"""')):
        p = os.path.join(HERE, name)
        t = open(p, encoding='utf-8', newline='').read()
        crlf = '\r\n' in t
        t = t.replace('\r\n', '\n')
        i = t.index(a) + len(a)
        j = t.index(b, i)
        mine = body.replace('\\', '\\\\') if name.endswith('.py') else body   # (the .py's is a string of Python's)
        t = t[:i] + mine + '\n' + t[j:]
        open(p, 'w', encoding='utf-8', newline='').write(t.replace('\n', '\r\n') if crlf else t)
    print(len(w), 'of the port\'s words')


if __name__ == '__main__':
    main()
