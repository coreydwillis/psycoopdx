using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;

namespace BrainTumblerMultiplayer
{
    sealed class LaunchOptions
    {
        public string GameDir = "";
        public string Mode = "host";
        public string HostIp = "127.0.0.1";
        public int Port = 27777;
        public string PlayerName = "Raz";
        public string Character = "raz";
        public string Gamemode = "freeroam";
        public string StartLevel = "CAMA";
        public bool SkipIntro = true;
        public bool KeepCutscenes = false;
        public string RelayHost = "";
        public int RelayPort = 27779;
        public string RoomCode = "";
        public string HostFingerprint = ""; // the game then joins only the host the invite came from
        public string JoinInvite = ""; // menu mode: an invite or braintumbler:// link the game joins once its menu loads
        public string ServerName = "";
        public bool RelayOnly;
        public bool DedicatedHost;
        public bool DedicatedServer;
        public string ServerFile = ""; // server.ini, which the game reads over everything else
        public bool PublicListing = true;
        public bool PlayOnline; // menu mode: Host starts online
        public string Password = "";
        public bool UnlockAllPowers = false;
        public bool UnlockAllItems = false;
        public bool PlayerCollision = false;
        public bool FriendlyFire = false;
        public int EnemyDamagePct = 100;
        public int EnemyHealthPct = 100;
        public int EnemySpeedPct = 100;
        public int GravityPct = 100;
        public int PlayerSpeedPct = 100;
        public int PlayerScalePct = 100;
        public bool OneHitKo = false;
        public bool RegenerateHealth = false;
        public bool UnlimitedLives = false;
        public bool UnlimitedAmmo = false;
        public bool FixKnownBugs = true;
        public bool EnemiesAttack = true;
        public bool AttackPassiveAnimals = true;
        public bool PeacefulAggressiveAnimals = false;
        public bool CoopRevive = true;
        public bool SharedHealing = true;
        public bool ShowRadar = true;
        public bool CompactHud = false;
        public bool HubWarpPortal = true;
        public bool ShowStoryIntro = true;
        public bool FreeRoamOverride = false;
        public string CoopSaveSlot = "";
        public int HideTimeSec = 20;
        public int RoundTimeSec = 180;
        public bool CaughtJoinSeekers = true;
        public int InitialSeekers = 1;
        public string SeekerStartMap = "CAMA";
        public int ScoreGoal = 200;
    }

    sealed class LobbyEntry
    {
        public string RoomCode = "";
        public string Ip = "";
        public int Port = 27777;
        public string Players = "1/16";
        public string Mode = "coop";
        public string Level = "CAMA";
        public string Host = "";
        public bool HasPassword;
        public string ServerName = "";
        public string RelayHost = "";
        public int RelayPort = 27779;
        public bool Joinable = true;
    }

    sealed class RelayQueryResult
    {
        public bool Reachable;
        public int LatencyMs;
        public int PublicRooms;
        public string Message = "";
        public List<LobbyEntry> Lobbies = new List<LobbyEntry>();
    }

    sealed class OnlineInvite
    {
        public string RoomCode = "";
        public string Host = "";
        public int Port = 27779;
        public string HostFingerprint = ""; // from an invite's #FINGERPRINT
    }

    static class MultiplayerCore
    {
        public const int DiscoveryPort = 27778;
        public const string CommunityDirectoryFallback = "2.31.227.157:27779";
        static readonly Random Rng = new Random();

        const string BUNDLED_NAMES = "nigger\nniggers\nnigga\nniggas\nfaggot\nfaggots\nkike\nchink\nspic\ntranny\nretard\nretarded\nwhite power\nwhite supremacy\nheil hitler\nsieg heil\ngas the jews\nkill all jews\nneo nazi\nkill yourself\nkillyourself\ngo die\nkys\ni will kill you\ni will rape you\nrape\nrapist\ndox you\nswat you\nfuck\nfucker\nfucking\nmotherfucker\nshit\nbullshit\nshithead\nasshole\nbitch\ncunt\ndickhead\ncock\npussy\nblowjob\nporn\npornhub\nhentai\nchild porn\nsend nudes\nbrain tumbler staff\nbrain tumbler admin\nofficial brain tumbler\nsteam support\nsend password\nfree steam keys\nnig ger\nn i g g e r\nnigg er\nnigguh\nnig guh\nfag got\nf a g g o t\nfa ggot\nwhite p o w e r\ns i e g heil";
        static readonly object filterLock = new object();
        static HashSet<string> blockedWords;
        static List<string> blockedPhrases;

        public static string AppDir { get { return AppDomain.CurrentDomain.BaseDirectory; } }

        public static string PrefsPath
        {
            get
            {
                return Path.Combine(
                    Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                    "BrainTumblerMultiplayer", "launcher_prefs.ini");
            }
        }

        public static Dictionary<string, string> LoadLauncherPrefs()
        {
            var dict = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            try
            {
                if (!File.Exists(PrefsPath)) return dict;
                foreach (var raw in File.ReadAllLines(PrefsPath, Encoding.UTF8))
                {
                    var line = raw.Trim();
                    if (line.Length == 0 || line.StartsWith("#") || line.StartsWith("[")) continue;
                    int eq = line.IndexOf('=');
                    if (eq <= 0) continue;
                    var k = line.Substring(0, eq).Trim();
                    var v = line.Substring(eq + 1).Trim();
                    if (k.Length > 0) dict[k] = v;
                }
            }
            catch (Exception) { }
            return dict;
        }

