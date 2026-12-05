// Voice Booth: the voice actors' page in a window of its own (the Edge web view Windows has). It remembers the ROM and
// the game's folder, lets the page record (the microphone is allowed without a prompt), saves the .zip of takes where
// the actor likes, and writes the takes straight into the game's voices/takes folder, where a running game reads them
// again by itself. The page is inside this program; it is served to the view at an address that exists only there,
// and nothing is fetched from the internet. (C# 5: Windows' own csc. As tools/sprites/app and tools/translate/app.)
using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Text;
using System.Text.RegularExpressions;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

[assembly: AssemblyTitle("Voice Booth")]
[assembly: AssemblyProduct("Voice Booth for PSIV Recomp")]
[assembly: AssemblyCompany("MotaviaWorks")]
[assembly: AssemblyCopyright("Copyright (C) 2026 MotaviaWorks. GPL-3.0.")]
[assembly: AssemblyVersion("0.8.0.0")]
[assembly: AssemblyInformationalVersion("0.8.0-beta")]

class Booth : Form {
    const string Home = "https://voice.invalid/";               // (.invalid: never a real site)
    readonly WebView2 view = new WebView2();
    // where it keeps its settings and the browser's storage (PSIV_BOOTH_HOME: another place, for tests; off the screen then)
    readonly string testHome = Environment.GetEnvironmentVariable("PSIV_BOOTH_HOME");
    readonly string dir;
    bool closing;
    readonly JavaScriptSerializer json = new JavaScriptSerializer { MaxJsonLength = int.MaxValue };
    string romPath = "", gamePath = "";

    string Ini { get { return Path.Combine(dir, "booth.ini"); } }
    void LoadIni() {
        if (!File.Exists(Ini)) return;
        foreach (var line in File.ReadAllLines(Ini)) {
            if (line.StartsWith("rom = ")) romPath = line.Substring(6).Trim();
            if (line.StartsWith("game = ")) gamePath = line.Substring(7).Trim();
        }
    }
    void SaveIni() { File.WriteAllLines(Ini, new[] { "rom = " + romPath, "game = " + gamePath }); }
    // in a folder of its own inside the game's: that game is the one meant, until another folder is picked
    void FindGame() {
        if (Directory.Exists(gamePath)) return;
        var at = new DirectoryInfo(Path.GetDirectoryName(Application.ExecutablePath));
        for (int up = 0; at != null && up < 2; at = at.Parent, up++)
            if (File.Exists(Path.Combine(at.FullName, "psiv.exe")) || File.Exists(Path.Combine(at.FullName, "psiv.ini"))) { gamePath = at.FullName; return; }
    }

    Booth() {
        dir = testHome ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "PSIV Voice Booth");
        Directory.CreateDirectory(dir);
        LoadIni();
        FindGame();
        // PSIV_BOOTH_TEST_SONG=8F: render that song out of the ROM and say where it went, without opening a window
        // (checking the music the way PSIV_BOOTH_HOME checks the rest)
        string test = Environment.GetEnvironmentVariable("PSIV_BOOTH_TEST_SONG");
        if (!string.IsNullOrEmpty(test)) {
            string got = Song(test.Trim().ToUpperInvariant());
            File.WriteAllText(Path.Combine(dir, "test-song.txt"),
                (got ?? "no song") + "\r\npsiv: " + (PsivExe() ?? "not found") + "\r\nrom: " + romPath + "\r\ngame: " + gamePath + "\r\n");
            Environment.Exit(got != null ? 0 : 1);
        }
        Text = "PSIV Recomp Voice Booth";
        BackColor = Color.FromArgb(11, 19, 56);
        ClientSize = new Size(1400, 880);
        MinimumSize = new Size(480, 480);
        if (testHome != null) { StartPosition = FormStartPosition.Manual; Location = new Point(-6000, 0); ShowInTaskbar = false; }
        else { StartPosition = FormStartPosition.CenterScreen; WindowState = FormWindowState.Maximized; }
        try { Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch (Exception) { }
        view.Dock = DockStyle.Fill;
        view.DefaultBackgroundColor = BackColor;
        Controls.Add(view);
        // the page keeps its takes in the view's own storage; closing gives it a moment to finish a write
        FormClosing += delegate(object s, FormClosingEventArgs e) {
            if (closing || view.CoreWebView2 == null) return;
            e.Cancel = true;
            closing = true;
            Hide();
            var t = new Timer { Interval = 500 };
            t.Tick += delegate { t.Stop(); Close(); };
            t.Start();
        };
        Load += async delegate {
            try {
                var env = await CoreWebView2Environment.CreateAsync(null, Path.Combine(dir, "view"));
                await view.EnsureCoreWebView2Async(env);
            } catch (Exception e) {
                MessageBox.Show(this, "The Edge web view could not be started:\n" + e.Message
                                + "\n\nIt is Microsoft's WebView2 Runtime, a part of Windows 11 and of most Windows 10s.", Text);
                Close();
                return;
            }
            var c = view.CoreWebView2;
            c.Settings.IsStatusBarEnabled = false;
            c.Settings.AreDevToolsEnabled = false;
            c.AddWebResourceRequestedFilter("*", CoreWebView2WebResourceContext.All);
            c.WebResourceRequested += delegate(object s, CoreWebView2WebResourceRequestedEventArgs a) { Serve(c, a); };
            c.NewWindowRequested += delegate(object s, CoreWebView2NewWindowRequestedEventArgs a) { a.Handled = true; };
            c.NavigationStarting += delegate(object s, CoreWebView2NavigationStartingEventArgs a) { if (!a.Uri.StartsWith(Home)) a.Cancel = true; };
            // the microphone is what this program is for: no prompt from a page at an address nobody knows
            c.PermissionRequested += delegate(object s, CoreWebView2PermissionRequestedEventArgs a) {
                a.State = a.PermissionKind == CoreWebView2PermissionKind.Microphone ? CoreWebView2PermissionState.Allow : CoreWebView2PermissionState.Deny;
            };
            c.WebMessageReceived += delegate(object s, CoreWebView2WebMessageReceivedEventArgs a) {
                string text = a.TryGetWebMessageAsString();
                BeginInvoke((Action)delegate { Message(text); });
            };
            c.Navigate(Home);
        };
    }

