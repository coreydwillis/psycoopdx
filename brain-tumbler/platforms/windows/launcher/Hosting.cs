using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;

namespace BrainTumbler
{
    // Every setting for hosting a multiplayer game. The game's Host menu keeps the last one in hosting.json,
    // and the Hosting tab reads and writes the same file. Exported ones use the same format
    // (docs/hosting-setups.md). The Linux launcher's core/hosting.py does the same.
    class HostingSetup
    {
        public string Mode = "freeroam", StartLevel = "CAMA", RoomName = "", Who = "anyone", RoomCode = "";
        public bool StoryCutscenes = true, InvitesIncludePassword;
        public int Port = 27777;
        public Dictionary<string, object> Rules = Hosting.NormalRules("freeroam");

        public HostingSetup Copy()
        {
            var copy = (HostingSetup)MemberwiseClone();
            copy.Rules = new Dictionary<string, object>(Rules);
            return copy;
        }

        // The story starts at camp unless all areas are unlocked, and Boss Rush picks its own
        public bool PicksWorld { get { return Mode == "coop" ? (bool)Rules["free_roam_override"] : Mode != "boss_rush"; } }

        // Rules nobody touched move to what's normal in the new mode
        public void SetMode(string mode)
        {
            foreach (var rule in Hosting.Rules)
                if (Equals(Rules[rule.Key], rule.NormalIn(Mode))) Rules[rule.Key] = rule.NormalIn(mode);
            Mode = mode;
        }
    }

    class HostingRule
    {
        public string Key, Label, Group, Help, Type;
        public object Normal, NormalInFreeRoam;
        public double Min, Max;
        public bool Whole;
        public List<KeyValuePair<object, string>> Choices = new List<KeyValuePair<object, string>>();
        public List<string> Modes; // null for all of them

        public bool IsSwitch { get { return Type == "switch"; } }
        public object NormalIn(string mode) { return mode == "freeroam" ? NormalInFreeRoam : Normal; }
        public bool AppliesTo(string mode) { return Modes == null || Modes.Contains(mode); }

        public bool Allows(object value)
        {
            if (IsSwitch) return value is bool;
            if (Type == "text") return value is string && Choices.Any(c => Equals(c.Key, value));
            return value is double && (double)value >= Min && (double)value <= Max && (!Whole || (double)value == Math.Floor((double)value));
        }
    }

    class HostingChoice
    {
        public string Id, Name, Help;
    }

    class HostingImport
    {
        public HostingSetup Setup;
        public string Password; // null when the file has none
        public List<string> Skipped = new List<string>(); // settings that aren't real ones, or can't have that value
    }

    static class Hosting
    {
        const string Format = "brain-tumbler-hosting";
        const int Version = 1, MaxFile = 64 * 1024;

        public static readonly List<HostingChoice> Modes, Worlds;
        public static readonly List<HostingRule> Rules;
        public static readonly List<HostingChoice> WhoCanJoin = new List<HostingChoice>
        {
            new HostingChoice { Id = "anyone", Name = "Anyone Online", Help = "Your room is in the public list" },
            new HostingChoice { Id = "friends", Name = "Friends I Invite", Help = "Online, but not in the public list" },
            new HostingChoice { Id = "network", Name = "My Network Only", Help = "People on the same network can find it" },
        };

        // hosting-options.json is made from the game's own rules, so the launcher has no list of its own
        static Hosting()
        {
            string text;
            using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("hosting-options.json"))
            using (var reader = new StreamReader(stream, Encoding.UTF8))
                text = reader.ReadToEnd();
            var options = (IDictionary<string, object>)MiniJson.Parse(text);
            Modes = Choices(options, "modes");
            Worlds = Choices(options, "worlds");
            Rules = new List<HostingRule>();
            foreach (IDictionary<string, object> r in MiniJson.List(options, "rules"))
            {
                var rule = new HostingRule
                {
                    Key = MiniJson.Str(r, "key"), Label = MiniJson.Str(r, "label"), Group = MiniJson.Str(r, "group"),
                    Help = MiniJson.Str(r, "help"), Type = MiniJson.Str(r, "type"), Normal = r["normal"],
                    NormalInFreeRoam = r.ContainsKey("normal_in_freeroam") ? r["normal_in_freeroam"] : r["normal"],
                    Min = MiniJson.Double(r, "min"), Max = MiniJson.Double(r, "max"), Whole = MiniJson.Bool(r, "whole"),
                };
                foreach (List<object> c in MiniJson.List(r, "choices"))
                    rule.Choices.Add(new KeyValuePair<object, string>(c[0], (string)c[1]));
                if (r.ContainsKey("modes")) rule.Modes = MiniJson.List(r, "modes").Cast<string>().ToList();
                Rules.Add(rule);
            }
        }

        static List<HostingChoice> Choices(IDictionary<string, object> options, string key)
        {
            return MiniJson.List(options, key).Cast<IDictionary<string, object>>().Select(o => new HostingChoice
            {
                Id = MiniJson.Str(o, "id"), Name = MiniJson.Str(o, "name"), Help = MiniJson.Str(o, "help", ""),
            }).ToList();
        }

        public static Dictionary<string, object> NormalRules(string mode)
        {
            return Rules.ToDictionary(r => r.Key, r => r.NormalIn(mode));
        }