        public static void SaveLauncherPrefs(Dictionary<string, string> prefs)
        {
            if (prefs == null) return;
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(PrefsPath));
                var sb = new StringBuilder();
                sb.AppendLine("[launcher]");
                foreach (var kv in prefs)
                {
                    sb.Append(kv.Key).Append('=').AppendLine(SanitizeIniValue(kv.Value ?? "", 200));
                }
                File.WriteAllText(PrefsPath, sb.ToString(), new UTF8Encoding(false));
            }
            catch (Exception) { }
        }

        public static string UserConfigPath
        {
            get
            {
                var dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BrainTumblerMultiplayer");
                Directory.CreateDirectory(dir);
                return Path.Combine(dir, "launcher.json");
            }
        }

        // Discord settings a player set by hand, which the launcher has no switch for.
        internal static string KeptIniSettings(string iniPath)
        {
            var kept = new SortedDictionary<string, string>();
            try
            {
                foreach (var line in File.ReadAllLines(iniPath))
                {
                    var m = Regex.Match(line, @"^\s*(?:(discord_presence|discord_invites)\s*=\s*(true|false|1|0|yes|no|on|off)|(discord_app_id)\s*=\s*([0-9]{17,20}))\s*$", RegexOptions.IgnoreCase);
                    if (!m.Success) continue;
                    bool flag = m.Groups[1].Success;
                    kept[m.Groups[flag ? 1 : 3].Value.ToLowerInvariant()] = m.Groups[flag ? 2 : 4].Value.ToLowerInvariant();
                }
            }
            catch (IOException) { return ""; }
            catch (UnauthorizedAccessException) { return ""; }
            var text = "";
            foreach (var kv in kept) text += kv.Key + " = " + kv.Value + "\r\n";
            return text;
        }

        public static string SanitizeIniValue(string val, int maxLen = 64)
        {
            if (string.IsNullOrEmpty(val)) return "";
            var clean = Regex.Replace(val, @"[\x00-\x1F\x7F]", " ").Trim();
            if (clean.Length > maxLen) clean = clean.Substring(0, maxLen);
            return clean;
        }

        public static int GetValidPort(string raw, int fallback = 27777)
        {
            int p;
            if (!string.IsNullOrWhiteSpace(raw) && int.TryParse(raw.Trim(), out p) && p >= 1 && p <= 65535)
                return p;
            return fallback;
        }

        static int Clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

        public static bool IsValidGameDir(string dir)
        {
            return !string.IsNullOrWhiteSpace(dir) && File.Exists(Path.Combine(dir, "Psychonauts.exe"));
        }

        public static IDictionary<string, object> GetBrainTumblerConfig()
        {
            try
            {
                var cfg = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "BrainTumbler", "config.json");
                if (File.Exists(cfg))
                    return MiniJson.Parse(File.ReadAllText(cfg, Encoding.UTF8)) as IDictionary<string, object>;
            }
            catch (Exception) { }
            return null;
        }

        public static string GetLocalLanIp()
        {
            try
            {
                using (var sock = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp))
                {
                    sock.Connect("8.8.8.8", 80);
                    return ((IPEndPoint)sock.LocalEndPoint).Address.ToString();
                }
            }
            catch (Exception) { return "127.0.0.1"; }
        }

        public static string EncodeInviteCode(string ip, int port)
        {
            try
            {
                var addr = IPAddress.Parse(ip);
                var b = addr.GetAddressBytes();
                if (b.Length != 4) return "PSY-LOCAL";
                byte pHi = (byte)((port >> 8) & 0xFF);
                byte pLo = (byte)(port & 0xFF);
                return string.Format(CultureInfo.InvariantCulture, "PSY-{0:X2}{1:X2}-{2:X2}{3:X2}-{4:X2}{5:X2}", b[0], b[1], b[2], b[3], pHi, pLo);
            }
            catch (Exception) { return "PSY-LOCAL"; }
        }

        public static Tuple<string, int> DecodeInviteCode(string code)
        {
            if (string.IsNullOrWhiteSpace(code)) return null;
            var clean = Regex.Replace(code.Trim().ToUpperInvariant(), @"^PSY-", "");
            clean = Regex.Replace(clean, @"[-\s]+", "");
            if (!Regex.IsMatch(clean, "^[0-9A-F]{12}$")) return null;
            var ip = string.Format(CultureInfo.InvariantCulture, "{0}.{1}.{2}.{3}",
                Convert.ToInt32(clean.Substring(0, 2), 16),
                Convert.ToInt32(clean.Substring(2, 2), 16),
                Convert.ToInt32(clean.Substring(4, 2), 16),
                Convert.ToInt32(clean.Substring(6, 2), 16));
            int port = (Convert.ToInt32(clean.Substring(8, 2), 16) << 8) | Convert.ToInt32(clean.Substring(10, 2), 16);
            if (port < 1 || port > 65535) return null;
            return Tuple.Create(ip, port);
        }

        public static string NewRoomCode()
        {
            string[] prefixes = { "CAMP", "MIND", "VELV", "MILK", "PSI", "BRAIN", "ROCK", "LUNG", "CUBE", "VAULT" };
            return prefixes[Rng.Next(prefixes.Length)] + "-" + Rng.Next(100, 1000);
        }

        public static Tuple<string, int> ParseRelayHostPort(string raw, int defaultPort = 27779)
        {
            var s = (raw ?? "").Trim();
            if (string.IsNullOrEmpty(s)) return null;
            if (s.StartsWith("udp://", StringComparison.OrdinalIgnoreCase)) s = s.Substring(6).Trim();
            if (s.Contains("://") || s.Contains("/") || Regex.IsMatch(s, @"\s")) return null;
            string h = s;
            int p = defaultPort;
            var m = Regex.Match(s, @"^([^:]+):(\d+)$");
            if (m.Success)
            {
                h = m.Groups[1].Value.Trim();
                if (!int.TryParse(m.Groups[2].Value, out p) || p < 1 || p > 65535) return null;
            }
            else if (s.Contains(":"))
            {
                return null;
            }
            if (string.IsNullOrEmpty(h) || Regex.IsMatch(h, @"^\d+$") || h.Length > 253) return null;
            if (!Regex.IsMatch(h, @"^[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?(?:\.[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?)*$")) return null;
            return Tuple.Create(h, p);
        }

        public static string GetRelayError(string raw)
        {
            var s = (raw ?? "").Trim();
            if (string.IsNullOrEmpty(s)) return "Enter a custom PsyNet server address (e.g. relay.example.com:27779), or turn off Custom Server to use the Community Directory.";
            if (Regex.IsMatch(s, @"^\d+$")) return "'" + s + "' is a port number, not a server address. Include the hostname or IP (e.g. myserver.com:" + s + ").";
            return "Invalid relay address. Use hostname:port or IP:port (e.g. relay.example.com:27779).";
        }

        public static string DefaultDirectory()
        {
            try
            {
                var spec = Environment.GetEnvironmentVariable("BRAIN_TUMBLER_DIRECTORY");
                if (String.IsNullOrWhiteSpace(spec))
                {
                    ServicePointManager.SecurityProtocol |= (SecurityProtocolType)3072;
                    var request = WebRequest.CreateHttp("https://raw.githubusercontent.com/coreydwillis/brain-tumbler/main/deploy/psynet.txt");
                    request.Timeout = request.ReadWriteTimeout = 5000;
                    request.AllowAutoRedirect = false;
                    using (var response = request.GetResponse())
                    using (var reader = new StreamReader(response.GetResponseStream()))
                    {
                        var buffer = new char[265];
                        int n = reader.ReadBlock(buffer, 0, buffer.Length);
                        if (n == buffer.Length) return CommunityDirectoryFallback;
                        spec = new string(buffer, 0, n).Trim();
                    }
                }
                if (!string.IsNullOrWhiteSpace(spec))
                {
                    foreach (var rawLine in spec.Split('\n'))
                    {
                        var line = rawLine.Trim();
                        if (line.Length == 0 || line.StartsWith("#")) continue;
                        if (ParseRelayHostPort(line) != null) return line;
                    }
                }
                return CommunityDirectoryFallback;
            }
            catch (Exception) { return CommunityDirectoryFallback; }
        }

        public static bool IsRoomCode(string code)
        {
            return Regex.IsMatch(code ?? "", @"^(?![0-9]+$)[A-Za-z0-9_-]{2,32}$");
        }

        public static OnlineInvite ResolveOnlineInvite(string raw, string relay)
        {
            var invite = ParseOnlineInvite(raw);
            if (invite != null || !IsRoomCode(raw) || DecodeInviteCode(raw) != null ||
                string.Equals(raw, "localhost", StringComparison.OrdinalIgnoreCase)) return invite;
            return ParseOnlineInvite(raw + "@" + relay);
        }

        public static string ExtractShareInvite(string input)
        {
            const string prefix = "Join my Brain Tumbler room. Paste this in Join Game: ";
            return input.StartsWith(prefix, StringComparison.Ordinal) ? input.Substring(prefix.Length).Trim() : input;
        }

        // Splits "#FINGERPRINT" off an invite. The fingerprint is "" if absent or malformed.
        public static string SplitHostFingerprint(string raw, out string fingerprint)
        {
            fingerprint = "";
            var s = (raw ?? "").Trim();
            int hash = s.LastIndexOf('#');
            if (hash < 0) return s;
            var fp = s.Substring(hash + 1).Replace("-", "").Replace(" ", "").ToUpperInvariant();
            if (Regex.IsMatch(fp, "^[23456789ABCDEFGHJKLMNPQRSTUVWXYZ]{16}$")) fingerprint = fp;
            return s.Substring(0, hash).Trim();
        }

        // Room, server, host fingerprint and a 64-byte password in base64 all fit
        const int MaxInvite = 400;

        // An invite can end in #FINGERPRINT.PASSWORD. This drops the password, for text saved to a file.
        public static string WithoutInvitePassword(string invite)
        {
            var s = invite ?? "";
            int hash = s.LastIndexOf('#');
            int dot = hash < 0 ? -1 : s.IndexOf('.', hash);
            if (dot < 0) return s;
            return s.Substring(0, dot == hash + 1 ? hash : dot);
        }

        public static OnlineInvite ParseOnlineInvite(string raw)
        {
            if (string.IsNullOrWhiteSpace(raw) || raw.Length > MaxInvite || Regex.IsMatch(raw, @"[\x00-\x1F\x7F]"))
                return null;
            string fingerprint;
            var invite = ParseOnlineInviteCore(SplitHostFingerprint(raw, out fingerprint));
            if (invite != null) invite.HostFingerprint = fingerprint;
            return invite;
        }

        static OnlineInvite ParseOnlineInviteCore(string s)
        {
            if (s.StartsWith("braintumbler://", StringComparison.OrdinalIgnoreCase))
            {
                var rest = s.Substring(15).Trim();
                var m = Regex.Match(rest, @"^([^/]+)/([A-Za-z0-9_-]{2,32})/?$");
                if (m.Success)
                {
                    var hp = ParseRelayHostPort(m.Groups[1].Value, 27779);
                    var rc = m.Groups[2].Value;
                    if (hp != null && !Regex.IsMatch(rc, @"^\d+$"))
                        return new OnlineInvite { RoomCode = rc, Host = hp.Item1, Port = hp.Item2 };
                }
                return null;
            }
            var m2 = Regex.Match(s, @"^([A-Za-z0-9_-]{2,32})@(.+)$");
            if (m2.Success)
            {
                var rc = m2.Groups[1].Value;
                var hp = ParseRelayHostPort(m2.Groups[2].Value, 27779);
                if (hp != null && !Regex.IsMatch(rc, @"^\d+$"))
                    return new OnlineInvite { RoomCode = rc, Host = hp.Item1, Port = hp.Item2 };
            }
            return null;
        }

        public static bool ValidPublicName(string raw, int limit)
        {
            if (raw == null) return true;
            try { if (new UTF8Encoding(false, true).GetByteCount(raw) > limit) return false; }
            catch (EncoderFallbackException) { return false; }
            for (int index = 0; index < raw.Length; index++)
            {
                int cp = char.ConvertToUtf32(raw, index);
                if (cp >= 0x10000) index++;
                if (cp < 0x20 || (cp >= 0x7f && cp <= 0x9f) || cp == '|' ||
                    cp == 0xad || cp == 0x61c || cp == 0xfeff ||
                    (cp >= 0x200b && cp <= 0x200f) || (cp >= 0x2028 && cp <= 0x202e) ||
                    (cp >= 0x2060 && cp <= 0x206f) || (cp >= 0xe0000 && cp <= 0xe007f) ||
                    (cp >= 0xfdd0 && cp <= 0xfdef) || (cp & 0xffff) >= 0xfffe) return false;
            }
            return true;
        }

        static string NormalizeFilterText(string raw)
        {
            if (string.IsNullOrEmpty(raw)) return "";
            var narrow = new string(raw.Select(c => c >= '\uff01' && c <= '\uff5e' ? (char)(c - 0xfee0) : c).ToArray());
            var s = narrow.ToLowerInvariant().Replace('@', 'a').Replace('4', 'a').Replace('3', 'e')
                .Replace('1', 'i').Replace('0', 'o').Replace('$', 's').Replace('5', 's').Replace('7', 't');
            return Regex.Replace(s, @"[^a-z0-9]+", " ").Trim();
        }

        static void LoadNames(string text)
        {
            var words = new HashSet<string>(StringComparer.Ordinal);
            var phrases = new List<string>();
            foreach (var line in text.Split('\n'))
            {
                if (line.TrimStart().StartsWith("#")) continue;
                var norm = NormalizeFilterText(line);
                if (norm.Length < 2) continue;
                if (norm.Contains(" ")) phrases.Add(norm);
                else words.Add(norm);
            }
            if (words.Count + phrases.Count == 0) return;
            lock (filterLock)
            {
                blockedWords = words;
                blockedPhrases = phrases;
            }
        }

        static string NamesPath
        {
            get { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BrainTumblerMultiplayer", "names_v1.txt"); }
        }

        public static void RefreshNames()
        {
            try
            {
                var file = NamesPath;
                if (File.Exists(file) && (DateTime.UtcNow - File.GetLastWriteTimeUtc(file)).TotalDays < 7) return;
                ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
                var request = WebRequest.CreateHttp("https://raw.githubusercontent.com/coreydwillis/brain-tumbler/main/moderation/blocked-names.txt");
                request.Timeout = request.ReadWriteTimeout = 8000;
                request.AllowAutoRedirect = false;
                using (var response = (HttpWebResponse)request.GetResponse())
                using (var reader = new StreamReader(response.GetResponseStream(), Encoding.UTF8))
                {
                    if (response.StatusCode != HttpStatusCode.OK) return;
                    var buffer = new char[524289];
                    var count = reader.ReadBlock(buffer, 0, buffer.Length);
                    if (count == buffer.Length) return;
                    var text = new string(buffer, 0, count);
                    if (!text.StartsWith("# Brain Tumbler names v1", StringComparison.Ordinal)) return;
                    LoadNames(text);
                    Directory.CreateDirectory(Path.GetDirectoryName(file));
                    File.WriteAllText(file, text, Encoding.UTF8);
                }
            }
            catch (Exception) { } // Offline launches retain the cache or bundled names.
        }

        public static bool TestWordBlocked(string candidate)
        {
            if (string.IsNullOrWhiteSpace(candidate)) return false;
            HashSet<string> words;
            List<string> phrases;
            lock (filterLock)
            {
                if (blockedWords == null)
                {
                    LoadNames(BUNDLED_NAMES);
                    try { if (File.Exists(NamesPath)) LoadNames(File.ReadAllText(NamesPath)); }
                    catch (Exception) { }
                }
                words = blockedWords;
                phrases = blockedPhrases;
            }
            var n = NormalizeFilterText(candidate);
            if (string.IsNullOrEmpty(n)) return false;
            var padded = " " + n + " ";
            foreach (var ph in phrases)
                if (padded.Contains(" " + ph + " ")) return true;
            foreach (var tok in n.Split(' '))
                if (words.Contains(tok)) return true;
            var compact = n.Replace(" ", "");
            return compact.Length >= 4 && words.Contains(compact);
        }

        public static List<LobbyEntry> ScanLanLobbies(int timeoutMs = 1500)
        {
            var found = new Dictionary<string, LobbyEntry>(StringComparer.OrdinalIgnoreCase);
            var localLan = GetLocalLanIp();
            var m = Regex.Match(localLan, @"^(\d+\.\d+\.\d+)\.");
            var localSub = m.Success ? m.Groups[1].Value : "";
            try
            {
                using (var udp = new UdpClient())
                {
                    udp.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
                    udp.Client.Bind(new IPEndPoint(IPAddress.Any, DiscoveryPort));
                    udp.Client.ReceiveTimeout = 200;
                    var sw = Stopwatch.StartNew();
                    while (sw.ElapsedMilliseconds < timeoutMs)
                    {
                        try
                        {
                            var ep = new IPEndPoint(IPAddress.Any, 0);
                            var bytes = udp.Receive(ref ep);
                            var text = Encoding.UTF8.GetString(bytes);
                            if (!text.StartsWith("BRAINTUMBLER1|", StringComparison.Ordinal)) continue;
                            var parts = text.Split('|');
                            if (parts.Length < 7) continue;
                            var key = parts[6].Trim().ToLowerInvariant() + ":" + parts[1];
                            LobbyEntry prev;
                            found.TryGetValue(key, out prev);
                            var entry = ParseLanBeacon(text, ep.Address.ToString(), localSub, prev);
                            if (entry != null) found[key] = entry;
                        }
                        catch (SocketException) { }
                    }
                }
            }
            catch (Exception) { }
            return found.Values.ToList();
        }

        public static LobbyEntry ParseLanBeacon(string text, string senderIp, string localSub, LobbyEntry previous)
        {
            if (string.IsNullOrEmpty(text) || !text.StartsWith("BRAINTUMBLER1|", StringComparison.Ordinal)) return null;
            var parts = text.Split('|');
            if (parts.Length < 7) return null;
            int port;
            if (!int.TryParse(parts[1], out port) || port < 1 || port > 65535) return null;
            var chosenIp = senderIp;
            if (previous != null && previous.Ip != senderIp && !string.IsNullOrEmpty(localSub))
            {
                bool exSame = previous.Ip.StartsWith(localSub + ".");
                bool newSame = senderIp.StartsWith(localSub + ".");
                if (exSame && !newSame) chosenIp = previous.Ip;
            }
            bool hasPw = parts.Length >= 8 && parts[7].Trim() == "1";
            var sName = parts.Length >= 9 && !string.IsNullOrWhiteSpace(parts[8])
                ? SanitizeIniValue(parts[8], 48)
                : (SanitizeIniValue(parts[6], 32) + "'s Lobby");
            return new LobbyEntry
            {
                Ip = chosenIp,
                Port = port,
                Players = SanitizeIniValue(parts[2], 8) + "/" + SanitizeIniValue(parts[3], 8),
                Mode = SanitizeIniValue(parts[4], 24),
                Level = SanitizeIniValue(parts[5], 16),
                Host = SanitizeIniValue(parts[6], 32),
                HasPassword = hasPw,
                ServerName = sName,
                // Versions up to 2.0 don't send it, and use version 1.
                Joinable = (parts.Length >= 10 ? parts[9].Trim() : "1") == ProtocolVersion,
            };
        }

        public sealed class LanLobbyWatcher : IDisposable
        {
            readonly object gate = new object();
            readonly Dictionary<string, Tuple<LobbyEntry, long>> seen = new Dictionary<string, Tuple<LobbyEntry, long>>(StringComparer.OrdinalIgnoreCase);
            readonly Action<List<LobbyEntry>> onChanged;
            volatile bool running;
            UdpClient udp;
            System.Threading.Thread thread;

            public LanLobbyWatcher(Action<List<LobbyEntry>> onChanged)
            {
                this.onChanged = onChanged;
            }

            public void Start()
            {
                lock (gate)
                {
                    if (running) return;
                    running = true;
                }
                thread = new System.Threading.Thread(RunLoop) { IsBackground = true, Name = "MultiplayerLanWatcher" };
                thread.Start();
            }

            public List<LobbyEntry> Snapshot()
            {
                lock (gate)
                {
                    return seen.Values.Select(v => v.Item1).OrderBy(l => l.ServerName, StringComparer.OrdinalIgnoreCase).ToList();
                }
            }

            public void Stop()
            {
                UdpClient toClose;
                lock (gate)
                {
                    running = false;
                    toClose = udp;
                    udp = null;
                }
                if (toClose != null)
                {
                    try { toClose.Close(); } catch (Exception) { }
                }
            }

            public void Dispose() { Stop(); }

            static bool SameLobby(LobbyEntry a, LobbyEntry b)
            {
                if (a == null || b == null) return false;
                return a.Ip == b.Ip && a.Port == b.Port && a.Players == b.Players &&
                       a.Mode == b.Mode && a.Level == b.Level && a.Host == b.Host &&
                       a.HasPassword == b.HasPassword && a.ServerName == b.ServerName && a.Joinable == b.Joinable;
            }

            void RunLoop()
            {
                var localLan = GetLocalLanIp();
                var m = Regex.Match(localLan, @"^(\d+\.\d+\.\d+)\.");
                var localSub = m.Success ? m.Groups[1].Value : "";
                var clock = Stopwatch.StartNew();

                while (running)
                {
                    UdpClient client = null;
                    try
                    {
                        client = new UdpClient();
                        client.Client.SetSocketOption(SocketOptionLevel.Socket, SocketOptionName.ReuseAddress, true);
                        client.Client.Bind(new IPEndPoint(IPAddress.Any, DiscoveryPort));
                        client.Client.ReceiveTimeout = 250;
                        lock (gate) { udp = client; }

                        while (running)
                        {
                            bool changed = false;
                            try
                            {
                                var ep = new IPEndPoint(IPAddress.Any, 0);
                                var bytes = client.Receive(ref ep);
                                var text = Encoding.UTF8.GetString(bytes);
                                var parts = text.Split('|');
                                if (parts.Length >= 7 && text.StartsWith("BRAINTUMBLER1|", StringComparison.Ordinal))
                                {
                                    int port;
                                    if (int.TryParse(parts[1], out port) && port >= 1 && port <= 65535)
                                    {
                                        var key = parts[6].Trim().ToLowerInvariant() + ":" + port;
                                        lock (gate)
                                        {
                                            Tuple<LobbyEntry, long> prev;
                                            seen.TryGetValue(key, out prev);
                                            var entry = ParseLanBeacon(text, ep.Address.ToString(), localSub, prev != null ? prev.Item1 : null);
                                            if (entry != null)
                                            {
                                                if (prev == null || !SameLobby(prev.Item1, entry)) changed = true;
                                                seen[key] = Tuple.Create(entry, clock.ElapsedMilliseconds);
                                            }
                                        }
                                    }
                                }
                            }
                            catch (SocketException) { }
                            catch (ObjectDisposedException) { break; }

                            // Expire lobbies that stopped broadcasting (> 6s ago)
                            long nowMs = clock.ElapsedMilliseconds;
                            lock (gate)
                            {
                                var stale = seen.Where(kv => nowMs - kv.Value.Item2 > 6000).Select(kv => kv.Key).ToList();
                                foreach (var k in stale)
                                {
                                    seen.Remove(k);
                                    changed = true;
                                }
                            }

                            if (changed && running && onChanged != null)
                            {
                                onChanged(Snapshot());
                            }
                        }
                    }
                    catch (Exception)
                    {
                        if (!running) break;
                        System.Threading.Thread.Sleep(500);
                    }
                    finally
                    {
                        lock (gate) { if (udp == client) udp = null; }
                        if (client != null) { try { client.Close(); } catch (Exception) { } }
                    }
                }
            }
        }

        // PsyNet servers list several games. This is ours, with kProtocolVersion from src/net/packet.h.
        const string PsyNetGame = "psychonauts";
        const string ProtocolVersion = "4";

        static RelayQueryResult UnsupportedGame(Tuple<string, int> server)
        {
            return new RelayQueryResult { Message = server.Item1 + ":" + server.Item2 + " doesn't host Psychonauts rooms." };
        }

        public static RelayQueryResult PingRelayServer(string relaySpec)
        {
            var hp = ParseRelayHostPort(relaySpec, 27779);
            if (hp == null) return new RelayQueryResult { Message = GetRelayError(relaySpec) };
            try
            {
                using (var udp = new UdpClient())
                {
                    udp.Client.ReceiveTimeout = 1200;
                    var sw = Stopwatch.StartNew();
                    var req = Encoding.UTF8.GetBytes("PSYRELAY1|PING|" + PsyNetGame);
                    udp.Connect(hp.Item1, hp.Item2);
                    udp.Send(req, req.Length);
                    var ep = new IPEndPoint(IPAddress.Any, 0);
                    var bytes = udp.Receive(ref ep);
                    int ms = Math.Max(1, (int)sw.ElapsedMilliseconds);
                    var parts = Encoding.UTF8.GetString(bytes).Trim().Split('|');
                    if (parts.Length >= 2 && parts[0] == "PSYRELAY1" && parts[1] == "UNSUPPORTED_GAME") return UnsupportedGame(hp);
                    if (parts.Length >= 2 && parts[0] == "PSYRELAY1" && parts[1] == "PONG")
                    {
                        int pub = 0;
                        if (parts.Length >= 3) int.TryParse(parts[2], out pub);
                        var label = parts.Length >= 5 && !string.IsNullOrWhiteSpace(parts[4]) ? parts[4].Trim() + " - " : "";
                        var motd = parts.Length >= 6 && !string.IsNullOrWhiteSpace(parts[5]) ? " | " + parts[5].Trim() : "";
                        var noun = pub == 1 ? "public server" : "public servers";
                        return new RelayQueryResult
                        {
                            Reachable = true,
                            LatencyMs = ms,
                            PublicRooms = pub,
                            Message = label + "Online (" + ms + " ms) - " + pub + " " + noun + motd,
                        };
                    }
                    return new RelayQueryResult { Message = "Unexpected response from " + hp.Item1 + ":" + hp.Item2 + "." };
                }
            }
            catch (Exception)
            {
                return new RelayQueryResult { Message = "Could not reach PsyNet server (" + hp.Item1 + ":" + hp.Item2 + ")." };
            }
        }

        public static RelayQueryResult QueryRelayLobbies(string relaySpec)
        {
            var hp = ParseRelayHostPort(relaySpec, 27779);
            if (hp == null) return new RelayQueryResult { Message = GetRelayError(relaySpec) };
            var found = new Dictionary<string, LobbyEntry>(StringComparer.OrdinalIgnoreCase);
            bool reachable = false;
            int latencyMs = 0;
            try
            {
                using (var udp = new UdpClient())
                {
                    udp.Client.ReceiveTimeout = 350;
                    var sw = Stopwatch.StartNew();
                    var req = Encoding.UTF8.GetBytes("PSYRELAY1|LIST3|" + PsyNetGame);
                    bool answeredChallenge = false;
                    var strictUtf8 = new UTF8Encoding(false, true);
                    udp.Connect(hp.Item1, hp.Item2);
                    udp.Send(req, req.Length);
                    while (sw.ElapsedMilliseconds < 1200)
                    {
                        try
                        {
                            var ep = new IPEndPoint(IPAddress.Any, 0);
                            var bytes = udp.Receive(ref ep);
                            if (latencyMs == 0) latencyMs = Math.Max(1, (int)sw.ElapsedMilliseconds);
                            string response;
                            try { response = strictUtf8.GetString(bytes); }
                            catch (DecoderFallbackException) { continue; }
                            var parts = response.Split('|');
                            if (!answeredChallenge && parts.Length == 3 && parts[0] == "PSYRELAY1" &&
                                parts[1] == "LIST_CHALLENGE" && Regex.IsMatch(parts[2], @"\A[0-9]{1,20}-[0-9]{1,20}\z"))
                            {
                                var proof = Encoding.ASCII.GetBytes("PSYRELAY1|LIST3|" + PsyNetGame + "|" + parts[2]);
                                udp.Send(proof, proof.Length);
                                answeredChallenge = true;
                                continue;
                            }
                            if (parts.Length >= 2 && parts[0] == "PSYRELAY1" && parts[1] == "UNSUPPORTED_GAME") return UnsupportedGame(hp);
                            if (parts.Length >= 2 && parts[0] == "PSYRELAY1" && parts[1] == "LIST_END")
                            {
                                reachable = true;
                                break;
                            }
                            if (parts.Length >= 13 && parts[0] == "PSYRELAY1" && parts[1] == "LOBBY")
                            {
                                reachable = true;
                                int port;
                                if (!int.TryParse(parts[4], out port) || port < 1 || port > 65535) continue;
                                bool hasPw = parts[10] == "1";
                                var rawName = parts[11];
                                if (!IsRoomCode(parts[2]) || !ValidPublicName(parts[9], 32) ||
                                    !ValidPublicName(rawName, 48)) continue;
                                var hostName = parts[9].Trim();
                                var sName = string.IsNullOrWhiteSpace(rawName) ? (hostName + "'s Lobby") : rawName.Trim();
                                if (TestWordBlocked(sName) || TestWordBlocked(hostName)) continue;
                                found[parts[2]] = new LobbyEntry
                                {
                                    RoomCode = SanitizeIniValue(parts[2], 32),
                                    Ip = SanitizeIniValue(parts[3], 64),
                                    Port = port,
                                    Players = SanitizeIniValue(parts[5], 8) + "/" + SanitizeIniValue(parts[6], 8),
                                    Mode = SanitizeIniValue(parts[7], 24),
                                    Level = SanitizeIniValue(parts[8], 16),
                                    Host = hostName,
                                    HasPassword = hasPw,
                                    ServerName = sName,
                                    RelayHost = hp.Item1,
                                    RelayPort = hp.Item2,
                                    Joinable = parts[12] == ProtocolVersion,
                                };
                            }
                        }
                        catch (SocketException)
                        {
                            if (found.Count > 0) break;
                        }
                    }
                }
            }
            catch (Exception ex)
            {
                return new RelayQueryResult { Message = "Could not reach " + hp.Item1 + ":" + hp.Item2 + " (" + ex.Message + ")." };
            }
            // Same order every time, so rooms don't move when the list refreshes
            var list = found.Values.OrderBy(l => l.Host, StringComparer.OrdinalIgnoreCase).ThenBy(l => l.RoomCode, StringComparer.Ordinal).ToList();
            if (reachable)
            {
                var noun = list.Count == 1 ? "public server" : "public servers";
                return new RelayQueryResult
                {
                    Reachable = true,
                    LatencyMs = latencyMs,
                    PublicRooms = list.Count,
                    Lobbies = list,
                    Message = "Online (" + latencyMs + " ms) - " + list.Count + " " + noun,
                };
            }
            return new RelayQueryResult { Message = "Could not reach PsyNet server (" + hp.Item1 + ":" + hp.Item2 + "). Click Refresh to retry." };
        }

        static string Sha256File(string path)
        {
            using (var sha = SHA256.Create())
            using (var fs = File.OpenRead(path))
                return BitConverter.ToString(sha.ComputeHash(fs)).Replace("-", "").ToLowerInvariant();
        }

        static void ApplyInheritedProfileFixes(string gameDir, IDictionary<string, object> plCfg)
        {
            if (plCfg == null) return;
            var f = MiniJson.Dict(plCfg, "fixes");
            var globalUpdates = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            if (f == null || MiniJson.Bool(f, "uninvert_camera", true))
            {
                globalUpdates["InvertCamVert"] = "true";
                globalUpdates["InvertCamHoriz"] = "true";
                globalUpdates["InvertFPCam"] = "false";
            }
            if (f != null && MiniJson.Bool(f, "disable_smart_camera", false))
                globalUpdates["SmartCamera"] = "false";
            var inputUpdates = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            if (f == null || MiniJson.Bool(f, "fix_controller_spin", true))
            {
                inputUpdates["LookUp_Alt"] = "JoyRotY";
                inputUpdates["LookDown_Alt"] = "JoyRotY";
                inputUpdates["LookLeft_Alt"] = "JoyRotX";
                inputUpdates["LookRight_Alt"] = "JoyRotX";
            }
            if (globalUpdates.Count == 0 && inputUpdates.Count == 0) return;

            string[] roots =
            {
                Path.Combine(gameDir, "Profiles"),
                Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Psychonauts", "Profiles"),
            };
            foreach (var root in roots)
            {
                if (!Directory.Exists(root)) continue;
                foreach (var ini in Directory.EnumerateFiles(root, "*.ini", SearchOption.AllDirectories))
                {
                    var fn = Path.GetFileName(ini);
                    if (fn.Equals("DisplaySettings.ini", StringComparison.OrdinalIgnoreCase) || fn.Equals("psygraphics.ini", StringComparison.OrdinalIgnoreCase))
                        continue;
                    try
                    {
                        var raw = File.ReadAllText(ini, new UTF8Encoding(false));
                        var nl = raw.Contains("\r\n") ? "\r\n" : "\n";
                        var lines = raw.Replace("\r\n", "\n").Split('\n').ToList();
                        if (lines.Count > 0 && lines[lines.Count - 1] == "") lines.RemoveAt(lines.Count - 1);
                        var outLines = new List<string>();
                        var sec = "";
                        var doneG = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                        var doneI = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                        foreach (var line in lines)
                        {
                            var t = line.Trim();
                            if (t.StartsWith("[") && t.EndsWith("]"))
                            {
                                sec = t.Substring(1, t.Length - 2).Trim().ToLowerInvariant();
                                outLines.Add(line);
                                continue;
                            }
                            int eq = line.IndexOf('=');
                            if (eq > 0 && (sec == "global" || sec == "input"))
                            {
                                var k = line.Substring(0, eq).Trim();
                                var map = sec == "global" ? globalUpdates : inputUpdates;
                                var done = sec == "global" ? doneG : doneI;
                                string val;
                                if (map.TryGetValue(k, out val))
                                {
                                    if (done.Add(k))
                                        outLines.Add(k + "=" + val);
                                    continue;
                                }
                            }
                            outLines.Add(line);
                        }
                        var remG = globalUpdates.Where(kv => !doneG.Contains(kv.Key)).ToList();
                        if (remG.Count > 0)
                        {
                            outLines.Add("[Global]");
                            foreach (var kv in remG) outLines.Add(kv.Key + "=" + kv.Value);
                        }
                        var remI = inputUpdates.Where(kv => !doneI.Contains(kv.Key)).ToList();
                        if (remI.Count > 0)
                        {
                            outLines.Add("[Input]");
                            foreach (var kv in remI) outLines.Add(kv.Key + "=" + kv.Value);
                        }
                        var updated = string.Join(nl, outLines) + nl;
                        if (updated != raw) File.WriteAllText(ini, updated, new UTF8Encoding(false));
                    }
                    catch (Exception) { }
                }
            }
        }

        static void StageBundledMods(string srcDir, string dstDir)
        {
            Directory.CreateDirectory(dstDir);
            foreach (var file in Directory.GetFiles(srcDir))
            {
                var dstFile = Path.Combine(dstDir, Path.GetFileName(file));
                if (!File.Exists(dstFile))
                    File.Copy(file, dstFile, false);
            }
            foreach (var sub in Directory.GetDirectories(srcDir))
            {
                StageBundledMods(sub, Path.Combine(dstDir, Path.GetFileName(sub)));
            }
        }

        static Dictionary<string, string> BuildInheritedGraphicsEnv(IDictionary<string, object> eg)
        {
            var env = new Dictionary<string, string>(StringComparer.Ordinal);
            if (eg == null) return env;

            var lodRaw = (MiniJson.Str(eg, "lod_mode", "default") ?? "default").Trim().ToLowerInvariant();
            string lod = (lodRaw == "default" || lodRaw == "extended" || lodRaw == "ultra" || lodRaw == "max") ? lodRaw : "default";

            var fogRaw = (MiniJson.Str(eg, "fog_mode", "default") ?? "default").Trim().ToLowerInvariant();
            string fog = (fogRaw == "default" || fogRaw == "far" || fogRaw == "minimal" || fogRaw == "off") ? fogRaw : "default";

            double drawDist = Math.Max(1.0, Math.Min(4.0, MiniJson.Double(eg, "draw_distance_scale", 1.0)));

            int afRaw = MiniJson.Int(eg, "anisotropic_filtering", 0);
            int af = (afRaw == 0 || afRaw == 2 || afRaw == 4 || afRaw == 8 || afRaw == 16) ? afRaw : 0;

            int msaaRaw = MiniJson.Int(eg, "msaa_samples", 0);
            int msaa = (msaaRaw == 0 || msaaRaw == 2 || msaaRaw == 4 || msaaRaw == 8) ? msaaRaw : 0;

            double mipBias = Math.Max(-2.0, Math.Min(0.0, MiniJson.Double(eg, "texture_lod_bias", 0.0)));

            int fovRaw = MiniJson.Int(eg, "fov_override", 0);
            int fov = fovRaw == 0 ? 0 : Math.Max(60, Math.Min(120, fovRaw));

            double hudScale = Math.Max(0.5, Math.Min(1.0, MiniJson.Double(eg, "hud_scale", 1.0)));
            bool hudAspect = MiniJson.Bool(eg, "hud_fix_aspect", false);

            int blurRaw = MiniJson.Int(eg, "blur_quality", 1);
            int blurQ = (blurRaw == 1 || blurRaw == 2 || blurRaw == 4 || blurRaw == 8) ? blurRaw : 1;

            int shadowResRaw = MiniJson.Int(eg, "shadow_resolution", 1);
            int shadowRes = (shadowResRaw == 1 || shadowResRaw == 2 || shadowResRaw == 4 || shadowResRaw == 8) ? shadowResRaw : 1;

            double shadowDist = Math.Max(1.0, Math.Min(10.0, MiniJson.Double(eg, "shadow_distance_scale", 1.0)));
            bool a2c = MiniJson.Bool(eg, "alpha_to_coverage", false);
            bool trilinear = MiniJson.Bool(eg, "trilinear_filtering", false);
            bool noBloom = MiniJson.Bool(eg, "disable_bloom", false);
            bool noMotionBlur = MiniJson.Bool(eg, "disable_motion_blur", false);
            bool noVolFog = MiniJson.Bool(eg, "disable_volume_fog", false);
            bool noDistort = MiniJson.Bool(eg, "disable_screen_distortion", false);

            bool isDefault =
                lod == "default" && Math.Abs(drawDist - 1.0) < 0.001 && fog == "default" &&
                af == 0 && msaa == 0 && Math.Abs(mipBias) < 0.001 && fov == 0 &&
                Math.Abs(hudScale - 1.0) < 0.001 && !hudAspect && blurQ == 1 &&
                shadowRes == 1 && Math.Abs(shadowDist - 1.0) < 0.001 && !a2c &&
                !trilinear && !noBloom && !noMotionBlur && !noVolFog && !noDistort;
            if (isDefault) return env;

            env["PSY_GFX_LOD"] = lod;
            env["PSY_GFX_DRAW_DIST"] = drawDist.ToString("0.00", CultureInfo.InvariantCulture);
            env["PSY_GFX_FOG"] = fog;
            env["PSY_GFX_AF"] = af.ToString(CultureInfo.InvariantCulture);
            env["PSY_GFX_MSAA"] = msaa.ToString(CultureInfo.InvariantCulture);
            env["PSY_GFX_MIP_BIAS"] = mipBias.ToString("0.00", CultureInfo.InvariantCulture);
            env["PSY_GFX_FOV"] = fov.ToString(CultureInfo.InvariantCulture);
            env["PSY_GFX_HUD_SCALE"] = hudScale.ToString("0.00", CultureInfo.InvariantCulture);
            env["PSY_GFX_HUD_ASPECT"] = hudAspect ? "1" : "0";
            env["PSY_GFX_BLUR_QUALITY"] = blurQ.ToString(CultureInfo.InvariantCulture);
            env["PSY_GFX_SHADOW_RES"] = shadowRes.ToString(CultureInfo.InvariantCulture);
            env["PSY_GFX_SHADOW_DIST"] = shadowDist.ToString("0.00", CultureInfo.InvariantCulture);
            env["PSY_GFX_ALPHA_TO_COV"] = a2c ? "1" : "0";
            env["PSY_GFX_TRILINEAR"] = trilinear ? "1" : "0";
            env["PSY_GFX_NO_BLOOM"] = noBloom ? "1" : "0";
            env["PSY_GFX_NO_MOTION_BLUR"] = noMotionBlur ? "1" : "0";
            env["PSY_GFX_NO_VOLUME_FOG"] = noVolFog ? "1" : "0";
            env["PSY_GFX_NO_DISTORTION"] = noDistort ? "1" : "0";
            return env;
        }

        public static Process Launch(LaunchOptions opts)
        {
            var gameDir = (opts.GameDir ?? "").Trim();
            if (!IsValidGameDir(gameDir))
                throw new InvalidOperationException("Select a valid Psychonauts folder containing Psychonauts.exe.");

            var srcDll = Path.Combine(AppDir, "dinput8.dll");
            var dstDll = Path.Combine(gameDir, "dinput8.dll");
            bool samePath = File.Exists(srcDll) && File.Exists(dstDll) &&
                string.Equals(Path.GetFullPath(srcDll), Path.GetFullPath(dstDll), StringComparison.OrdinalIgnoreCase);
            bool identical = File.Exists(srcDll) && File.Exists(dstDll) && !samePath && Sha256File(srcDll) == Sha256File(dstDll);
            if (File.Exists(srcDll) && !samePath && !identical)
            {
                File.Copy(srcDll, dstDll, true);
                WindowsFiles.Unblock(dstDll);
            }
            else if (!File.Exists(dstDll))
            {
                throw new InvalidOperationException("dinput8.dll was not found next to BrainTumblerMultiplayer.exe or in the Psychonauts folder.");
            }

            // Stage bundled sample Lua mods recursively into <gameDir>\brain_tumbler_mods without deleting user mods.
            var srcMods = Path.Combine(AppDir, "mods");
            var dstMods = Path.Combine(gameDir, "brain_tumbler_mods");
            if (Directory.Exists(srcMods) &&
                !string.Equals(Path.GetFullPath(srcMods), Path.GetFullPath(dstMods), StringComparison.OrdinalIgnoreCase))
            {
                try
                {
                    StageBundledMods(srcMods, dstMods);
                }
                catch (Exception) { }
            }

            if (!ValidPublicName(opts.PlayerName, 32) || !ValidPublicName(opts.ServerName, 48))
                throw new InvalidOperationException("Use visible text without |. Player names allow 32 UTF-8 bytes and lobby names allow 48.");
            var pName = SanitizeIniValue(opts.PlayerName, 32);
            if (string.IsNullOrEmpty(pName)) pName = "Raz";
            var sName = SanitizeIniValue(opts.ServerName, 64).Replace('|', '-');
            var rCode = Regex.Replace(opts.RoomCode ?? "", @"[^A-Za-z0-9_-]", "");

            if (TestWordBlocked(pName) || TestWordBlocked(sName) || TestWordBlocked(rCode))
                throw new InvalidOperationException("Player Name, Server Name, or Room Code contains blocked language. Please choose a different name.");

            var normalizedMode = SanitizeIniValue(opts.Mode, 16).ToLowerInvariant();
            if (normalizedMode == "join") normalizedMode = "client";
            var iniLines = new[]
            {
                "[multiplayer]",
                "mode = " + normalizedMode,
                "host = " + SanitizeIniValue(opts.HostIp, 64),
                "port = " + Clamp(opts.Port, 1, 65535),
                "name = " + pName,
                "character = " + SanitizeIniValue(opts.Character, 32),
                "gamemode = " + SanitizeIniValue(opts.Gamemode, 32),
                "skip_intro = " + (opts.SkipIntro ? "true" : "false"),
                "keep_cutscenes = " + (opts.KeepCutscenes ? "true" : "false"),
                "start_level = " + SanitizeIniValue(opts.StartLevel, 16),
                "relay_host = " + SanitizeIniValue(opts.RelayHost, 64),
                "relay_port = " + Clamp(opts.RelayPort, 1, 65535),
                "room_code = " + rCode,
                "host_fingerprint = " + Regex.Replace(opts.HostFingerprint ?? "", @"[^A-Za-z0-9]", ""),
                "join = " + SanitizeIniValue(WithoutInvitePassword(ExtractShareInvite(opts.JoinInvite ?? "")), MaxInvite),
                "server_name = " + sName,
                "public_listing = " + (opts.PublicListing ? "true" : "false"),
                "play_online = " + (opts.PlayOnline ? "true" : "false"),
                "dedicated_host = " + (opts.DedicatedHost ? "1" : "0"),
                "dedicated_server = " + (opts.DedicatedServer ? "1" : "0"),
                "server_console = ", // only brain-tumbler-server (Linux) uses a console folder
                "unlock_all_powers = " + (opts.UnlockAllPowers ? "true" : "false"),
                "unlock_all_items = " + (opts.UnlockAllItems ? "true" : "false"),
                "player_collision = " + (opts.PlayerCollision ? "true" : "false"),
                "friendly_fire = " + (opts.FriendlyFire ? "true" : "false"),
                "enemy_damage_pct = " + Clamp(opts.EnemyDamagePct, 0, 400),
                "enemy_health_pct = " + Clamp(opts.EnemyHealthPct, 50, 500),
                "enemy_speed_pct = " + Clamp(opts.EnemySpeedPct, 50, 250),
                "gravity_pct = " + Clamp(opts.GravityPct, 25, 200),
                "player_speed_pct = " + Clamp(opts.PlayerSpeedPct, 50, 250),
                "player_scale_pct = " + Clamp(opts.PlayerScalePct, 50, 175),
                "one_hit_ko = " + (opts.OneHitKo ? "true" : "false"),
                "regenerate_health = " + (opts.RegenerateHealth ? "true" : "false"),
                "unlimited_lives = " + (opts.UnlimitedLives ? "true" : "false"),
                "unlimited_ammo = " + (opts.UnlimitedAmmo ? "true" : "false"),
                "fix_known_bugs = " + (opts.FixKnownBugs ? "true" : "false"),
                "coop_revive = " + (opts.CoopRevive ? "true" : "false"),
                "shared_healing = " + (opts.SharedHealing ? "true" : "false"),
                "show_radar = " + (opts.ShowRadar ? "true" : "false"),
                "compact_hud = " + (opts.CompactHud ? "true" : "false"),
                "hub_warp_portal = " + (opts.HubWarpPortal ? "true" : "false"),
                "show_story_intro = " + (opts.ShowStoryIntro ? "true" : "false"),
                "free_roam_override = " + (opts.FreeRoamOverride ? "true" : "false"),
                "coop_save_slot = " + Regex.Replace((opts.CoopSaveSlot ?? "").ToLowerInvariant(), @"[^a-z0-9_-]", ""),
                "hide_time_sec = " + Clamp(opts.HideTimeSec, 5, 120),
                "round_time_sec = " + Clamp(opts.RoundTimeSec, 30, 600),
                "caught_join_seekers = " + (opts.CaughtJoinSeekers ? "true" : "false"),
                "initial_seekers = " + Clamp(opts.InitialSeekers, 1, 3),
                "seeker_start_map = " + SanitizeIniValue(opts.SeekerStartMap, 16),
                "score_goal = " + Clamp(opts.ScoreGoal, 50, 1000),
            };
            // The game treats these as the player's choice when they're written, and otherwise uses the
            // mode's defaults (Free-Roam is peaceful). So only write the ones that differ from normal.
            var worldRules = (opts.EnemiesAttack ? "" : "enemies_attack = false\r\n")
                + (opts.AttackPassiveAnimals ? "" : "attack_passive_animals = false\r\n")
                + (opts.PeacefulAggressiveAnimals ? "peaceful_aggressive_animals = true\r\n" : "");
            var iniPath = Path.Combine(gameDir, "brain-tumbler.ini");
            File.WriteAllText(iniPath, string.Join("\r\n", iniLines) + "\r\n" + worldRules + KeptIniSettings(iniPath), new UTF8Encoding(false));

            var psi = new ProcessStartInfo
            {
                FileName = Path.Combine(gameDir, "Psychonauts.exe"),
                WorkingDirectory = gameDir,
                UseShellExecute = false,
            };

            var plCfg = GetBrainTumblerConfig();
            bool limitCpu = false;
            // Override any RUNASADMIN AppCompatFlags\Layers entry written by GOG's offline installer
            // so Psychonauts.exe launches as the standard user without ERROR_ELEVATION_REQUIRED (740).
            var layers = new List<string> { "RunAsInvoker" };
            if (plCfg != null)
            {
                ApplyInheritedProfileFixes(gameDir, plCfg);
                var extra = (MiniJson.Str(plCfg, "extra_args", "") ?? "").Trim();
                if (!string.IsNullOrEmpty(extra)) psi.Arguments = extra;
                var eg = MiniJson.Dict(plCfg, "enhanced_graphics");
                foreach (var kv in BuildInheritedGraphicsEnv(eg))
                {
                    psi.EnvironmentVariables[kv.Key] = kv.Value;
                }
                var fixes = MiniJson.Dict(plCfg, "fixes");
                bool uninv = fixes == null || MiniJson.Bool(fixes, "uninvert_camera", true);
                bool noSmart = fixes != null && MiniJson.Bool(fixes, "disable_smart_camera", false);
                bool hiDpi = fixes == null || MiniJson.Bool(fixes, "windows_high_dpi_fix", true);
                bool xpCompat = fixes != null && MiniJson.Bool(fixes, "windows_compat_mode", false);
                limitCpu = fixes != null && MiniJson.Bool(fixes, "windows_limit_cpu_cores", false);

                psi.EnvironmentVariables["BRAIN_TUMBLER_UNINVERT_CAMERA"] = uninv ? "1" : "0";
                psi.EnvironmentVariables["BRAIN_TUMBLER_DISABLE_SMART_CAMERA"] = noSmart ? "1" : "0";
                if (hiDpi) layers.Add("HIGHDPIAWARE");
                if (xpCompat) layers.Add("WINXPSP3");
            }
            psi.EnvironmentVariables["__COMPAT_LAYER"] = string.Join(" ", layers);

            // Password is passed ONLY via environment variable so plaintext is never written to brain-tumbler.ini.
            psi.EnvironmentVariables["BRAIN_TUMBLER_MULTIPLAYER"] = "1";
            if (opts.RelayOnly) psi.EnvironmentVariables["BRAIN_TUMBLER_RELAY_ONLY"] = "1";
            if (opts.DedicatedHost) psi.EnvironmentVariables["BRAIN_TUMBLER_DEDICATED_HOST"] = "1";
            if (opts.DedicatedServer) psi.EnvironmentVariables["BRAIN_TUMBLER_DEDICATED_SERVER"] = "1";
            psi.EnvironmentVariables["BRAIN_TUMBLER_SERVER_FILE"] = opts.ServerFile ?? "";
            psi.EnvironmentVariables["BRAIN_TUMBLER_PASSWORD"] = SanitizeIniValue(opts.Password, 64);
            // An invite can carry the password too, so the file gets it without one
            psi.EnvironmentVariables["BRAIN_TUMBLER_JOIN"] = SanitizeIniValue(ExtractShareInvite(opts.JoinInvite ?? ""), MaxInvite);

            bool isSteam = gameDir.ToLowerInvariant().Contains("steamapps") ||
                File.Exists(Path.Combine(gameDir, "steam_api.dll")) ||
                File.Exists(Path.Combine(gameDir, "steam_appid.txt"));
            if (isSteam)
            {
                psi.EnvironmentVariables["SteamAppId"] = "3830";
                psi.EnvironmentVariables["SteamGameId"] = "3830";
            }

            var proc = Process.Start(psi);
            if (proc == null)
                throw new InvalidOperationException("Failed to start Psychonauts.exe.");
            if (limitCpu)
            {
                try { proc.ProcessorAffinity = (IntPtr)3; } catch (Exception) { }
            }
            return proc;
        }

        public static int RemoveModFromGameDir(string gameDir)
        {
            if (string.IsNullOrWhiteSpace(gameDir) || !Directory.Exists(gameDir)) return 0;
            int removed = 0;
            foreach (var name in new[] { "dinput8.dll", "brain-tumbler.ini", "brain-tumbler.log", "brain-tumbler-host.log", "brain-tumbler-client.log", "brain-tumbler-standby.log" })
            {
                var p = Path.Combine(gameDir, name);
                if (File.Exists(p))
                {
                    File.SetAttributes(p, FileAttributes.Normal);
                    File.Delete(p);
                    removed++;
                }
            }
            return removed;
        }
    }
}