    static byte[] ReadAll(Stream s) {
        if (s == null) return new byte[0];
        using (var m = new MemoryStream()) { s.CopyTo(m); return m.ToArray(); }
    }
    static string Query(Uri u, string key) {
        foreach (var part in u.Query.TrimStart('?').Split('&')) {
            var kv = part.Split(new[] { '=' }, 2);
            if (kv.Length == 2 && kv[0] == key) return Uri.UnescapeDataString(kv[1].Replace('+', ' '));
        }
        return "";
    }

    void Serve(CoreWebView2 c, CoreWebView2WebResourceRequestedEventArgs a) {
        Uri uri = a.Request.Uri.StartsWith(Home) ? new Uri(a.Request.Uri) : null;
        string path = uri != null ? uri.AbsolutePath : null;
        Stream body = null;
        string type = "text/html; charset=utf-8";
        if (path == "/") body = Assembly.GetExecutingAssembly().GetManifestResourceStream("index.html");
        else if (path == "/rom" && File.Exists(romPath)) { body = new MemoryStream(File.ReadAllBytes(romPath)); type = "application/octet-stream"; }
        else if (path == "/export" && a.Request.Method == "POST") {
            // the .zip of takes, kept for a moment; then asked where it goes (a dialog can't open in here)
            byte[] zip = ReadAll(a.Request.Content);
            string name = Query(uri, "name");
            BeginInvoke((Action)delegate { Export(name, zip); });
            body = new MemoryStream(Encoding.UTF8.GetBytes("{\"words\":\"\"}")); type = "application/json; charset=utf-8";
        } else if (path == "/game" && a.Request.Method == "POST") {
            byte[] zip = ReadAll(a.Request.Content);
            string slug = Query(uri, "slug"), scenes = Query(uri, "scenes"), battle = Query(uri, "battle");
            BeginInvoke((Action)delegate { ToGame(slug, zip, scenes, battle); });
            body = new MemoryStream(Encoding.UTF8.GetBytes("{\"words\":\"\"}")); type = "application/json; charset=utf-8";
        } else if (path != null && Regex.IsMatch(path, @"^/music/[0-9A-Fa-f]{2}\.wav$")) {
            // the scene's song, out of the player's own ROM; the first time it is asked for takes about a second
            string song = Song(path.Substring(7, 2).ToUpperInvariant());
            if (song != null) { try { body = new MemoryStream(File.ReadAllBytes(song)); type = "audio/wav"; } catch (Exception) { body = null; } }
        } else if (path == null && (a.Request.Uri.StartsWith("data:") || a.Request.Uri.StartsWith("blob:"))) return;
        a.Response = body != null ? c.Environment.CreateWebResourceResponse(body, 200, "OK", "Content-Type: " + type)
                                  : c.Environment.CreateWebResourceResponse(null, 404, "Not here", "");
    }

