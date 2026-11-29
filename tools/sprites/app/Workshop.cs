// Sprite Workshop: the sprite editor's page in a window of its own (the Edge web view Windows has). It remembers the
// ROM and the mods folder, keeps the work in a file as it is drawn, and writes a mod straight into the mods folder,
// where a running game reads it again by itself. The page is inside this program; it is served to the view at an
// address that exists only there, and nothing is fetched from the internet. (C# 5: Windows' own csc.)
using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Reflection;
using System.Text.RegularExpressions;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

[assembly: AssemblyTitle("Sprite Workshop")]
[assembly: AssemblyProduct("Sprite Workshop for PSIV Recomp")]
[assembly: AssemblyCompany("MotaviaWorks")]
[assembly: AssemblyCopyright("Copyright (C) 2026 MotaviaWorks. GPL-3.0.")]
[assembly: AssemblyVersion("0.8.0.0")]
[assembly: AssemblyInformationalVersion("0.8.0-beta")]

class Workshop : Form {
    const string Home = "https://workshop.invalid/";           // (.invalid: never a real site)
    readonly WebView2 view = new WebView2();
    // where it keeps its settings and the work (PSIV_WORKSHOP_HOME: another place, for tests; off the screen then)
    readonly string testHome = Environment.GetEnvironmentVariable("PSIV_WORKSHOP_HOME");
    readonly string dir;
    bool closing;
    readonly JavaScriptSerializer json = new JavaScriptSerializer { MaxJsonLength = int.MaxValue };
    readonly HashSet<string> saved = new HashSet<string>(StringComparer.OrdinalIgnoreCase);   // the mods written since it was started
    string romPath = "", modsPath = "";

    string Work { get { return Path.Combine(dir, "work.json"); } }
    string Ini { get { return Path.Combine(dir, "workshop.ini"); } }
    void LoadIni() {
        if (!File.Exists(Ini)) return;
        foreach (var line in File.ReadAllLines(Ini)) {
            if (line.StartsWith("rom = ")) romPath = line.Substring(6).Trim();
            if (line.StartsWith("mods = ")) modsPath = line.Substring(7).Trim();
        }
    }
    void SaveIni() { File.WriteAllLines(Ini, new[] { "rom = " + romPath, "mods = " + modsPath }); }
    // in a folder of its own inside the game's: that game's mods are the ones meant, until another folder is picked
    void FindGame() {
        if (Directory.Exists(modsPath)) return;
        var up = Directory.GetParent(Path.GetDirectoryName(Application.ExecutablePath));
        if (up == null || !File.Exists(Path.Combine(up.FullName, "psiv.exe"))) return;
        try { modsPath = Directory.CreateDirectory(Path.Combine(up.FullName, "mods")).FullName; }
        catch (Exception) { }                                  // (not writable: the game keeps its things elsewhere; it asks)
    }

    Workshop() {
        dir = testHome ?? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "PSIV Sprite Workshop");
        Directory.CreateDirectory(dir);
        LoadIni();
        FindGame();
        Text = "Sprite Workshop";
        BackColor = Color.FromArgb(31, 97, 85);
        ClientSize = new Size(1500, 920);
        MinimumSize = new Size(1100, 720);
        if (testHome != null) { StartPosition = FormStartPosition.Manual; Location = new Point(-6000, 0); ShowInTaskbar = false; }
        else { StartPosition = FormStartPosition.CenterScreen; WindowState = FormWindowState.Maximized; }
        try { Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch (Exception) { }
        view.Dock = DockStyle.Fill;
        view.DefaultBackgroundColor = BackColor;
        Controls.Add(view);
        // the page sends the work a moment after the last change: closing waits that long for it
        FormClosing += delegate(object s, FormClosingEventArgs e) {
            if (closing || view.CoreWebView2 == null) return;
            e.Cancel = true;
            closing = true;
            Hide();
            var t = new Timer { Interval = 700 };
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
            c.WebMessageReceived += delegate(object s, CoreWebView2WebMessageReceivedEventArgs a) {
                string text = a.TryGetWebMessageAsString();
                BeginInvoke((Action)delegate { Message(text); });
            };
            c.Navigate(Home);
        };
    }

    void Serve(CoreWebView2 c, CoreWebView2WebResourceRequestedEventArgs a) {
        string path = a.Request.Uri.StartsWith(Home) ? new Uri(a.Request.Uri).AbsolutePath : null;
        Stream body = null;
        string type = "text/html; charset=utf-8";
        if (path == "/") body = Assembly.GetExecutingAssembly().GetManifestResourceStream("index.html");
        else if (path == "/rom" && File.Exists(romPath)) { body = new MemoryStream(File.ReadAllBytes(romPath)); type = "application/octet-stream"; }
        else if (path == "/work" && File.Exists(Work)) { body = new MemoryStream(File.ReadAllBytes(Work)); type = "application/json; charset=utf-8"; }
        else if (path == null && (a.Request.Uri.StartsWith("data:") || a.Request.Uri.StartsWith("blob:"))) return;
        a.Response = body != null ? c.Environment.CreateWebResourceResponse(body, 200, "OK", "Content-Type: " + type)
                                  : c.Environment.CreateWebResourceResponse(null, 404, "Not here", "");
    }

    void Tell(object o) { view.CoreWebView2.PostWebMessageAsString(json.Serialize(o)); }
    void Say(string words) { Tell(new { what = "say", words = words }); }

