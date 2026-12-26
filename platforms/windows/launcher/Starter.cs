using Microsoft.Win32;
using System;
using System.Collections.Generic;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace BrainTumblerMultiplayer
{
    // What BrainTumblerMultiplayer.exe does: start the game on its own multiplayer menu. Multiplayer settings live in
    // the game (docs/in-game-menu.md). There is no launcher window; docs/launcher-to-game.md lists where
    // each of its options went. Brain Tumbler's own updates include multiplayer, so nothing here looks
    // for one.
    static class Starter
    {
        public static string SettingsDir
        {
            get { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "BrainTumblerMultiplayer"); }
        }

        // braintumbler://menu just opens the multiplayer menu
        public static bool IsMenuLink(string link)
        {
            return string.Equals((link ?? "").Trim().TrimEnd('/'), "braintumbler://menu", StringComparison.OrdinalIgnoreCase);
        }

        // Gives an invite to the game when it's already running, instead of starting a second copy. The
        // game takes the file and deletes it (src/core/menu_settings.h). Null when no game is running,
        // empty once it took the invite, otherwise why it didn't.
        public static string GiveToRunningGame(string invite)
        {
            return GiveToRunningGame(invite, SettingsDir, IsGameRunning(), TimeSpan.FromSeconds(20));
        }

        public static bool IsGameRunning()
        {
            var found = System.Diagnostics.Process.GetProcessesByName("Psychonauts");
            foreach (var p in found) p.Dispose();
            return found.Length > 0;
        }

        public static string GiveToRunningGame(string invite, string dir, bool running, TimeSpan timeout)
        {
            if (!running) return null;
            var path = Path.Combine(dir, "join-request.txt");
            var temp = path + ".tmp";
            try
            {
                Directory.CreateDirectory(dir);
                File.WriteAllText(temp, invite.Trim() + "\n", new UTF8Encoding(false));
                File.Delete(path);
                File.Move(temp, path);
                // A level that's loading takes it once it's done
                var clock = System.Diagnostics.Stopwatch.StartNew();
                while (clock.Elapsed < timeout)
                {
                    if (!File.Exists(path)) return "";
                    Thread.Sleep(100);
                }
                File.Delete(path);
            }
            catch (Exception) { }
            return "Psychonauts is already running, but it didn't take the invite. Close the game, then open the invite again.";
        }

        // The invite Discord hands over when a friend pressed Join and Discord started multiplayer.
        // Null if none arrives in time.
        public static string WaitForDiscordInvite(TimeSpan timeout)
        {
            string invite = null;
            using (var got = new ManualResetEvent(false))
            {
                var listener = DiscordJoin.Start(i => { invite = i; try { got.Set(); } catch (ObjectDisposedException) { } });
                if (listener == null) return null;
                got.WaitOne(timeout);
                listener.Stop();
            }
            return invite;
        }

        public static void RegisterInviteLinks()
        {
            // braintumbler:// links open multiplayer for this Windows user, as the desktop file does on Linux
            // and the app's URL type on macOS. The link only ever becomes a --join invite.
            try
            {
                var exe = Application.ExecutablePath;
                using (var k = Registry.CurrentUser.CreateSubKey(@"Software\Classes\braintumbler"))
                {
                    k.SetValue("", "URL:Brain Tumbler invite");
                    k.SetValue("URL Protocol", "");
                    using (var icon = k.CreateSubKey("DefaultIcon")) icon.SetValue("", "\"" + exe + "\",0");
                    using (var cmd = k.CreateSubKey(@"shell\open\command"))
                        cmd.SetValue("", "\"" + exe + "\" --join \"%1\"");
                }
            }
            catch (Exception) { }
        }

        // The folder to play from. Asks when it isn't known, or when `ask` is set. Null when the player
        // closed the setup window without choosing.
        public static string GameDir(string given, bool ask)
        {
            var prefs = MultiplayerCore.LoadLauncherPrefs();
            string saved;
            prefs.TryGetValue("game_dir", out saved);
            var dir = GameFinder.Known(given, saved);
            if (dir == null || ask) dir = GameSetupForm.Choose(dir);
            if (dir != null && !string.Equals(saved, dir, StringComparison.OrdinalIgnoreCase))
            {
                prefs["game_dir"] = dir;
                MultiplayerCore.SaveLauncherPrefs(prefs);
            }
            return dir;
        }

        // Starts the game on its own multiplayer menu with the settings the launcher saved, so a
        // player who used the old launcher keeps their name and character. `joinInvite`
        // is a braintumbler:// link or invite the game joins once the menu loads. Returns why it couldn't
        // start, or null.
        public static string StartGame(string gameDir, string joinInvite)
        {
            var prefs = MultiplayerCore.LoadLauncherPrefs();
            Func<string, string> get = key => { string v; return prefs.TryGetValue(key, out v) ? (v ?? "").Trim() : ""; };

            // The old launcher's own server isn't used: a forgotten one hides everyone's games. The game
            // menu has the setting, and its saved choice wins.
            var server = "";
            try
            {
                var discover = Task.Run(() => MultiplayerCore.DefaultDirectory());
                if (discover.Wait(TimeSpan.FromSeconds(6))) server = (discover.Result ?? "").Trim();
            }
            catch (Exception) { }
            var hp = MultiplayerCore.ParseRelayHostPort(server.Length > 0 ? server : MultiplayerCore.CommunityDirectoryFallback, 27779)
                ?? MultiplayerCore.ParseRelayHostPort(MultiplayerCore.CommunityDirectoryFallback, 27779);

            var name = get("player_name");
            if (name.Length == 0 || !MultiplayerCore.ValidPublicName(name, 32)) name = "Raz";
            var opts = new LaunchOptions
            {
                GameDir = gameDir,
                Mode = "menu",
                Port = MultiplayerCore.GetValidPort(get("port"), 27777),
                PlayerName = name,
                Character = get("character").Length > 0 ? get("character") : "raz",
                Gamemode = get("gamemode").Length > 0 ? get("gamemode") : "freeroam",
                StartLevel = get("start_level").Length > 0 ? get("start_level") : "CAMA",
                SeekerStartMap = get("seeker_start_map").Length > 0 ? get("seeker_start_map") : "CAMA",
                KeepCutscenes = get("keep_cutscenes") != "0" &&
                    !string.Equals(get("keep_cutscenes"), "false", StringComparison.OrdinalIgnoreCase),
                FreeRoamOverride = get("free_roam_override") == "1",
                PublicListing = get("public_listing") != "0",
                PlayOnline = true, // the game menu's own choice wins once it has saved one
                ShowRadar = get("show_radar") != "0",
                CompactHud = get("compact_hud") == "1",
                // Keep My IP Private: on unless the launcher's toggle was turned off (relay-only.direct).
                // The game menu's own setting wins once it has saved one.
                RelayOnly = !File.Exists(Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BrainTumblerMultiplayer", "relay-only.direct")),
                DedicatedHost = false,   // Always-On Host is a Rule in the game menu now
                DedicatedServer = false, // that's BrainTumblerMultiplayer.exe --server (RunServer below)
                ServerName = MultiplayerCore.ValidPublicName(get("server_name"), 48) ? get("server_name") : "",
                RelayHost = hp.Item1,
                RelayPort = hp.Item2,
                JoinInvite = joinInvite ?? "",
            };
            try
            {
                MultiplayerCore.Launch(opts);
                return null;
            }
            catch (Exception ex)
            {
                return ex.Message;
            }
        }

        public static string DefaultServerFile { get { return Path.Combine(SettingsDir, "server.ini"); } }

        // The [server] settings the starter itself needs: game_dir and restart. The game reads the
        // rest, and writes the file if it's missing (apply_server_file in src/core/config.h).
        public static Dictionary<string, string> ReadServerFile(string path)
        {
            var found = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            try
            {
                var section = "";
                foreach (var raw in File.ReadAllLines(path))
                {
                    var line = raw.Trim();
                    if (line.Length == 0 || line[0] == ';' || line[0] == '#') continue;
                    if (line[0] == '[') { section = line.ToLowerInvariant(); continue; }
                    int eq = line.IndexOf('=');
                    if (eq > 0 && section == "[server]") found[line.Substring(0, eq).Trim()] = line.Substring(eq + 1).Trim();
                }
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
            return found;
        }

        public static bool RestartsServer(Dictionary<string, string> settings)
        {
            string value;
            if (!settings.TryGetValue("restart", out value)) return true;
            value = value.ToLowerInvariant();
            return !(value == "no" || value == "false" || value == "off" || value == "0");
        }

        // Runs the game as a dedicated server until it's closed, and starts it again after a crash.
        // Returns why it couldn't, or null.
        public static string RunServer(string gameDir, string file, Dictionary<string, string> settings)
        {
            try
            {
                int wait = 5;
                while (true)
                {
                    var clock = System.Diagnostics.Stopwatch.StartNew();
                    using (var game = MultiplayerCore.Launch(new LaunchOptions
                    {
                        GameDir = gameDir,
                        Mode = "host",
                        PlayerName = "Server",
                        DedicatedHost = true,
                        DedicatedServer = true,
                        ServerFile = Path.GetFullPath(file),
                    }))
                    {
                        game.WaitForExit();
                        if (game.ExitCode == 0 || !RestartsServer(settings)) return null;
                    }
                    if (clock.Elapsed > TimeSpan.FromMinutes(10)) wait = 5;
                    Thread.Sleep(TimeSpan.FromSeconds(wait));
                    wait = Math.Min(wait * 2, 120);
                }
            }
            catch (Exception ex)
            {
                return ex.Message;
            }
        }
    }
}