    // ---- the game's own music, out of the player's own ROM: PSIV Recomp can play a song with no game around it
    // (psiv --headless --song ID --wav), so the booth has it render the one the scene wants and keeps it.
    const int MusicTicks = 2700;                                 // 45 s of it (the driver ticks 60 times a second)
    string MusicDir { get { return Path.Combine(dir, "music"); } }
    string PsivExe() {
        var tries = new List<string>();
        if (Directory.Exists(gamePath)) {
            tries.Add(Path.Combine(gamePath, "psiv.exe"));
            tries.Add(Path.Combine(gamePath, "build\\native-Release\\psiv.exe"));   // (a build of one's own)
        }
        var at = new DirectoryInfo(Path.GetDirectoryName(Application.ExecutablePath));
        for (int up = 0; at != null && up < 5; at = at.Parent, up++) {     // beside the booth, or anywhere above it
            tries.Add(Path.Combine(at.FullName, "psiv.exe"));
            tries.Add(Path.Combine(at.FullName, "build\\native-Release\\psiv.exe"));
        }
        foreach (var p in tries) if (File.Exists(p)) return p;
        return null;
    }
    // the song's file, rendered if this is the first time it is asked for; null if it cannot be
    string Song(string id) {
        int n;
        if (!int.TryParse(id, System.Globalization.NumberStyles.HexNumber, null, out n) || n < 0x81 || n > 0xB4) return null;   // the game's songs, and nothing else
        string file = Path.Combine(MusicDir, id + ".wav"), tmp = file + ".new";
        if (File.Exists(file) && new FileInfo(file).Length > 1024) return file;
        string exe = PsivExe();
        if (exe == null || !File.Exists(romPath)) return null;
        try {
            Directory.CreateDirectory(MusicDir);
            var psi = new System.Diagnostics.ProcessStartInfo(exe,
                "--headless --rom \"" + romPath + "\" --song " + id + " --frames " + MusicTicks + " --wav \"" + tmp + "\"");
            psi.UseShellExecute = false;
            psi.CreateNoWindow = true;
            psi.RedirectStandardOutput = true;
            psi.RedirectStandardError = true;
            psi.WorkingDirectory = MusicDir;                     // never the game's folder: its own settings and saves stay untouched
            using (var p = System.Diagnostics.Process.Start(psi)) {
                p.StandardOutput.ReadToEnd();
                p.StandardError.ReadToEnd();
                if (!p.WaitForExit(25000)) { try { p.Kill(); } catch (Exception) { } return null; }   // (it takes about a second)
            }
            if (File.Exists(tmp) && new FileInfo(tmp).Length > 1024) {
                if (File.Exists(file)) File.Delete(file);
                File.Move(tmp, file);
                Keep(12);                                    // a song is 9 MB of sound: the last dozen heard is plenty
                return file;
            }
        } catch (Exception) { }
        try { if (File.Exists(tmp)) File.Delete(tmp); } catch (Exception) { }
        return null;
    }

    // the songs rendered so far, newest kept: the booth is not a music folder
    void Keep(int many) {
        try {
            var files = new List<FileInfo>();
            foreach (var f in Directory.GetFiles(MusicDir, "*.wav")) files.Add(new FileInfo(f));
            files.Sort(delegate(FileInfo a, FileInfo b) { return b.LastWriteTimeUtc.CompareTo(a.LastWriteTimeUtc); });
            for (int i = many; i < files.Count; i++) try { files[i].Delete(); } catch (Exception) { }
        } catch (Exception) { }
    }

    void Tell(object o) { view.CoreWebView2.PostWebMessageAsString(json.Serialize(o)); }
    void Say(string words) { Tell(new { what = "say", words = words }); }

    void Message(string text) {
        var m = json.Deserialize<Dictionary<string, object>>(text);
        switch (m["what"] as string) {
            case "ready": if (File.Exists(romPath)) Tell(new { what = "rom" }); break;
            case "badrom": romPath = ""; SaveIni(); break;
            case "pickrom":
                using (var d = new OpenFileDialog { Title = "Your Phantasy Star IV (USA) ROM", Filter = "ROMs (*.bin;*.md;*.gen;*.smd)|*.bin;*.md;*.gen;*.smd|All files|*.*" })
                    if (d.ShowDialog(this) == DialogResult.OK) { romPath = d.FileName; SaveIni(); Tell(new { what = "rom" }); }
                break;
            case "folder": gamePath = ""; SaveIni(); PickGame(); break;
            case "pickgame":                                 // Hear it, with no game found to play the song
                if (PsivExe() == null) PickGame();
                Tell(new { what = "music", ok = PsivExe() != null });
                break;
        }
    }