    void Message(string text) {
        var m = json.Deserialize<Dictionary<string, object>>(text);
        switch (m["what"] as string) {
            case "ready":
                if (File.Exists(romPath)) Tell(new { what = "rom" });
                if (Directory.Exists(modsPath)) Tell(new { what = "mods", path = modsPath });
                break;
            case "badrom": romPath = ""; SaveIni(); break;
            case "pickrom":
                using (var d = new OpenFileDialog { Title = "Your Phantasy Star IV (USA) ROM", Filter = "ROMs (*.bin;*.md;*.gen;*.smd)|*.bin;*.md;*.gen;*.smd|All files|*.*" })
                    if (d.ShowDialog(this) == DialogResult.OK) { romPath = d.FileName; SaveIni(); Tell(new { what = "rom" }); }
                break;
            case "save": SaveMod(m); break;
            case "keep": Keep((string)m["text"]); break;
            case "folder": PickMods(); break;
            case "file": SaveFile((string)m["name"], (string)m["data"]); break;
        }
    }

    // a zip or a PNG, where they like (in a test: into the test's own folder)
    void SaveFile(string name, string data) {
        var p = Regex.Match(name, @"^[a-z0-9_-]{1,120}\.(zip|png)$");
        if (!p.Success) return;
        string to = testHome != null ? Path.Combine(testHome, name) : null;
        if (to == null)
            using (var d = new SaveFileDialog { FileName = name, Filter = p.Groups[1].Value == "zip" ? "A mod, zipped (*.zip)|*.zip" : "A picture (*.png)|*.png" })
                if (d.ShowDialog(this) == DialogResult.OK) to = d.FileName;
        if (to == null) return;
        try { File.WriteAllBytes(to, Convert.FromBase64String(data)); Say("Saved " + Path.GetFileName(to)); }
        catch (Exception e) { Say("That did not save: " + e.Message); }
    }

    // the game's folder will do as well as the mods folder in it
    bool PickMods() {
        using (var d = new FolderBrowserDialog { Description = "Your game's folder: the one with psiv.exe or psiv.ini and your saves in it. (Its mods folder will do too.)" }) {
            if (Directory.Exists(modsPath)) d.SelectedPath = modsPath;
            if (d.ShowDialog(this) != DialogResult.OK) return false;
            string p = d.SelectedPath;
            if (File.Exists(Path.Combine(p, "psiv.exe")) || File.Exists(Path.Combine(p, "psiv.ini")) || Directory.Exists(Path.Combine(p, "mods")))
                p = Path.Combine(p, "mods");
            try { Directory.CreateDirectory(p); }
            catch (Exception e) { Say("That folder cannot be used: " + e.Message); return false; }
            modsPath = p;
            SaveIni();
            Tell(new { what = "mods", path = modsPath });
            return true;
        }
    }

    // the work as it is drawn: written beside the last copy, then put in its place, so a crash cannot leave half of it
    void Keep(string text) {
        try {
            File.WriteAllText(Work + ".new", text);
            if (File.Exists(Work)) File.Replace(Work + ".new", Work, Work + ".before"); else File.Move(Work + ".new", Work);
        } catch (Exception e) { Say("Your drawing could not be kept on disk (" + e.Message + "). Export a zip to be safe."); }
    }

    void SaveMod(Dictionary<string, object> m) {
        if (!Directory.Exists(modsPath) && !PickMods()) return;
        try {
            var files = new List<KeyValuePair<string, byte[]>>();
            string folder = null;
            foreach (Dictionary<string, object> f in (System.Collections.IEnumerable)m["files"]) {
                var p = Regex.Match((string)f["name"], @"^([a-z0-9_-]{1,80})/([a-z0-9_-]{1,80}\.(?:spr|txt))$");
                if (!p.Success || (folder != null && folder != p.Groups[1].Value)) throw new Exception("an odd file name: " + f["name"]);
                folder = p.Groups[1].Value;
                files.Add(new KeyValuePair<string, byte[]>(p.Groups[2].Value, Convert.FromBase64String((string)f["data"])));
            }
            string to = Path.Combine(modsPath, folder);
            bool there = Directory.Exists(to), again = saved.Contains(to);
            if (there && !again && MessageBox.Show(this, "There is already a mod in\n" + to + "\n\nReplace its sprite files with this one's?", Text,
                                                   MessageBoxButtons.OKCancel, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2) != DialogResult.OK) return;
            Directory.CreateDirectory(to);
            // each file written beside the last copy, then put in its place: the game, reading it, never meets half of one
            foreach (var f in files) {
                string file = Path.Combine(to, f.Key);
                File.WriteAllBytes(file + ".new", f.Value);
                if (File.Exists(file)) File.Replace(file + ".new", file, null); else File.Move(file + ".new", file);
            }
            foreach (var old in Directory.GetFiles(to, "*.spr"))
                if (!files.Exists(f => string.Equals(f.Key, Path.GetFileName(old), StringComparison.OrdinalIgnoreCase))) File.Delete(old);
            saved.Add(to);
            int n = files.Count - 1;
            Say(again ? "Saved to the game: " + n + (n == 1 ? " sprite file" : " sprite files")
                      : there ? "Saved! If “" + folder + "” is on, a running game shows it in a moment."
                              : "Saved! Switch “" + folder + "” on from the launcher’s Mods page.");
        } catch (Exception e) { Say("That did not save: " + e.Message); }
    }

    [STAThread]
    static void Main() {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        Application.Run(new Workshop());
    }
}