        // The setup the game and the launcher share (src/core/menu_settings.h)
        public static string FilePath
        {
            get { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "BrainTumblerMultiplayer", "hosting.json"); }
        }

        public static bool ValidRoomCode(object value)
        {
            var text = value as string;
            return text != null && (text.Length == 0 || text.Length >= 4) && text.Length <= 32 &&
                text.All(c => (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_');
        }

        // The game keeps names in an ini file
        public static bool ValidRoomName(object value)
        {
            return ValidText(value, 48) && ((string)value).IndexOfAny("=#;[]".ToCharArray()) < 0;
        }

        public static bool ValidText(object value, int limit)
        {
            var text = value as string;
            return text != null && Encoding.UTF8.GetByteCount(text) <= limit && !text.Any(char.IsControl);
        }

        public static bool ValidPort(object value)
        {
            return value is double && (double)value >= 1024 && (double)value <= 65535 && (double)value == Math.Floor((double)value);
        }

        static bool ValidMode(object value)
        {
            var text = value as string;
            if (text == null) return false;
            if (text.StartsWith("mod_", StringComparison.Ordinal)) // from a Lua mod, which only the game knows about
                return text.Length <= 48 && text.All(c => (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-');
            return Modes.Any(m => m.Id == text);
        }

        // A rule the file doesn't have is normal, and anything else it doesn't have stays as in `current`.
        // Throws FormatException when none of it can be used.
        public static HostingImport Parse(string text, HostingSetup current)
        {
            IDictionary<string, object> data;
            try { data = MiniJson.Parse(text) as IDictionary<string, object>; }
            catch (Exception) { throw new FormatException("The file isn't JSON."); }
            if (data == null || !data.ContainsKey("format") || !Equals(data["format"], Format))
                throw new FormatException("The file isn't a hosting setup.");
            if (!data.ContainsKey("version") || !(data["version"] is double) || !((double)data["version"] >= 1))
                throw new FormatException("The hosting setup has no version.");
            if ((double)data["version"] > Version)
                throw new FormatException("The hosting setup is from a newer version. Update Brain Tumbler to use it.");

            var result = new HostingImport { Setup = current.Copy() };
            var setup = result.Setup;
            IDictionary<string, object> rules = null;
            foreach (var field in data)
            {
                var value = field.Value;
                bool ok = false;
                switch (field.Key)
                {
                    case "format": case "version": continue;
                    case "game_mode": if (ok = ValidMode(value)) setup.Mode = (string)value; break;
                    case "start_level": if (ok = Worlds.Any(w => Equals(w.Id, value))) setup.StartLevel = (string)value; break;
                    case "story_cutscenes": if (ok = value is bool) setup.StoryCutscenes = (bool)value; break;
                    case "room_name": if (ok = ValidRoomName(value)) setup.RoomName = (string)value; break;
                    case "who_can_join": if (ok = WhoCanJoin.Any(w => Equals(w.Id, value))) setup.Who = (string)value; break;
                    case "room_code": if (ok = ValidRoomCode(value)) setup.RoomCode = (string)value; break;
                    case "password": if (ok = ValidText(value, 64)) result.Password = (string)value; break;
                    case "invites_include_password": if (ok = value is bool) setup.InvitesIncludePassword = (bool)value; break;
                    case "port": if (ok = ValidPort(value)) setup.Port = (int)(double)value; break;
                    case "rules": rules = value as IDictionary<string, object>; ok = rules != null; break;
                }
                if (!ok) Skip(result, field.Key);
            }
            setup.Rules = NormalRules(setup.Mode);
            if (rules != null)
                foreach (var given in rules)
                {
                    var rule = Rules.FirstOrDefault(r => r.Key == given.Key);
                    if (rule != null && rule.Allows(given.Value)) setup.Rules[rule.Key] = given.Value;
                    else Skip(result, given.Key);
                }
            return result;
        }

        static void Skip(HostingImport result, string key)
        {
            var shown = new string(key.Select(c => char.IsControl(c) ? '?' : c).ToArray());
            result.Skipped.Add(shown.Length > 48 ? shown.Substring(0, 48) : shown);
        }

        public static HostingImport Read(string path, HostingSetup current)
        {
            using (var file = File.OpenRead(path))
            {
                if (file.Length > MaxFile) throw new FormatException("The file is too big to be a hosting setup.");
                using (var reader = new StreamReader(file, Encoding.UTF8)) return Parse(reader.ReadToEnd(), current);
            }
        }

        static Dictionary<string, object> Fields(HostingSetup setup, bool withRoomCode)
        {
            var data = new Dictionary<string, object>
            {
                { "format", Format }, { "version", Version }, { "game_mode", setup.Mode }, { "start_level", setup.StartLevel },
                { "story_cutscenes", setup.StoryCutscenes }, { "room_name", setup.RoomName }, { "who_can_join", setup.Who },
            };
            if (withRoomCode) data["room_code"] = setup.RoomCode;
            data["invites_include_password"] = setup.InvitesIncludePassword;
            data["port"] = setup.Port;
            data["rules"] = Rules.ToDictionary(r => r.Key, r => setup.Rules[r.Key]);
            return data;
        }

        // For a file the player chose. It has the password only when they asked for that.
        public static string ExportText(HostingSetup setup, string password, bool withRoomCode)
        {
            var data = Fields(setup, withRoomCode);
            if (!string.IsNullOrEmpty(password)) data["password"] = password;
            return MiniJson.Write(data);
        }

        // The setup used last, in the game or here
        public static HostingSetup Load()
        {
            try { return Read(FilePath, new HostingSetup()).Setup; }
            catch (Exception) { return new HostingSetup(); }
        }

        // Never with the password, which isn't kept anywhere
        public static void Save(HostingSetup setup)
        {
            Directory.CreateDirectory(Path.GetDirectoryName(FilePath));
            FileUtil.WriteAtomic(FilePath, new UTF8Encoding(false).GetBytes(MiniJson.Write(Fields(setup, true))));
        }
    }
}