    static bool Plain(string name, string pattern) { return name != null && Regex.IsMatch(name, pattern); }

    // the .zip of takes, where they like (in a test: into the test's own folder)
    void Export(string name, byte[] zip) {
        if (!Plain(name, @"^psiv-takes-[a-z0-9_-]{1,80}\.zip$") || zip.Length == 0) return;
        string to = testHome != null ? Path.Combine(testHome, name) : null;
        if (to == null)
            using (var d = new SaveFileDialog { Title = "Your takes", FileName = name, Filter = "Takes, zipped (*.zip)|*.zip" })
                if (d.ShowDialog(this) == DialogResult.OK) to = d.FileName;
        if (to == null) return;
        try { File.WriteAllBytes(to, zip); Say("Exported " + Path.GetFileName(to) + ": the one to send in, and the game plays it too (Mods, Audio)."); }
        catch (Exception e) { Say("That did not save: " + e.Message); }
    }

    bool PickGame() {
        using (var d = new FolderBrowserDialog { Description = "Your game's folder: the one with psiv.exe or psiv.ini and your saves in it." }) {
            if (Directory.Exists(gamePath)) d.SelectedPath = gamePath;
            if (d.ShowDialog(this) != DialogResult.OK) return false;
            string p = d.SelectedPath;
            if (!File.Exists(Path.Combine(p, "psiv.exe")) && !File.Exists(Path.Combine(p, "psiv.ini")) && !Directory.Exists(Path.Combine(p, "saves"))
                && MessageBox.Show(this, "There is no psiv.exe, psiv.ini or saves folder in\n" + p + "\n\nUse it all the same?", Text,
                                   MessageBoxButtons.OKCancel, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) != DialogResult.OK) return false;
            gamePath = p;
            SaveIni();
            return true;
        }
    }

    // the takes into the game's voices/takes/<name>: the .zip's files, each written beside the last copy and put in its
    // place; the index last, so the game, which reads the folder again when the index changes, never meets half of it.
    // Takes that are gone from the .zip go from the folder too
    void ToGame(string slug, byte[] zip, string scenes, string battle) {
        if (!Plain(slug, @"^[a-z0-9_-]{1,60}$") || zip.Length == 0) return;
        if (!Directory.Exists(gamePath) && !PickGame()) return;
        string prefix = "voices/takes/" + slug + "/", to = Path.Combine(gamePath, "voices", "takes", slug);
        try {
            var kept = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var index = new List<KeyValuePair<string, byte[]>>();
            Directory.CreateDirectory(to);
            using (var z = new ZipArchive(new MemoryStream(zip), ZipArchiveMode.Read)) {
                foreach (var e in z.Entries) {
                    string name = e.FullName.Replace('\\', '/');
                    if (!name.StartsWith(prefix)) continue;
                    string rel = name.Substring(prefix.Length);
                    if (!Plain(rel, @"^(?:(?:scenes|battle|narration)/)?[a-z0-9_.-]{1,120}\.(?:wav|txt)$") || rel.Contains("..")) throw new Exception("an odd file name: " + name);
                    byte[] data;
                    using (var s = e.Open()) data = ReadAll(s);
                    if (rel.EndsWith(".txt")) { index.Add(new KeyValuePair<string, byte[]>(rel, data)); continue; }
                    Put(Path.Combine(to, rel.Replace('/', Path.DirectorySeparatorChar)), data);
                    kept.Add(rel);
                }
            }
            foreach (var sub in new[] { "scenes", "battle", "narration" }) {
                string d = Path.Combine(to, sub);
                if (!Directory.Exists(d)) continue;
                foreach (var old in Directory.GetFiles(d, "*.wav"))
                    if (!kept.Contains(sub + "/" + Path.GetFileName(old))) File.Delete(old);
            }
            foreach (var f in index) Put(Path.Combine(to, f.Key), f.Value);
            Say("Saved to the game: " + scenes + (scenes == "1" ? " line" : " lines") + " and " + battle + (battle == "1" ? " take" : " takes")
                + " in battle. A running game plays them in a moment; else Mods, Audio shows them.");
        } catch (Exception e) { Say("That did not save: " + e.Message); }
    }

    static void Put(string path, byte[] data) {
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        File.WriteAllBytes(path + ".new", data);
        if (File.Exists(path)) File.Replace(path + ".new", path, null); else File.Move(path + ".new", path);
    }

    [STAThread]
    static void Main() {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        Application.Run(new Booth());
    }
}
