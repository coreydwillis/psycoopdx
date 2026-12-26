using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using Microsoft.Win32;

namespace BrainTumbler
{
    sealed class DisplaySettingsData
    {
        public int ScreenWidth = 1920;
        public int ScreenHeight = 1080;
        public bool Fullscreen = true;
        public bool VSync = false;
        public bool Fsaa = true;
        public bool Fsfx = true;
        public bool AdvancedShading = true;
        public bool Shadows = true;
        public double GammaCorrection = 1.0;
    }

    sealed class ModernizationFixesData
    {
        public bool UninvertCamera = true;
        public bool DisableSmartCamera = true;
        public bool FixControllerSpin = true;
        public bool WindowsHighDpiFix = true;
        public bool WindowsCompatMode = false;
        public bool WindowsLimitCpuCores = false;
        // Bugs in the original game's scripts, fixed while it runs (shared/tweaks/tweaks.lua)
        public bool FixRazLines = true;
        public bool FixBoydItems = true;
        public bool FixFredProps = true;
        public bool FixCleaverFire = true;
    }

    // Single-player options. The defaults are the original game.
    sealed class GameplayData
    {
        // Percentages of the original game. The choices are the same in multiplayer (shared/tweaks/options.json).
        public static readonly int[] DamageTakenChoices = { 0, 50, 100, 150, 200, 300, 400 };
        public static readonly int[] EnemyHealthChoices = { 50, 100, 150, 200, 300, 500 };
        public static readonly int[] EnemySpeedChoices = { 75, 100, 125, 150, 200 };
        public static readonly int[] GravityChoices = { 50, 75, 100, 150 };
        public static readonly int[] PlayerSpeedChoices = { 75, 100, 125, 150, 200 };
        public static readonly int[] PlayerSizeChoices = { 55, 75, 100, 135, 165 };

        public bool HostileCampAnimals = true;
        public bool ProtectAnimals = false;
        public bool EnemiesAttack = true;
        public int EnemyHealth = 100;
        public int EnemySpeed = 100;
        public bool OneHitKo = false;
        public int Gravity = 100;
        public int PlayerSpeed = 100;
        public int PlayerSize = 100;
        public int DamageTaken = 100;
        public bool RegenerateHealth = false;
        public bool UnlimitedLives = false;
        public bool UnlimitedAmmo = false;
        public bool UnlockPowers = false;
        public bool UnlockItems = false;

        // The PSY_TWEAKS value, which is empty when the game should run unchanged.
        // The names are the ones that shared/tweaks/tweaks.lua checks.
        public string TweakList(ModernizationFixesData fixes)
        {
            var on = new List<string>();
            if (!HostileCampAnimals) on.Add("peaceful_predators");
            if (ProtectAnimals) on.Add("protect_animals");
            if (!EnemiesAttack) on.Add("peaceful_enemies");
            if (OneHitKo) on.Add("one_hit_ko");
            if (DamageTaken != 100) on.Add("damage_" + DamageTaken);
            if (EnemyHealth != 100) on.Add("enemy_health_" + EnemyHealth);
            if (EnemySpeed != 100) on.Add("enemy_speed_" + EnemySpeed);
            if (Gravity != 100) on.Add("gravity_" + Gravity);
            if (PlayerSpeed != 100) on.Add("player_speed_" + PlayerSpeed);
            if (PlayerSize != 100) on.Add("player_size_" + PlayerSize);
            if (RegenerateHealth) on.Add("regenerate_health");
            if (UnlimitedLives) on.Add("unlimited_lives");
            if (UnlimitedAmmo) on.Add("unlimited_ammo");
            if (UnlockPowers) on.Add("unlock_powers");
            if (UnlockItems) on.Add("unlock_items");
            if (fixes.FixRazLines) on.Add("fix_raz_lines");
            if (fixes.FixBoydItems) on.Add("fix_boyd_items");
            if (fixes.FixFredProps) on.Add("fix_fred_props");
            if (fixes.FixCleaverFire) on.Add("fix_cleaver_fire");
            return string.Join(",", on);
        }

        public static int Percent(IDictionary<string, object> saved, string name, int[] choices)
        {
            var value = (int)MiniJson.Double(saved, name, 100);
            return choices.Contains(value) ? value : 100;
        }
    }

    sealed class ControlSettingsData
    {
        public bool ModernCamHoriz = true;
        public bool ModernCamVert = true;
        public bool InvertFpVert = false;
        public bool AutoCenterCamera = false;
        public bool AutoLevelCameraPitch = false;
        public bool EnableRumble = true;
        public double MouseSensitivity = 0.50;
        public double JoystickDeadzone = 0.15;
        public string ControllerPrompts = "auto";
        public bool ControllerHotplugFix = true;
        public bool ControllerSwapAbxy = false;
        public Dictionary<string, string> KeyboardBindings = new Dictionary<string, string>(LauncherCore.ModernKbPreset, StringComparer.OrdinalIgnoreCase);
        public Dictionary<string, string> GamepadBindings = new Dictionary<string, string>(LauncherCore.ModernGpPreset, StringComparer.OrdinalIgnoreCase);
    }

    sealed class EnhancedGraphicsData
    {
        public string LodMode = "default";
        public double DrawDistanceScale = 1.0;
        public string FogMode = "default";
        public int AnisotropicFiltering = 0;
        public int MsaaSamples = 0;
        public double TextureLodBias = 0.0;
        public int FovOverride = 0;
        public int BlurQuality = 1;
        public int ShadowResolution = 1;
        public bool AlphaToCoverage = false;
        public bool TrilinearFiltering = false;
        public bool NoBloom = false;
        public bool NoMotionBlur = false;

        // What new installs and Reset to Recommended use. The same on every platform.
        public static EnhancedGraphicsData Recommended()
        {
            return new EnhancedGraphicsData
            {
                LodMode = "max",
                DrawDistanceScale = 4.0,
                FogMode = "minimal",
                AnisotropicFiltering = 16,
                MsaaSamples = 8,
                FovOverride = 90,
                BlurQuality = 8,
                ShadowResolution = 8,
                AlphaToCoverage = true,
                TrilinearFiltering = true,
            };
        }

        public bool IsDefault
        {
            get
            {
                return LodMode == "default"
                    && Math.Abs(DrawDistanceScale - 1.0) < 0.01
                    && FogMode == "default"
                    && AnisotropicFiltering == 0
                    && MsaaSamples == 0
                    && Math.Abs(TextureLodBias) < 0.01
                    && FovOverride == 0
                    && BlurQuality == 1
                    && ShadowResolution == 1
                    && !AlphaToCoverage
                    && !TrilinearFiltering
                    && !NoBloom
                    && !NoMotionBlur;
            }
        }

        public Dictionary<string, string> BuildEnvVars()
        {
            return new Dictionary<string, string>
            {
                { "PSY_GFX_LOD", LodMode },
                { "PSY_GFX_DRAW_DIST", DrawDistanceScale.ToString("0.00", CultureInfo.InvariantCulture) },
                { "PSY_GFX_FOG", FogMode },
                { "PSY_GFX_AF", AnisotropicFiltering.ToString(CultureInfo.InvariantCulture) },
                { "PSY_GFX_MSAA", MsaaSamples.ToString(CultureInfo.InvariantCulture) },
                { "PSY_GFX_MIP_BIAS", TextureLodBias.ToString("0.00", CultureInfo.InvariantCulture) },
                { "PSY_GFX_FOV", FovOverride.ToString(CultureInfo.InvariantCulture) },
                { "PSY_GFX_BLUR_QUALITY", BlurQuality.ToString(CultureInfo.InvariantCulture) },
                { "PSY_GFX_SHADOW_RES", ShadowResolution.ToString(CultureInfo.InvariantCulture) },
                { "PSY_GFX_ALPHA_TO_COV", AlphaToCoverage ? "1" : "0" },
                { "PSY_GFX_TRILINEAR", TrilinearFiltering ? "1" : "0" },
                { "PSY_GFX_NO_BLOOM", NoBloom ? "1" : "0" },
                { "PSY_GFX_NO_MOTION_BLUR", NoMotionBlur ? "1" : "0" },
            };
        }
    }

    sealed class ReleaseUpdateInfo
    {
        public string Tag = "";
        public string HtmlUrl = "";
        public string AssetUrl = "";
        public string AssetName = "";
        public string Sha256 = "";
        public long Size = 0;
        public bool Prerelease = false;
        public string Label { get { return Tag + (Prerelease ? " (test version)" : ""); } }
        public bool CanSelfInstall { get { return !string.IsNullOrEmpty(AssetUrl) && AssetName.EndsWith(".exe", StringComparison.OrdinalIgnoreCase) && Regex.IsMatch(Sha256 ?? "", "^[0-9a-f]{64}$"); } }
    }

    sealed class LoadedState
    {
        public DisplaySettingsData Settings = new DisplaySettingsData();
        public ModernizationFixesData Fixes = new ModernizationFixesData();
        public ControlSettingsData Controls = new ControlSettingsData();
        public EnhancedGraphicsData EnhancedGraphics = new EnhancedGraphicsData();
        public GameplayData Gameplay = new GameplayData();
        public string GameDir = "";
        public string ExtraArgs = "";
        public bool Multiplayer;
        public bool ValidGame;
        public int ProfilesFound;
        public List<string> ProfileNames = new List<string>();
    }

    sealed class KeyChoice
    {
        public readonly string Key;
        public readonly string Label;
        public KeyChoice(string key, string label) { Key = key; Label = label; }
        public override string ToString() { return Label; }
    }

    static class LauncherCore
    {
        static readonly byte[] ProxyMarker = Encoding.ASCII.GetBytes("PSYGRAPHICS_D3D9_PROXY_V1");
        static readonly byte[] XInputProxyMarker = Encoding.ASCII.GetBytes("PSYLAUNCHER_XINPUT_PROXY_V1");
        static readonly HashSet<string> AllowedHosts = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
        {
            "github.com",
            "api.github.com",
            "objects.githubusercontent.com",
            "release-assets.githubusercontent.com",
            "github-releases.githubusercontent.com",
        };

        public static readonly KeyChoice[] InputActions =
        {
            new KeyChoice("MoveForward", "Move Forward"),
            new KeyChoice("MoveBackward", "Move Backward"),
            new KeyChoice("MoveLeft", "Strafe Left"),
            new KeyChoice("MoveRight", "Strafe Right"),
            new KeyChoice("Jump", "Jump / Double Jump / Glide"),
            new KeyChoice("Attack", "Melee Attack / PSI-Punch"),
            new KeyChoice("Use", "Interact / Talk / Pick Up"),
            new KeyChoice("Cancel", "Cancel / Put Away"),
            new KeyChoice("LockOn/Float", "Lock-On / Levitation Ball"),
            new KeyChoice("FirstPerson", "First-Person Look / Aim"),
            new KeyChoice("PsiPower1", "PSI Power Slot 1"),
            new KeyChoice("PsiPower2", "PSI Power Slot 2"),
            new KeyChoice("PsiPower3", "PSI Power Slot 3"),
            new KeyChoice("InventoryMenu", "Inventory Ring"),
            new KeyChoice("PsiPowersMenu", "PSI Powers Ring"),
            new KeyChoice("Stats", "Cadet Stats"),
            new KeyChoice("Journal", "Pause / Journal"),
        };

        public static readonly KeyChoice[] KeyboardOptions =
        {
            new KeyChoice("LeftMouse", "Left Mouse"), new KeyChoice("RightMouse", "Right Mouse"), new KeyChoice("MiddleMouse", "Middle Mouse"),
            new KeyChoice("W", "W"), new KeyChoice("A", "A"), new KeyChoice("S", "S"), new KeyChoice("D", "D"),
            new KeyChoice("E", "E"), new KeyChoice("F", "F"), new KeyChoice("Q", "Q"), new KeyChoice("R", "R"),
            new KeyChoice("C", "C"), new KeyChoice("V", "V"), new KeyChoice("X", "X"), new KeyChoice("Z", "Z"),
            new KeyChoice("G", "G"), new KeyChoice("T", "T"), new KeyChoice("B", "B"),
            new KeyChoice("Spacebar", "Spacebar"), new KeyChoice("LShift", "Left Shift"), new KeyChoice("LCtrl", "Left Ctrl"), new KeyChoice("LAlt", "Left Alt"),
            new KeyChoice("Tab", "Tab"), new KeyChoice("Escape", "Escape"), new KeyChoice("Enter", "Enter"), new KeyChoice("Backspace", "Backspace"),
            new KeyChoice("1", "1"), new KeyChoice("2", "2"), new KeyChoice("3", "3"), new KeyChoice("4", "4"), new KeyChoice("5", "5"),
            new KeyChoice("6", "6"), new KeyChoice("7", "7"), new KeyChoice("8", "8"), new KeyChoice("9", "9"), new KeyChoice("0", "0"),
            new KeyChoice("RShift", "Right Shift"), new KeyChoice("RCtrl", "Right Ctrl"), new KeyChoice("RAlt", "Right Alt"),
            new KeyChoice("Up", "Arrow Up"), new KeyChoice("Down", "Arrow Down"), new KeyChoice("Left", "Arrow Left"), new KeyChoice("Right", "Arrow Right"),
            new KeyChoice("H", "H"), new KeyChoice("I", "I"), new KeyChoice("J", "J"), new KeyChoice("K", "K"), new KeyChoice("L", "L"),
            new KeyChoice("M", "M"), new KeyChoice("N", "N"), new KeyChoice("O", "O"), new KeyChoice("P", "P"), new KeyChoice("U", "U"), new KeyChoice("Y", "Y"),
            new KeyChoice("F1", "F1"), new KeyChoice("F2", "F2"), new KeyChoice("F3", "F3"), new KeyChoice("F4", "F4"), new KeyChoice("F5", "F5"), new KeyChoice("F6", "F6"),
        };

        public static readonly KeyChoice[] GamepadOptions =
        {
            new KeyChoice("Joy1", "A / Cross (Joy1)"), new KeyChoice("Joy2", "B / Circle (Joy2)"),
            new KeyChoice("Joy3", "X / Square (Joy3)"), new KeyChoice("Joy4", "Y / Triangle (Joy4)"),
            new KeyChoice("Joy5", "LB / L1 (Joy5)"), new KeyChoice("Joy6", "RB / R1 (Joy6)"),
            new KeyChoice("Joy7", "Back / Select (Joy7)"), new KeyChoice("Joy8", "Start / Menu (Joy8)"),
            new KeyChoice("Joy9", "Left Stick Click (Joy9)"), new KeyChoice("Joy10", "Right Stick Click (Joy10)"),
            new KeyChoice("Joy11", "Left Trigger / L2 (Joy11)"), new KeyChoice("Joy12", "Right Trigger / R2 (Joy12)"),
            new KeyChoice("DPadUp", "D-Pad Up"), new KeyChoice("DPadDown", "D-Pad Down"),
            new KeyChoice("DPadLeft", "D-Pad Left"), new KeyChoice("DPadRight", "D-Pad Right"),
            new KeyChoice("Up", "Left Stick Up"), new KeyChoice("Down", "Left Stick Down"),
            new KeyChoice("Left", "Left Stick Left"), new KeyChoice("Right", "Left Stick Right"),
        };

        public static readonly Dictionary<string, string> ModernKbPreset = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            { "MoveForward", "W" }, { "MoveBackward", "S" }, { "MoveLeft", "A" }, { "MoveRight", "D" },
            { "Jump", "Spacebar" }, { "Attack", "LeftMouse" }, { "Use", "E" }, { "Cancel", "C" },
            { "LockOn/Float", "LShift" }, { "FirstPerson", "V" },
            { "PsiPower1", "RightMouse" }, { "PsiPower2", "Q" }, { "PsiPower3", "F" },
            { "InventoryMenu", "1" }, { "PsiPowersMenu", "2" }, { "Stats", "Tab" }, { "Journal", "Escape" },
        };

        public static readonly Dictionary<string, string> ClassicKbPreset = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            { "MoveForward", "W" }, { "MoveBackward", "S" }, { "MoveLeft", "A" }, { "MoveRight", "D" },
            { "Jump", "Spacebar" }, { "Attack", "LeftMouse" }, { "Use", "F" }, { "Cancel", "X" },
            { "LockOn/Float", "LShift" }, { "FirstPerson", "Z" },
            { "PsiPower1", "RightMouse" }, { "PsiPower2", "Q" }, { "PsiPower3", "E" },
            { "InventoryMenu", "1" }, { "PsiPowersMenu", "2" }, { "Stats", "Tab" }, { "Journal", "Escape" },
        };

        public static readonly Dictionary<string, string> EsdfKbPreset = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            { "MoveForward", "E" }, { "MoveBackward", "D" }, { "MoveLeft", "S" }, { "MoveRight", "F" },
            { "Jump", "Spacebar" }, { "Attack", "LeftMouse" }, { "Use", "R" }, { "Cancel", "C" },
            { "LockOn/Float", "LShift" }, { "FirstPerson", "V" },
            { "PsiPower1", "RightMouse" }, { "PsiPower2", "W" }, { "PsiPower3", "G" },
            { "InventoryMenu", "1" }, { "PsiPowersMenu", "2" }, { "Stats", "Tab" }, { "Journal", "Escape" },
        };

        public static readonly Dictionary<string, string> ModernGpPreset = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            { "MoveForward", "Up" }, { "MoveBackward", "Down" }, { "MoveLeft", "Left" }, { "MoveRight", "Right" },
            { "Jump", "Joy1" }, { "Attack", "Joy3" }, { "Use", "Joy4" }, { "Cancel", "Joy2" },
            { "LockOn/Float", "Joy5" }, { "FirstPerson", "Joy10" },
            { "PsiPower1", "Joy6" }, { "PsiPower2", "DPadUp" }, { "PsiPower3", "DPadDown" },
            { "InventoryMenu", "DPadLeft" }, { "PsiPowersMenu", "DPadRight" },
            { "Stats", "Joy7" }, { "Journal", "Joy8" },
        };

        public static readonly Dictionary<string, string> ClassicGpPreset = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            { "MoveForward", "Up" }, { "MoveBackward", "Down" }, { "MoveLeft", "Left" }, { "MoveRight", "Right" },
            { "Jump", "Joy2" }, { "Attack", "Joy1" }, { "Use", "Joy4" }, { "Cancel", "Joy3" },
            { "LockOn/Float", "Joy5" }, { "FirstPerson", "Joy12" },
            { "PsiPower1", "Joy6" }, { "PsiPower2", "Joy7" }, { "PsiPower3", "Joy8" },
            { "InventoryMenu", "DPadLeft" }, { "PsiPowersMenu", "DPadRight" },
            { "Stats", "Joy11" }, { "Journal", "Joy9" },
        };

        public static string ConfigPath
        {
            get
            {
                var appData = Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData);
                var dir = Path.Combine(appData, "BrainTumbler");
                Directory.CreateDirectory(dir);
                return Path.Combine(dir, "config.json");
            }
        }

        public static string AppDataPsychonautsDir
        {
            get { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "Psychonauts"); }
        }

        public static bool IsValidGameDir(string path)
        {
            return !string.IsNullOrWhiteSpace(path) && File.Exists(Path.Combine(path, "Psychonauts.exe"));
        }

        public static string FindGameDir()
        {
            var candidates = new List<string>
            {
                @"C:\GOG Games\Psychonauts",
                @"C:\Program Files (x86)\GOG Galaxy\Games\Psychonauts",
                @"C:\Program Files\GOG Galaxy\Games\Psychonauts",
                @"C:\Program Files (x86)\Steam\steamapps\common\Psychonauts",
                @"C:\Program Files\Steam\steamapps\common\Psychonauts",
                @"C:\Program Files\Epic Games\Psychonauts",
                @"C:\XboxGames\Psychonauts\Content",
                GogInstaller.InstallDir,
            };

            try
            {
                using (var k = Registry.CurrentUser.OpenSubKey(@"Software\Valve\Steam"))
                {
                    var steam = k == null ? null : k.GetValue("SteamPath") as string;
                    if (!string.IsNullOrWhiteSpace(steam))
                    {
                        steam = steam.Replace('/', '\\');
                        candidates.Add(Path.Combine(steam, "steamapps", "common", "Psychonauts"));
                        AddSteamLibraryCandidates(Path.Combine(steam, "steamapps", "libraryfolders.vdf"), candidates);
                    }
                }
            }
            catch (Exception) { }

            AddSteamLibraryCandidates(@"C:\Program Files (x86)\Steam\steamapps\libraryfolders.vdf", candidates);

            foreach (var c in candidates)
            {
                if (IsValidGameDir(c))
                    return c;
            }
            return "";
        }

        static void AddSteamLibraryCandidates(string vdfPath, List<string> candidates)
        {
            if (!File.Exists(vdfPath))
                return;
            try
            {
                var text = File.ReadAllText(vdfPath);
                foreach (Match m in Regex.Matches(text, "\"path\"\\s+\"([^\"]+)\""))
                {
                    var lib = m.Groups[1].Value.Replace(@"\\", @"\");
                    candidates.Add(Path.Combine(lib, "steamapps", "common", "Psychonauts"));
                }
            }
            catch (Exception) { }
        }

        public static string DisplaySettingsPath(string gameDir)
        {
            if (IsValidGameDir(gameDir))
                return Path.Combine(gameDir, "DisplaySettings.ini");
            return Path.Combine(AppDataPsychonautsDir, "DisplaySettings.ini");
        }

        static int ClampInt(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
        static double ClampDouble(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }

        public static DisplaySettingsData LoadDisplaySettings(string gameDir)
        {
            var s = new DisplaySettingsData();
            var path = DisplaySettingsPath(gameDir);
            if (!File.Exists(path)) return s;
            try
            {
                foreach (var raw in File.ReadAllLines(path))
                {
                    var line = raw.Trim().TrimStart('\uFEFF');
                    var eq = line.IndexOf('=');
                    if (eq <= 0) continue;
                    var k = line.Substring(0, eq).Trim().ToLowerInvariant();
                    var v = line.Substring(eq + 1).Trim();
                    int n;
                    double g;
                    switch (k)
                    {
                        case "screenwidth": if (int.TryParse(v, out n)) s.ScreenWidth = ClampInt(n, 640, 7680); break;
                        case "screenheight": if (int.TryParse(v, out n)) s.ScreenHeight = ClampInt(n, 480, 4320); break;
                        case "fullscreen": s.Fullscreen = v.Equals("true", StringComparison.OrdinalIgnoreCase) || v == "1"; break;
                        case "vsync": s.VSync = v.Equals("true", StringComparison.OrdinalIgnoreCase) || v == "1"; break;
                        case "fsaa": s.Fsaa = v.Equals("true", StringComparison.OrdinalIgnoreCase) || v == "1"; break;
                        case "fsfx": s.Fsfx = v.Equals("true", StringComparison.OrdinalIgnoreCase) || v == "1"; break;
                        case "advancedshading": s.AdvancedShading = v.Equals("true", StringComparison.OrdinalIgnoreCase) || v == "1"; break;
                        case "shadows": s.Shadows = v.Equals("true", StringComparison.OrdinalIgnoreCase) || v == "1"; break;
                        case "gammacorrection":
                            if (double.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out g))
                                s.GammaCorrection = ClampDouble(g, 0.5, 2.0);
                            break;
                    }
                }
            }
            catch (Exception) { }
            return s;
        }

        public static void SaveDisplaySettings(DisplaySettingsData s, string gameDir)
        {
            var path = DisplaySettingsPath(gameDir);
            Directory.CreateDirectory(Path.GetDirectoryName(path));
            var sb = new StringBuilder();
            sb.AppendLine("[DisplaySettings]");
            sb.AppendLine("ScreenWidth=" + s.ScreenWidth);
            sb.AppendLine("ScreenHeight=" + s.ScreenHeight);
            sb.AppendLine("FullScreen=" + (s.Fullscreen ? "true" : "false"));
            sb.AppendLine("VSync=" + (s.VSync ? "true" : "false"));
            sb.AppendLine("FSAA=" + (s.Fsaa ? "true" : "false"));
            sb.AppendLine("FSFX=" + (s.Fsfx ? "true" : "false"));
            sb.AppendLine("AdvancedShading=" + (s.AdvancedShading ? "true" : "false"));
            sb.AppendLine("Shadows=" + (s.Shadows ? "true" : "false"));
            sb.AppendLine("GammaCorrection=" + s.GammaCorrection.ToString("0.000000", CultureInfo.InvariantCulture));
            File.WriteAllText(path, sb.ToString(), new UTF8Encoding(false));
        }

        public static List<string> FindProfileInis(string gameDir)
        {
            var roots = new List<string>();
            if (!string.IsNullOrWhiteSpace(gameDir))
            {
                roots.Add(Path.Combine(gameDir, "Profiles"));
                roots.Add(Path.Combine(gameDir, "WorkResource", "SAVEDGAMES"));
            }
            roots.Add(Path.Combine(AppDataPsychonautsDir, "Profiles"));

            var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            var result = new List<string>();
            foreach (var root in roots)
            {
                if (!Directory.Exists(root)) continue;
                try
                {
                    foreach (var ini in Directory.EnumerateFiles(root, "*.ini", SearchOption.AllDirectories))
                    {
                        var name = Path.GetFileName(ini);
                        if (name.Equals("DisplaySettings.ini", StringComparison.OrdinalIgnoreCase) ||
                            name.Equals("psygraphics.ini", StringComparison.OrdinalIgnoreCase) ||
                            name.Equals("psycontroller.ini", StringComparison.OrdinalIgnoreCase))
                            continue;
                        if (seen.Add(Path.GetFullPath(ini)))
                            result.Add(ini);
                    }
                }
                catch (Exception) { }
            }
            return result;
        }

        public static List<string> ListProfileNames(string gameDir)
        {
            var names = new List<string>();
            foreach (var ini in FindProfileInis(gameDir))
            {
                var stem = Path.GetFileNameWithoutExtension(ini);
                if (!string.IsNullOrWhiteSpace(stem) && !names.Contains(stem))
                    names.Add(stem);
            }
            return names;
        }

        public static int ApplyProfileFixes(ControlSettingsData controls, bool fixControllerSpin, string gameDir, out int total)
        {
            var inis = FindProfileInis(gameDir);
            total = inis.Count;
            int modified = 0;
            foreach (var ini in inis)
            {
                if (PatchProfileIni(ini, controls, fixControllerSpin))
                    modified++;
            }
            return modified;
        }

        static bool PatchProfileIni(string path, ControlSettingsData c, bool fixControllerSpin)
        {
            string raw;
            try { raw = File.ReadAllText(path); }
            catch (Exception) { return false; }

            var cleaned = raw.TrimStart('\uFEFF');
            var newline = cleaned.Contains("\r\n") ? "\r\n" : "\n";
            var lines = cleaned.Replace("\r\n", "\n").Split('\n').ToList();
            if (lines.Count > 0 && lines[lines.Count - 1] == "")
                lines.RemoveAt(lines.Count - 1);

            MergeRepeatedSections(lines, "[Global]");
            MergeRepeatedSections(lines, "[Input]");

            var globalTargets = new List<KeyValuePair<string, string>>
            {
                new KeyValuePair<string, string>("InvertCamHoriz", c.ModernCamHoriz ? "true" : "false"),
                new KeyValuePair<string, string>("InvertCamVert", c.ModernCamVert ? "true" : "false"),
                new KeyValuePair<string, string>("InvertFPCam", c.InvertFpVert ? "true" : "false"),
                new KeyValuePair<string, string>("SmartCamera", c.AutoCenterCamera ? "true" : "false"),
                new KeyValuePair<string, string>("CameraAltitudeDampening", c.AutoLevelCameraPitch ? "true" : "false"),
                new KeyValuePair<string, string>("EnableRumble", c.EnableRumble ? "true" : "false"),
                new KeyValuePair<string, string>("MouseSensitivity", c.MouseSensitivity.ToString("0.000000", CultureInfo.InvariantCulture)),
                new KeyValuePair<string, string>("JoystickDeadzone", c.JoystickDeadzone.ToString("0.000000", CultureInfo.InvariantCulture)),
            };

            var inputTargets = new List<KeyValuePair<string, string>>();
            foreach (var act in InputActions)
            {
                string kb, gp;
                if (c.KeyboardBindings.TryGetValue(act.Key, out kb) && !string.IsNullOrWhiteSpace(kb))
                    inputTargets.Add(new KeyValuePair<string, string>(act.Key, kb));
                if (c.GamepadBindings.TryGetValue(act.Key, out gp) && !string.IsNullOrWhiteSpace(gp))
                    inputTargets.Add(new KeyValuePair<string, string>(act.Key + "_Alt", gp));
            }
            if (fixControllerSpin)
            {
                inputTargets.Add(new KeyValuePair<string, string>("LookUp_Alt", "JoyRotY"));
                inputTargets.Add(new KeyValuePair<string, string>("LookDown_Alt", "JoyRotY"));
                inputTargets.Add(new KeyValuePair<string, string>("LookLeft_Alt", "JoyRotX"));
                inputTargets.Add(new KeyValuePair<string, string>("LookRight_Alt", "JoyRotX"));
            }

            var gMap = globalTargets.ToDictionary(x => x.Key.ToLowerInvariant(), x => x);
            var iMap = inputTargets.ToDictionary(x => x.Key.ToLowerInvariant(), x => x);
            var appliedGlobal = new HashSet<string>();
            var appliedInput = new HashSet<string>();

            var outLines = new List<string>();
            var curSec = "";
            foreach (var line in lines)
            {
                var t = line.Trim();
                if (t.StartsWith("[") && t.EndsWith("]"))
                {
                    curSec = t.Substring(1, t.Length - 2).Trim().ToLowerInvariant();
                    outLines.Add(line);
                    continue;
                }
                var eq = line.IndexOf('=');
                if (eq > 0 && (curSec == "global" || curSec == "input"))
                {
                    var kLow = line.Substring(0, eq).Trim().ToLowerInvariant();
                    var map = curSec == "global" ? gMap : iMap;
                    var app = curSec == "global" ? appliedGlobal : appliedInput;
                    KeyValuePair<string, string> kv;
                    if (map.TryGetValue(kLow, out kv))
                    {
                        if (app.Add(kLow))
                            outLines.Add(kv.Key + "=" + kv.Value);
                        continue;
                    }
                }
                outLines.Add(line);
            }

            AppendMissing(outLines, "[Global]", globalTargets, appliedGlobal);
            AppendMissing(outLines, "[Input]", inputTargets, appliedInput);

            var updated = string.Join(newline, outLines) + newline;
            if (updated == raw) return false;
            try
            {
                File.WriteAllText(path, updated, new UTF8Encoding(false));
                return true;
            }
            catch (Exception) { return false; }
        }

        static bool IsSectionHeader(string line)
        {
            var t = line.Trim();
            return t.StartsWith("[") && t.EndsWith("]");
        }

        static int FindSection(List<string> lines, string header, int from)
        {
            return lines.FindIndex(from, l => l.Trim().Equals(header, StringComparison.OrdinalIgnoreCase));
        }

        // Where a section's last line ends, before any blank lines
        static int SectionEnd(List<string> lines, int start)
        {
            int next = lines.FindIndex(start + 1, IsSectionHeader);
            int end = next < 0 ? lines.Count : next;
            while (end > start + 1 && string.IsNullOrWhiteSpace(lines[end - 1])) end--;
            return end;
        }

        // Earlier versions added a second [Global] and [Input] for missing keys, which the game may not read
        static void MergeRepeatedSections(List<string> lines, string header)
        {
            int first = FindSection(lines, header, 0);
            if (first < 0) return;
            int repeat;
            while ((repeat = FindSection(lines, header, first + 1)) >= 0)
            {
                int end = SectionEnd(lines, repeat);
                var body = lines.GetRange(repeat + 1, end - repeat - 1);
                lines.RemoveRange(repeat, end - repeat);
                while (repeat > 0 && repeat == lines.Count && string.IsNullOrWhiteSpace(lines[repeat - 1]))
                    lines.RemoveAt(--repeat);
                lines.InsertRange(SectionEnd(lines, first), body);
            }
        }

        static void AppendMissing(List<string> outLines, string header, List<KeyValuePair<string, string>> list, HashSet<string> applied)
        {
            var rem = list.Where(x => !applied.Contains(x.Key.ToLowerInvariant())).Select(x => x.Key + "=" + x.Value).ToList();
            if (rem.Count == 0) return;
            int start = FindSection(outLines, header, 0);
            if (start >= 0)
            {
                outLines.InsertRange(SectionEnd(outLines, start), rem);
                return;
            }
            if (outLines.Count > 0 && !string.IsNullOrWhiteSpace(outLines[outLines.Count - 1]))
                outLines.Add("");
            outLines.Add(header);
            outLines.AddRange(rem);
        }

        public static string FindBundledD3D9Proxy()
        {
            var baseDir = AppDomain.CurrentDomain.BaseDirectory;
            string[] candidates =
            {
                Path.Combine(baseDir, "native", "psygraphics_d3d9.dll"),
                Path.Combine(baseDir, "psygraphics_d3d9.dll"),
            };
            foreach (var c in candidates)
            {
                if (File.Exists(c)) return c;
            }
            return null;
        }

        static bool IsOurProxyDll(string path)
        {
            try
            {
                var bytes = File.ReadAllBytes(path);
                return IndexOfBytes(bytes, ProxyMarker) >= 0;
            }
            catch (Exception) { return false; }
        }

        static int IndexOfBytes(byte[] haystack, byte[] needle)
        {
            int limit = haystack.Length - needle.Length;
            for (int i = 0; i <= limit; i++)
            {
                int j = 0;
                for (; j < needle.Length; j++)
                    if (haystack[i + j] != needle[j]) break;
                if (j == needle.Length) return i;
            }
            return -1;
        }

        public static bool SyncD3D9Proxy(string gameDir, EnhancedGraphicsData enh, bool noAutoLevelCamera = false, string tweaks = "")
        {
            if (!IsValidGameDir(gameDir)) return false;
            var dstDll = Path.Combine(gameDir, "d3d9.dll");
            var dstIni = Path.Combine(gameDir, "psygraphics.ini");

            if (enh.IsDefault && !noAutoLevelCamera && tweaks == "")
            {
                if (File.Exists(dstDll) && IsOurProxyDll(dstDll))
                {
                    try { File.Delete(dstDll); } catch (Exception) { }
                }
                if (File.Exists(dstIni))
                {
                    try { File.Delete(dstIni); } catch (Exception) { }
                }
                return false;
            }

            var srcDll = FindBundledD3D9Proxy();
            if (srcDll == null) return false;
            if (File.Exists(dstDll) && !IsOurProxyDll(dstDll))
                return false;

            try
            {
                File.Copy(srcDll, dstDll, true);
                WindowsFiles.Unblock(dstDll);
                var sb = new StringBuilder();
                sb.AppendLine("[EnhancedGraphics]");
                foreach (var kv in enh.BuildEnvVars())
                    sb.AppendLine(kv.Key + "=" + kv.Value);
                sb.AppendLine("PSY_CAM_NO_AUTO_LEVEL=" + (noAutoLevelCamera ? "1" : "0"));
                if (tweaks != "")
                    sb.AppendLine("PSY_TWEAKS=" + tweaks);
                File.WriteAllText(dstIni, sb.ToString(), new UTF8Encoding(false));
                return true;
            }
            catch (Exception) { return false; }
        }

        // Takes the leftover level out of the game's settings file
        public static void ForgetCutLevel(string gameDir)
        {
            var ini = Path.Combine(gameDir, "psygraphics.ini");
            string original;
            try { original = File.ReadAllText(ini); }
            catch (FileNotFoundException) { return; }
            var cleaned = Regex.Replace(original, "cut_level_[a-z0-9_]+,?", "");
            if (cleaned == original) return;
            var temp = ini + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try
            {
                File.WriteAllText(temp, cleaned, new UTF8Encoding(false));
                File.Replace(temp, ini, null);
            }
            finally { File.Delete(temp); }
        }

        public static string FindBundledXInputProxy()
        {
            var baseDir = AppDomain.CurrentDomain.BaseDirectory;
            string[] candidates =
            {
                Path.Combine(baseDir, "native", "xinput1_3.dll"),
                Path.Combine(baseDir, "xinput1_3.dll"),
            };
            foreach (var c in candidates)
            {
                if (File.Exists(c)) return c;
            }
            return null;
        }

        static bool IsOurXInputProxyDll(string path)
        {
            try
            {
                var bytes = File.ReadAllBytes(path);
                return IndexOfBytes(bytes, XInputProxyMarker) >= 0;
            }
            catch (Exception) { return false; }
        }

        public static bool SyncXInputProxy(string gameDir, ControlSettingsData controls)
        {
            if (!IsValidGameDir(gameDir)) return false;
            var dstDll = Path.Combine(gameDir, "xinput1_3.dll");
            var dstIni = Path.Combine(gameDir, "psycontroller.ini");

            if (!controls.ControllerHotplugFix && !controls.ControllerSwapAbxy)
            {
                if (File.Exists(dstDll) && IsOurXInputProxyDll(dstDll))
                {
                    try { File.Delete(dstDll); } catch (Exception) { }
                }
                if (File.Exists(dstIni))
                {
                    try { File.Delete(dstIni); } catch (Exception) { }
                }
                return false;
            }

            var srcDll = FindBundledXInputProxy();
            if (srcDll == null) return false;
            if (File.Exists(dstDll) && !IsOurXInputProxyDll(dstDll))
                return false;

            try
            {
                File.Copy(srcDll, dstDll, true);
                WindowsFiles.Unblock(dstDll);
                var sb = new StringBuilder();
                sb.AppendLine("[Controller]");
                sb.AppendLine("PSY_CTRL_HOTPLUG=" + (controls.ControllerHotplugFix ? "1" : "0"));
                sb.AppendLine("PSY_CTRL_SWAP_ABXY=" + (controls.ControllerSwapAbxy ? "1" : "0"));
                File.WriteAllText(dstIni, sb.ToString(), new UTF8Encoding(false));
                return true;
            }
            catch (Exception) { return false; }
        }

        static readonly Dictionary<string, string[]> Font5x7 = new Dictionary<string, string[]>
        {
            { "A", new[] { "01110", "10001", "10001", "11111", "10001", "10001", "10001" } },
            { "B", new[] { "11110", "10001", "10001", "11110", "10001", "10001", "11110" } },
            { "X", new[] { "10001", "10001", "01010", "00100", "01010", "10001", "10001" } },
            { "Y", new[] { "10001", "10001", "01010", "00100", "00100", "00100", "00100" } },
            { "L", new[] { "10000", "10000", "10000", "10000", "10000", "10000", "11111" } },
            { "R", new[] { "11110", "10001", "10001", "11110", "10100", "10010", "10001" } },
            { "T", new[] { "11111", "00100", "00100", "00100", "00100", "00100", "00100" } },
            { "Z", new[] { "11111", "00001", "00010", "00100", "01000", "10000", "11111" } },
            { "1", new[] { "00100", "01100", "00100", "00100", "00100", "00100", "01110" } },
            { "2", new[] { "01110", "10001", "00001", "00110", "01000", "10000", "11111" } },
        };

        static byte[] RenderButtonTga(string kind, string symbol, byte fr, byte fg, byte fb, byte tr, byte tg, byte tb)
        {
            const int size = 64;
            var tga = new byte[18 + size * size * 4];
            tga[2] = 2; // uncompressed true-color
            tga[12] = (byte)(size & 0xFF);
            tga[13] = (byte)((size >> 8) & 0xFF);
            tga[14] = (byte)(size & 0xFF);
            tga[15] = (byte)((size >> 8) & 0xFF);
            tga[16] = 32;
            tga[17] = 0x28; // top-left origin + 8-bit alpha

            double cx = (size - 1) * 0.5;
            double cy = (size - 1) * 0.5;

            Action<int, int, byte, byte, byte, byte> setPx = (x, y, r, g, b, a) =>
            {
                if (x < 0 || x >= size || y < 0 || y >= size) return;
                int idx = 18 + (y * size + x) * 4;
                tga[idx] = b;
                tga[idx + 1] = g;
                tga[idx + 2] = r;
                tga[idx + 3] = a;
            };

            for (int y = 0; y < size; y++)
            {
                for (int x = 0; x < size; x++)
                {
                    if (kind == "circle")
                    {
                        double dx = x - cx, dy = y - cy;
                        double dist = Math.Sqrt(dx * dx + dy * dy);
                        if (dist <= 28.0)
                        {
                            byte a = (byte)(Math.Max(0.0, Math.Min(1.0, 28.0 - dist)) * 255.0);
                            if (dist >= 24.5) setPx(x, y, 235, 240, 245, a);
                            else setPx(x, y, fr, fg, fb, a);
                        }
                    }
                    else
                    {
                        double dx = Math.Max(0.0, Math.Abs(x - cx) - 17.0);
                        double dy = Math.Max(0.0, Math.Abs(y - cy) - 7.0);
                        double dist = Math.Sqrt(dx * dx + dy * dy);
                        if (dist <= 10.5)
                        {
                            byte a = (byte)(Math.Max(0.0, Math.Min(1.0, 10.5 - dist)) * 255.0);
                            if (dist >= 7.5) setPx(x, y, 225, 232, 240, a);
                            else setPx(x, y, fr, fg, fb, a);
                        }
                    }
                }
            }

            if (symbol == "CROSS")
            {
                double invSq2 = 1.0 / Math.Sqrt(2.0);
                for (int y = 18; y < 46; y++)
                    for (int x = 18; x < 46; x++)
                    {
                        double d1 = Math.Abs((x - cx) - (y - cy)) * invSq2;
                        double d2 = Math.Abs((x - cx) + (y - cy)) * invSq2;
                        if (Math.Min(d1, d2) <= 2.8 && Math.Max(Math.Abs(x - cx), Math.Abs(y - cy)) <= 12.0)
                            setPx(x, y, tr, tg, tb, 255);
                    }
            }
            else if (symbol == "CIRCLE")
            {
                for (int y = 16; y < 48; y++)
                    for (int x = 16; x < 48; x++)
                    {
                        double d = Math.Sqrt((x - cx) * (x - cx) + (y - cy) * (y - cy));
                        if (d >= 9.5 && d <= 14.0) setPx(x, y, tr, tg, tb, 255);
                    }
            }
            else if (symbol == "SQUARE")
            {
                for (int y = 19; y < 45; y++)
                    for (int x = 19; x < 45; x++)
                    {
                        double m = Math.Max(Math.Abs(x - cx), Math.Abs(y - cy));
                        if (m >= 8.5 && m <= 12.5) setPx(x, y, tr, tg, tb, 255);
                    }
            }
            else if (symbol == "TRIANGLE")
            {
                Func<double, double, double, double, double, double, double> segDist = (x0, y0, x1, y1, x2, y2) =>
                {
                    double vx = x2 - x1, vy = y2 - y1;
                    double wx = x0 - x1, wy = y0 - y1;
                    double denom = vx * vx + vy * vy;
                    double t = denom > 0 ? Math.Max(0.0, Math.Min(1.0, (wx * vx + wy * vy) / denom)) : 0.0;
                    double px = x1 + t * vx - x0, py = y1 + t * vy - y0;
                    return Math.Sqrt(px * px + py * py);
                };
                for (int y = 15; y < 47; y++)
                    for (int x = 15; x < 49; x++)
                    {
                        double d = Math.Min(segDist(x, y, cx, 18.0, 19.0, 42.0),
                                   Math.Min(segDist(x, y, 19.0, 42.0, 45.0, 42.0),
                                            segDist(x, y, 45.0, 42.0, cx, 18.0)));
                        if (d <= 2.4) setPx(x, y, tr, tg, tb, 255);
                    }
            }
            else
            {
                int scale = symbol.Length == 1 ? 4 : 3;
                int charW = 5 * scale;
                int charH = 7 * scale;
                int gap = symbol.Length > 1 ? scale : 0;
                int totalW = symbol.Length * charW + (symbol.Length - 1) * gap;
                int startX = (int)Math.Round(cx - totalW * 0.5);
                int startY = (int)Math.Round(cy - charH * 0.5);
                for (int ci = 0; ci < symbol.Length; ci++)
                {
                    string[] rows;
                    if (!Font5x7.TryGetValue(symbol.Substring(ci, 1), out rows)) continue;
                    int ox = startX + ci * (charW + gap);
                    for (int ry = 0; ry < rows.Length; ry++)
                        for (int rx = 0; rx < rows[ry].Length; rx++)
                            if (rows[ry][rx] == '1')
                                for (int sy = 0; sy < scale; sy++)
                                    for (int sx = 0; sx < scale; sx++)
                                        setPx(ox + rx * scale + sx, startY + ry * scale + sy, tr, tg, tb, 255);
                }
            }

            return tga;
        }

        public static void ApplyControllerPromptPack(string gameDir, string style)
        {
            if (!IsValidGameDir(gameDir)) return;
            var norm = (style ?? "original").Trim().ToLowerInvariant();
            if (norm == "auto") norm = ConnectedController.PromptStyle();
            if (norm != "xbox" && norm != "playstation" && norm != "switch") norm = "original";

            var iconsDir = Path.Combine(gameDir, "WorkResource", "Textures", "Icons", "UI_Icons");
            var backupDir = Path.Combine(iconsDir, ".psylauncher_orig_backup");
            var manifestPath = Path.Combine(iconsDir, ".psylauncher_prompts_manifest");

            if (norm == "original")
            {
                try
                {
                    if (Directory.Exists(backupDir))
                    {
                        foreach (var orig in Directory.EnumerateFiles(backupDir, "*.tga"))
                            File.Copy(orig, Path.Combine(iconsDir, Path.GetFileName(orig)), true);
                    }
                    if (File.Exists(manifestPath))
                    {
                        foreach (var line in File.ReadAllLines(manifestPath))
                        {
                            var fname = line.Trim();
                            // The list is in the game folder, so never follow a path out of the icons folder.
                            if (!Regex.IsMatch(fname, @"^[A-Za-z0-9_.-]+\.tga$", RegexOptions.IgnoreCase)) continue;
                            var target = Path.Combine(iconsDir, fname);
                            if (File.Exists(target) && !File.Exists(Path.Combine(backupDir, fname)))
                                File.Delete(target);
                        }
                        File.Delete(manifestPath);
                    }
                }
                catch (Exception) { }
                return;
            }

            try
            {
                Directory.CreateDirectory(iconsDir);
                Directory.CreateDirectory(backupDir);
            }
            catch (Exception) { return; }

            var slots = new[]
            {
                Tuple.Create("button_a.tga", "south"),
                Tuple.Create("button_b.tga", "east"),
                Tuple.Create("button_x.tga", "west"),
                Tuple.Create("button_y.tga", "north"),
                Tuple.Create("button_lb.tga", "lb"),
                Tuple.Create("button_rb.tga", "rb"),
                Tuple.Create("button_white.tga", "lb"),
                Tuple.Create("button_black.tga", "rb"),
                Tuple.Create("button_lt.tga", "lt"),
                Tuple.Create("button_rt.tga", "rt"),
                Tuple.Create("button_l.tga", "lt"),
                Tuple.Create("button_r.tga", "rt"),
            };

            var written = new List<string>();
            bool hadManifest = File.Exists(manifestPath);
            foreach (var entry in slots)
            {
                var fname = entry.Item1;
                var slot = entry.Item2;
                var target = Path.Combine(iconsDir, fname);
                var backup = Path.Combine(backupDir, fname);
                try
                {
                    if (File.Exists(target) && !File.Exists(backup) && !hadManifest)
                        File.Copy(target, backup, false);

                    string kind = "circle", sym = "A";
                    byte fr = 16, fg = 124, fb = 16, tr = 255, tg = 255, tb = 255;
                    if (norm == "xbox")
                    {
                        if (slot == "south") { kind = "circle"; sym = "A"; fr = 16; fg = 124; fb = 16; }
                        else if (slot == "east") { kind = "circle"; sym = "B"; fr = 216; fg = 59; fb = 1; }
                        else if (slot == "west") { kind = "circle"; sym = "X"; fr = 0; fg = 120; fb = 212; }
                        else if (slot == "north") { kind = "circle"; sym = "Y"; fr = 230; fg = 165; fb = 0; tr = 20; tg = 20; tb = 20; }
                        else if (slot == "lb") { kind = "pill"; sym = "LB"; fr = 55; fg = 65; fb = 81; }
                        else if (slot == "rb") { kind = "pill"; sym = "RB"; fr = 55; fg = 65; fb = 81; }
                        else if (slot == "lt") { kind = "pill"; sym = "LT"; fr = 31; fg = 41; fb = 55; }
                        else { kind = "pill"; sym = "RT"; fr = 31; fg = 41; fb = 55; }
                    }
                    else if (norm == "playstation")
                    {
                        fr = 30; fg = 41; fb = 59;
                        if (slot == "south") { kind = "circle"; sym = "CROSS"; tr = 94; tg = 155; tb = 255; }
                        else if (slot == "east") { kind = "circle"; sym = "CIRCLE"; tr = 255; tg = 102; tb = 102; }
                        else if (slot == "west") { kind = "circle"; sym = "SQUARE"; tr = 232; tg = 121; tb = 249; }
                        else if (slot == "north") { kind = "circle"; sym = "TRIANGLE"; tr = 45; tg = 212; tb = 191; }
                        else if (slot == "lb") { kind = "pill"; sym = "L1"; fr = 45; fg = 55; fb = 72; }
                        else if (slot == "rb") { kind = "pill"; sym = "R1"; fr = 45; fg = 55; fb = 72; }
                        else if (slot == "lt") { kind = "pill"; sym = "L2"; }
                        else { kind = "pill"; sym = "R2"; }
                    }
                    else
                    {
                        if (slot == "south") { kind = "circle"; sym = "B"; fr = 220; fg = 38; fb = 38; }
                        else if (slot == "east") { kind = "circle"; sym = "A"; fr = 220; fg = 38; fb = 38; }
                        else if (slot == "west") { kind = "circle"; sym = "Y"; fr = 51; fg = 65; fb = 85; }
                        else if (slot == "north") { kind = "circle"; sym = "X"; fr = 51; fg = 65; fb = 85; }
                        else if (slot == "lb") { kind = "pill"; sym = "L"; fr = 51; fg = 65; fb = 85; }
                        else if (slot == "rb") { kind = "pill"; sym = "R"; fr = 51; fg = 65; fb = 85; }
                        else if (slot == "lt") { kind = "pill"; sym = "ZL"; fr = 30; fg = 41; fb = 59; }
                        else { kind = "pill"; sym = "ZR"; fr = 30; fg = 41; fb = 59; }
                    }

                    File.WriteAllBytes(target, RenderButtonTga(kind, sym, fr, fg, fb, tr, tg, tb));
                    written.Add(fname);
                }
                catch (Exception) { }
            }
            try { File.WriteAllLines(manifestPath, written, new UTF8Encoding(false)); } catch (Exception) { }
        }

        // The controls a player already has, so the first run doesn't replace their bindings
        static ControlSettingsData ReadControlsFromProfile(string path)
        {
            var c = new ControlSettingsData
            {
                AutoCenterCamera = false,
                KeyboardBindings = new Dictionary<string, string>(ClassicKbPreset, StringComparer.OrdinalIgnoreCase),
                GamepadBindings = new Dictionary<string, string>(ClassicGpPreset, StringComparer.OrdinalIgnoreCase),
            };
            string[] lines;
            try { lines = File.ReadAllLines(path); }
            catch (IOException) { return c; }
            catch (UnauthorizedAccessException) { return c; }

            var section = "";
            foreach (var raw in lines)
            {
                var line = raw.Trim().TrimStart('\uFEFF');
                if (line.Length == 0 || line[0] == '#' || line[0] == ';') continue;
                if (line[0] == '[' && line[line.Length - 1] == ']')
                {
                    section = line.Substring(1, line.Length - 2).Trim().ToLowerInvariant();
                    continue;
                }
                var eq = line.IndexOf('=');
                if (eq <= 0) continue;
                var k = line.Substring(0, eq).Trim().ToLowerInvariant();
                var v = line.Substring(eq + 1).Trim();
                if (v.Length == 0) continue;

                if (section == "global")
                {
                    double d;
                    bool isNumber = double.TryParse(v, NumberStyles.Float, CultureInfo.InvariantCulture, out d);
                    switch (k)
                    {
                        case "invertcamhoriz": c.ModernCamHoriz = ProfileBool(v, c.ModernCamHoriz); break;
                        case "invertcamvert": c.ModernCamVert = ProfileBool(v, c.ModernCamVert); break;
                        case "invertfpcam": c.InvertFpVert = ProfileBool(v, c.InvertFpVert); break;
                        case "smartcamera": c.AutoCenterCamera = ProfileBool(v, c.AutoCenterCamera); break;
                        case "cameraaltitudedampening": c.AutoLevelCameraPitch = ProfileBool(v, c.AutoLevelCameraPitch); break;
                        case "enablerumble": c.EnableRumble = ProfileBool(v, c.EnableRumble); break;
                        case "mousesensitivity": if (isNumber) c.MouseSensitivity = Math.Round(ClampDouble(d, 0.1, 2.0), 2); break;
                        case "joystickdeadzone": if (isNumber) c.JoystickDeadzone = Math.Round(ClampDouble(d, 0.05, 0.4), 2); break;
                    }
                }
                else if (section == "input")
                {
                    bool gamepad = k.EndsWith("_alt", StringComparison.Ordinal);
                    var name = gamepad ? k.Substring(0, k.Length - 4) : k;
                    var action = InputActions.FirstOrDefault(a => a.Key.ToLowerInvariant() == name);
                    if (action == null) continue;
                    var known = (gamepad ? GamepadOptions : KeyboardOptions)
                        .FirstOrDefault(o => o.Key.Equals(v, StringComparison.OrdinalIgnoreCase));
                    (gamepad ? c.GamepadBindings : c.KeyboardBindings)[action.Key] = known == null ? v : known.Key;
                }
            }
            return c;
        }

        static bool ProfileBool(string value, bool fallback)
        {
            var v = value.ToLowerInvariant();
            if (v == "true" || v == "1" || v == "yes") return true;
            if (v == "false" || v == "0" || v == "no") return false;
            return fallback;
        }

        // Settings saved before Brain Tumbler have no defaults_version. They get the bug fixes, recommended
        // graphics and automatic button prompts once, unless the player had changed the graphics or picked prompts.
        const int DefaultsVersion = 2;

        public static LoadedState LoadAll(string overrideGameDir = null)
        {
            var gameDir = overrideGameDir ?? "";
            var extraArgs = "";
            bool multiplayer = false;
            var fixes = new ModernizationFixesData();
            var controls = new ControlSettingsData();
            var enh = new EnhancedGraphicsData();
            var gameplay = new GameplayData();

            bool configExisted = File.Exists(ConfigPath);
            if (!configExisted) enh = EnhancedGraphicsData.Recommended();
            bool savedControls = false;
            if (configExisted)
            {
                try
                {
                    var root = MiniJson.Parse(File.ReadAllText(ConfigPath)) as IDictionary<string, object>;
                    if (root != null)
                    {
                        if (string.IsNullOrWhiteSpace(gameDir))
                            gameDir = MiniJson.Str(root, "game_dir", "") ?? "";
                        extraArgs = MiniJson.Str(root, "extra_args", "") ?? "";
                        multiplayer = MiniJson.Bool(root, "multiplayer", false);
                        bool oldDefaults = !root.ContainsKey("defaults_version");

                        var f = MiniJson.Dict(root, "fixes");
                        if (f != null)
                        {
                            fixes.UninvertCamera = MiniJson.Bool(f, "uninvert_camera", fixes.UninvertCamera);
                            fixes.DisableSmartCamera = MiniJson.Bool(f, "disable_smart_camera", fixes.DisableSmartCamera);
                            fixes.FixControllerSpin = MiniJson.Bool(f, "fix_controller_spin", fixes.FixControllerSpin);
                            fixes.WindowsHighDpiFix = MiniJson.Bool(f, "windows_high_dpi_fix", fixes.WindowsHighDpiFix);
                            fixes.WindowsCompatMode = MiniJson.Bool(f, "windows_compat_mode", fixes.WindowsCompatMode);
                            fixes.WindowsLimitCpuCores = MiniJson.Bool(f, "windows_limit_cpu_cores", fixes.WindowsLimitCpuCores);
                            fixes.FixRazLines = MiniJson.Bool(f, "fix_raz_lines", fixes.FixRazLines);
                            fixes.FixBoydItems = MiniJson.Bool(f, "fix_boyd_items", fixes.FixBoydItems);
                            fixes.FixFredProps = MiniJson.Bool(f, "fix_fred_props", fixes.FixFredProps);
                            fixes.FixCleaverFire = MiniJson.Bool(f, "fix_cleaver_fire", fixes.FixCleaverFire);
                        }

                        if (oldDefaults) fixes.FixRazLines = fixes.FixBoydItems = fixes.FixFredProps = fixes.FixCleaverFire = true;

                        var g = MiniJson.Dict(root, "gameplay");
                        if (g != null)
                        {
                            gameplay.HostileCampAnimals = MiniJson.Bool(g, "hostile_camp_animals", gameplay.HostileCampAnimals);
                            gameplay.ProtectAnimals = MiniJson.Bool(g, "protect_animals", gameplay.ProtectAnimals);
                            gameplay.EnemiesAttack = MiniJson.Bool(g, "enemies_attack", gameplay.EnemiesAttack);
                            gameplay.OneHitKo = MiniJson.Bool(g, "one_hit_ko", gameplay.OneHitKo);
                            gameplay.DamageTaken = GameplayData.Percent(g, "damage_taken", GameplayData.DamageTakenChoices);
                            gameplay.EnemyHealth = GameplayData.Percent(g, "enemy_health", GameplayData.EnemyHealthChoices);
                            gameplay.EnemySpeed = GameplayData.Percent(g, "enemy_speed", GameplayData.EnemySpeedChoices);
                            gameplay.Gravity = GameplayData.Percent(g, "gravity", GameplayData.GravityChoices);
                            gameplay.PlayerSpeed = GameplayData.Percent(g, "player_speed", GameplayData.PlayerSpeedChoices);
                            gameplay.PlayerSize = GameplayData.Percent(g, "player_size", GameplayData.PlayerSizeChoices);
                            gameplay.RegenerateHealth = MiniJson.Bool(g, "regenerate_health", gameplay.RegenerateHealth);
                            gameplay.UnlimitedLives = MiniJson.Bool(g, "unlimited_lives", gameplay.UnlimitedLives);
                            gameplay.UnlimitedAmmo = MiniJson.Bool(g, "unlimited_ammo", gameplay.UnlimitedAmmo);
                            gameplay.UnlockPowers = MiniJson.Bool(g, "unlock_powers", gameplay.UnlockPowers);
                            gameplay.UnlockItems = MiniJson.Bool(g, "unlock_items", gameplay.UnlockItems);
                        }

                        var c = MiniJson.Dict(root, "controls");
                        if (c != null)
                        {
                            savedControls = true;
                            controls.ModernCamHoriz = MiniJson.Bool(c, "modern_cam_horiz", controls.ModernCamHoriz);
                            controls.ModernCamVert = MiniJson.Bool(c, "modern_cam_vert", controls.ModernCamVert);
                            controls.InvertFpVert = MiniJson.Bool(c, "invert_fp_vert", controls.InvertFpVert);
                            controls.AutoCenterCamera = MiniJson.Bool(c, "auto_center_camera", controls.AutoCenterCamera);
                            controls.AutoLevelCameraPitch = MiniJson.Bool(c, "auto_level_camera_pitch", controls.AutoLevelCameraPitch);
                            controls.EnableRumble = MiniJson.Bool(c, "enable_rumble", controls.EnableRumble);
                            controls.MouseSensitivity = ClampDouble(MiniJson.Double(c, "mouse_sensitivity", controls.MouseSensitivity), 0.1, 2.0);
                            controls.JoystickDeadzone = ClampDouble(MiniJson.Double(c, "joystick_deadzone", controls.JoystickDeadzone), 0.05, 0.4);
                            var pr = (MiniJson.Str(c, "controller_prompts", controls.ControllerPrompts) ?? "auto").Trim().ToLowerInvariant();
                            controls.ControllerPrompts = (pr == "auto" || pr == "xbox" || pr == "playstation" || pr == "switch") ? pr : "original";
                            if (oldDefaults && controls.ControllerPrompts == "original") controls.ControllerPrompts = "auto";
                            controls.ControllerHotplugFix = MiniJson.Bool(c, "controller_hotplug_fix", controls.ControllerHotplugFix);
                            controls.ControllerSwapAbxy = MiniJson.Bool(c, "controller_swap_abxy", controls.ControllerSwapAbxy);
                            var kb = MiniJson.Dict(c, "keyboard_bindings");
                            if (kb != null)
                                foreach (var kv in kb)
                                    controls.KeyboardBindings[kv.Key] = kv.Value == null ? "" : kv.Value.ToString();
                            var gp = MiniJson.Dict(c, "gamepad_bindings");
                            if (gp != null)
                                foreach (var kv in gp)
                                    controls.GamepadBindings[kv.Key] = kv.Value == null ? "" : kv.Value.ToString();
                        }

                        var eg = MiniJson.Dict(root, "enhanced_graphics");
                        if (eg != null)
                        {
                            enh.LodMode = MiniJson.Str(eg, "lod_mode", enh.LodMode) ?? "default";
                            enh.DrawDistanceScale = ClampDouble(MiniJson.Double(eg, "draw_distance_scale", enh.DrawDistanceScale), 1.0, 4.0);
                            enh.FogMode = MiniJson.Str(eg, "fog_mode", enh.FogMode) ?? "default";
                            enh.AnisotropicFiltering = MiniJson.Int(eg, "anisotropic_filtering", enh.AnisotropicFiltering);
                            enh.MsaaSamples = MiniJson.Int(eg, "msaa_samples", enh.MsaaSamples);
                            enh.TextureLodBias = MiniJson.Double(eg, "texture_lod_bias", enh.TextureLodBias);
                            enh.FovOverride = MiniJson.Int(eg, "fov_override", enh.FovOverride);
                            enh.BlurQuality = MiniJson.Int(eg, "blur_quality", enh.BlurQuality);
                            enh.ShadowResolution = MiniJson.Int(eg, "shadow_resolution", enh.ShadowResolution);
                            enh.AlphaToCoverage = MiniJson.Bool(eg, "alpha_to_coverage", enh.AlphaToCoverage);
                            enh.TrilinearFiltering = MiniJson.Bool(eg, "trilinear_filtering", enh.TrilinearFiltering);
                            enh.NoBloom = MiniJson.Bool(eg, "disable_bloom", enh.NoBloom);
                            enh.NoMotionBlur = MiniJson.Bool(eg, "disable_motion_blur", enh.NoMotionBlur);
                        }
                        if (oldDefaults && enh.IsDefault) enh = EnhancedGraphicsData.Recommended();
                    }
                }
                catch (Exception) { }
            }

            if (!IsValidGameDir(gameDir))
            {
                var found = FindGameDir();
                if (!string.IsNullOrEmpty(found)) gameDir = found;
            }

            if (!savedControls)
            {
                var newest = FindProfileInis(gameDir).OrderByDescending(File.GetLastWriteTimeUtc).FirstOrDefault();
                if (newest != null)
                {
                    controls = ReadControlsFromProfile(newest);
                    if (fixes.UninvertCamera)
                    {
                        controls.ModernCamHoriz = true;
                        controls.ModernCamVert = true;
                        controls.InvertFpVert = false;
                    }
                    if (fixes.DisableSmartCamera) controls.AutoCenterCamera = false;
                }
            }

            var settings = LoadDisplaySettings(gameDir);
            if (!configExisted)
            {
                var screen = System.Windows.Forms.Screen.PrimaryScreen.Bounds;
                settings.ScreenWidth = ClampInt(screen.Width, 640, 7680);
                settings.ScreenHeight = ClampInt(screen.Height, 480, 4320);
            }
            int total;
            if (savedControls)
                ApplyProfileFixes(controls, fixes.FixControllerSpin, gameDir, out total);
            else
                total = FindProfileInis(gameDir).Count;
            return new LoadedState
            {
                Settings = settings,
                Fixes = fixes,
                Controls = controls,
                EnhancedGraphics = enh,
                Gameplay = gameplay,
                GameDir = gameDir,
                ExtraArgs = extraArgs,
                Multiplayer = multiplayer,
                ValidGame = IsValidGameDir(gameDir),
                ProfilesFound = total,
                ProfileNames = ListProfileNames(gameDir),
            };
        }

        // Writes beside the file and swaps it in, so a crash can't leave half a config behind
        static void WriteReplacing(string path, string text)
        {
            var tmp = path + ".tmp";
            File.WriteAllText(tmp, text, new UTF8Encoding(false));
            if (File.Exists(path))
                File.Replace(tmp, path, null);
            else
                File.Move(tmp, path);
        }

        public static void SaveAll(
            DisplaySettingsData settings,
            ModernizationFixesData fixes,
            ControlSettingsData controls,
            EnhancedGraphicsData enh,
            GameplayData gameplay,
            string gameDir,
            string extraArgs,
            bool multiplayer,
            out bool validGame,
            out int profilesFound,
            out List<string> profileNames)
        {
            fixes.UninvertCamera = controls.ModernCamHoriz && controls.ModernCamVert && !controls.InvertFpVert;
            fixes.DisableSmartCamera = !controls.AutoCenterCamera;

            var configObj = new Dictionary<string, object>
            {
                { "game_dir", gameDir ?? "" },
                { "extra_args", extraArgs ?? "" },
                { "multiplayer", multiplayer },
                { "defaults_version", DefaultsVersion },
                { "fixes", new Dictionary<string, object>
                    {
                        { "uninvert_camera", fixes.UninvertCamera },
                        { "disable_smart_camera", fixes.DisableSmartCamera },
                        { "fix_controller_spin", fixes.FixControllerSpin },
                        { "windows_high_dpi_fix", fixes.WindowsHighDpiFix },
                        { "windows_compat_mode", fixes.WindowsCompatMode },
                        { "windows_limit_cpu_cores", fixes.WindowsLimitCpuCores },
                        { "fix_raz_lines", fixes.FixRazLines },
                        { "fix_boyd_items", fixes.FixBoydItems },
                        { "fix_fred_props", fixes.FixFredProps },
                        { "fix_cleaver_fire", fixes.FixCleaverFire },
                    }
                },
                { "gameplay", new Dictionary<string, object>
                    {
                        { "hostile_camp_animals", gameplay.HostileCampAnimals },
                        { "protect_animals", gameplay.ProtectAnimals },
                        { "enemies_attack", gameplay.EnemiesAttack },
                        { "one_hit_ko", gameplay.OneHitKo },
                        { "damage_taken", gameplay.DamageTaken },
                        { "enemy_health", gameplay.EnemyHealth },
                        { "enemy_speed", gameplay.EnemySpeed },
                        { "gravity", gameplay.Gravity },
                        { "player_speed", gameplay.PlayerSpeed },
                        { "player_size", gameplay.PlayerSize },
                        { "regenerate_health", gameplay.RegenerateHealth },
                        { "unlimited_lives", gameplay.UnlimitedLives },
                        { "unlimited_ammo", gameplay.UnlimitedAmmo },
                        { "unlock_powers", gameplay.UnlockPowers },
                        { "unlock_items", gameplay.UnlockItems },
                    }
                },
                { "controls", new Dictionary<string, object>
                    {
                        { "modern_cam_horiz", controls.ModernCamHoriz },
                        { "modern_cam_vert", controls.ModernCamVert },
                        { "invert_fp_vert", controls.InvertFpVert },
                        { "auto_center_camera", controls.AutoCenterCamera },
                        { "auto_level_camera_pitch", controls.AutoLevelCameraPitch },
                        { "enable_rumble", controls.EnableRumble },
                        { "mouse_sensitivity", controls.MouseSensitivity },
                        { "joystick_deadzone", controls.JoystickDeadzone },
                        { "controller_prompts", controls.ControllerPrompts },
                        { "controller_hotplug_fix", controls.ControllerHotplugFix },
                        { "controller_swap_abxy", controls.ControllerSwapAbxy },
                        { "keyboard_bindings", controls.KeyboardBindings },
                        { "gamepad_bindings", controls.GamepadBindings },
                    }
                },
                { "enhanced_graphics", new Dictionary<string, object>
                    {
                        { "lod_mode", enh.LodMode },
                        { "draw_distance_scale", enh.DrawDistanceScale },
                        { "fog_mode", enh.FogMode },
                        { "anisotropic_filtering", enh.AnisotropicFiltering },
                        { "msaa_samples", enh.MsaaSamples },
                        { "texture_lod_bias", enh.TextureLodBias },
                        { "fov_override", enh.FovOverride },
                        { "blur_quality", enh.BlurQuality },
                        { "shadow_resolution", enh.ShadowResolution },
                        { "alpha_to_coverage", enh.AlphaToCoverage },
                        { "trilinear_filtering", enh.TrilinearFiltering },
                        { "disable_bloom", enh.NoBloom },
                        { "disable_motion_blur", enh.NoMotionBlur },
                    }
                },
            };

            WriteReplacing(ConfigPath, MiniJson.Write(configObj));
            SaveDisplaySettings(settings, gameDir);
            SyncD3D9Proxy(gameDir, enh, !controls.AutoLevelCameraPitch, gameplay.TweakList(fixes));
            SyncXInputProxy(gameDir, controls);
            ApplyControllerPromptPack(gameDir, controls.ControllerPrompts);
            ApplyProfileFixes(controls, fixes.FixControllerSpin, gameDir, out profilesFound);
            validGame = IsValidGameDir(gameDir);
            profileNames = ListProfileNames(gameDir);
        }

        internal static void PrepareSinglePlayer(ProcessStartInfo start)
        {
            start.EnvironmentVariables.Remove("BRAIN_TUMBLER_MULTIPLAYER");
            start.EnvironmentVariables.Remove("BRAIN_TUMBLER_PASSWORD");

            // Older multiplayer versions start multiplayer unconditionally. Preserve the
            // legacy file beside the game until the multiplayer launcher updates it.
            string proxy = Path.Combine(start.WorkingDirectory, "dinput8.dll");
            string image = MultiplayerImage(proxy);
            if (image == null || image.Contains("BRAIN_TUMBLER_MULTIPLAYER")) return;

            string backup = proxy + ".brain-tumbler-disabled";
            if (File.Exists(backup)) backup += "." + Guid.NewGuid().ToString("N");
            File.Move(proxy, backup);
        }

        // The text in the multiplayer mod's DLL, or null when the file isn't ours
        static string MultiplayerImage(string proxy)
        {
            if (!File.Exists(proxy)) return null;
            var info = new FileInfo(proxy);
            if (info.Length > 64 * 1024 * 1024 || (info.Attributes & FileAttributes.ReparsePoint) != 0) return null;
            string image = Encoding.ASCII.GetString(File.ReadAllBytes(proxy));
            return image.StartsWith("MZ", StringComparison.Ordinal) && image.Contains("brain-tumbler.ini") &&
                image.Contains("brain-tumbler.log") && image.Contains("BRAIN_TUMBLER_MODS_DIR") ? image : null;
        }

        // Takes the multiplayer mod out of the game folder. Lua mods, logs and saves stay, and Multiplayer
        // puts it back. False when it wasn't there.
        internal static bool RemoveMultiplayer(string gameDir)
        {
            string proxy = Path.Combine(gameDir, "dinput8.dll");
            if (MultiplayerImage(proxy) == null) return false;
            File.Delete(proxy);
            File.Delete(Path.Combine(gameDir, "brain-tumbler.ini"));
            return true;
        }

        public static void LaunchGame(
            DisplaySettingsData settings,
            ModernizationFixesData fixes,
            ControlSettingsData controls,
            EnhancedGraphicsData enh,
            GameplayData gameplay,
            string gameDir,
            string extraArgs,
            string cutLevel = "")
        {
            bool valid;
            int total;
            List<string> names;
            SaveAll(settings, fixes, controls, enh, gameplay, gameDir, extraArgs, false, out valid, out total, out names);
            if (!valid)
                throw new InvalidOperationException("Choose your Psychonauts install folder first.");
            var tweaks = gameplay.TweakList(fixes);
            if (cutLevel != "")
            {
                tweaks = ("cut_level_" + cutLevel + "," + tweaks).TrimEnd(',');
                if (!SyncD3D9Proxy(gameDir, enh, !controls.AutoLevelCameraPitch, tweaks))
                    throw new InvalidOperationException("This level needs " + ProductInfo.Name + "'s graphics library, and it couldn't be put in the game folder. Another mod's d3d9.dll may be there.");
            }

            var exe = Path.Combine(gameDir, "Psychonauts.exe");
            var psi = new ProcessStartInfo
            {
                FileName = exe,
                WorkingDirectory = gameDir,
                Arguments = extraArgs ?? "",
                UseShellExecute = false,
            };

            // Override any RUNASADMIN AppCompatFlags\Layers entry written by GOG's offline installer
            // so Psychonauts.exe launches as the standard user without ERROR_ELEVATION_REQUIRED (740).
            var compat = new List<string> { "RunAsInvoker" };
            if (fixes.WindowsHighDpiFix) compat.Add("HIGHDPIAWARE");
            if (fixes.WindowsCompatMode) compat.Add("WINXPSP3");
            psi.EnvironmentVariables["__COMPAT_LAYER"] = string.Join(" ", compat);

            if (!enh.IsDefault || !controls.AutoLevelCameraPitch || tweaks != "")
            {
                foreach (var kv in enh.BuildEnvVars())
                    psi.EnvironmentVariables[kv.Key] = kv.Value;
                if (!controls.AutoLevelCameraPitch)
                    psi.EnvironmentVariables["PSY_CAM_NO_AUTO_LEVEL"] = "1";
                if (tweaks != "")
                    psi.EnvironmentVariables["PSY_TWEAKS"] = tweaks;
            }
            if (controls.ControllerHotplugFix || controls.ControllerSwapAbxy)
            {
                psi.EnvironmentVariables["PSY_CTRL_HOTPLUG"] = controls.ControllerHotplugFix ? "1" : "0";
                psi.EnvironmentVariables["PSY_CTRL_SWAP_ABXY"] = controls.ControllerSwapAbxy ? "1" : "0";
            }

            PrepareSinglePlayer(psi);
            var proc = Process.Start(psi);
            if (proc == null)
                throw new InvalidOperationException("Could not start Psychonauts.exe.");
            if (fixes.WindowsLimitCpuCores)
            {
                try { proc.ProcessorAffinity = (IntPtr)0x3; } catch (Exception) { }
            }
        }

        internal static bool IsTrustedUrl(string url)
        {
            Uri uri;
            if (string.IsNullOrEmpty(url) || !Uri.TryCreate(url, UriKind.Absolute, out uri))
                return false;
            return string.Equals(uri.Scheme, "https", StringComparison.OrdinalIgnoreCase) && AllowedHosts.Contains(uri.Host);
        }

        static Tuple<int, int, int, int, int> ParseSemver(string tag)
        {
            // A test build's label, like +128.7120afe, doesn't make it newer
            var clean = (tag ?? "").Trim().TrimStart('v', 'V').Split('+')[0];
            var parts = clean.Split(new[] { '-' }, 2);
            var nums = parts[0].Split('.').Select(p => { int n; return int.TryParse(p, out n) ? n : 0; }).ToArray();
            int maj = nums.Length > 0 ? nums[0] : 0;
            int min = nums.Length > 1 ? nums[1] : 0;
            int pat = nums.Length > 2 ? nums[2] : 0;
            if (parts.Length < 2) return Tuple.Create(maj, min, pat, 3, 0);
            var pre = parts[1].ToLowerInvariant();
            int rank = pre.StartsWith("rc") ? 2 : pre.StartsWith("beta") ? 1 : 0;
            var digits = new string(pre.Where(char.IsDigit).ToArray());
            int d;
            return Tuple.Create(maj, min, pat, rank, int.TryParse(digits, out d) ? d : 0);
        }

        internal static int CompareVersions(string a, string b)
        {
            return Comparer<Tuple<int, int, int, int, int>>.Default.Compare(ParseSemver(a), ParseSemver(b));
        }

        // The player's choice in the menu. Until they make one, only test versions are offered test versions.
        // It's kept beside Appearance, because saving the settings rewrites config.json.
        public static bool TestVersions
        {
            get
            {
                try
                {
                    using (var key = Registry.CurrentUser.OpenSubKey(@"Software\BrainTumbler"))
                    {
                        var choice = key == null ? null : key.GetValue("TestVersions") as int?;
                        if (choice.HasValue) return choice.Value != 0;
                    }
                }
                catch (Exception) { }
                return ProductInfo.Version.Contains("-");
            }
            set
            {
                using (var key = Registry.CurrentUser.CreateSubKey(@"Software\BrainTumbler"))
                    key.SetValue("TestVersions", value ? 1 : 0, RegistryValueKind.DWord);
            }
        }

        public static ReleaseUpdateInfo CheckForUpdate(bool testVersions)
        {
            return FindRelease(ProductInfo.RepoSlug, "v" + ProductInfo.Version, testVersions, "Brain_Tumbler_");
        }

        // The newest release of a repository after `newerThan`, with its Windows installer, or null
        internal static ReleaseUpdateInfo FindRelease(string repoSlug, string newerThan, bool prereleases, string assetPrefix = "")
        {
            var releasesUrl = "https://github.com/" + repoSlug + "/releases";
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            string raw;
            using (var wc = new WebClient())
            {
                wc.Headers[HttpRequestHeader.UserAgent] = "BrainTumbler/" + ProductInfo.Version;
                wc.Headers[HttpRequestHeader.Accept] = "application/vnd.github+json";
                wc.Encoding = Encoding.UTF8;
                raw = wc.DownloadString("https://api.github.com/repos/" + repoSlug + "/releases?per_page=10");
            }

            var list = MiniJson.Parse(raw) as List<object>;
            if (list == null) return null;
            var bestVer = ParseSemver(newerThan);
            ReleaseUpdateInfo bestInfo = null;

            foreach (var item in list)
            {
                var rel = item as IDictionary<string, object>;
                if (rel == null || MiniJson.Bool(rel, "draft") || (!prereleases && MiniJson.Bool(rel, "prerelease"))) continue;
                var tag = (MiniJson.Str(rel, "tag_name", "") ?? "").Trim();
                if (string.IsNullOrEmpty(tag)) continue;
                var ver = ParseSemver(tag);
                if (Comparer<Tuple<int, int, int, int, int>>.Default.Compare(ver, bestVer) <= 0) continue;

                var htmlUrl = MiniJson.Str(rel, "html_url", releasesUrl);
                if (!IsTrustedUrl(htmlUrl)) htmlUrl = releasesUrl;

                // A release with files, but none of this app's, is the other app's.
                var names = MiniJson.List(rel, "assets").OfType<IDictionary<string, object>>().Select(a => MiniJson.Str(a, "name", "") ?? "").ToList();
                if (names.Count > 0 && !names.Any(n => n.StartsWith(assetPrefix, StringComparison.OrdinalIgnoreCase))) continue;

                var info = new ReleaseUpdateInfo { Tag = tag, HtmlUrl = htmlUrl, Prerelease = MiniJson.Bool(rel, "prerelease") };
                foreach (var aObj in MiniJson.List(rel, "assets"))
                {
                    var a = aObj as IDictionary<string, object>;
                    if (a == null) continue;
                    var name = MiniJson.Str(a, "name", "") ?? "";
                    var dl = MiniJson.Str(a, "browser_download_url", "") ?? "";
                    if (name.EndsWith("_Windows_Setup.exe", StringComparison.OrdinalIgnoreCase)
                        && (string.IsNullOrEmpty(assetPrefix) || name.StartsWith(assetPrefix, StringComparison.OrdinalIgnoreCase))
                        && IsTrustedUrl(dl))
                    {
                        var digest = MiniJson.Str(a, "digest", "") ?? "";
                        info.AssetName = name;
                        info.AssetUrl = dl;
                        info.Size = MiniJson.Long(a, "size", 0);
                        info.Sha256 = digest.StartsWith("sha256:", StringComparison.Ordinal) ? digest.Substring(7).ToLowerInvariant() : "";
                        break;
                    }
                }
                bestVer = ver;
                bestInfo = info;
            }
            return bestInfo;
        }

        // Downloads a release's installer and checks it against the SHA-256 GitHub published for it
        internal static void DownloadVerified(ReleaseUpdateInfo upd, string setupPath)
        {
            if (!Regex.IsMatch(upd.Sha256 ?? "", "^[0-9a-f]{64}$"))
                throw new InvalidOperationException(upd.Tag + " has no checksum to verify the download, so it won't be installed.");
            ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
            using (var wc = new WebClient())
            {
                wc.Headers[HttpRequestHeader.UserAgent] = "BrainTumbler/" + ProductInfo.Version;
                wc.DownloadFile(upd.AssetUrl, setupPath);
            }

            using (var sha = SHA256.Create())
            using (var fs = File.OpenRead(setupPath))
            {
                var actual = BitConverter.ToString(sha.ComputeHash(fs)).Replace("-", "").ToLowerInvariant();
                if (!string.Equals(actual, upd.Sha256, StringComparison.OrdinalIgnoreCase))
                {
                    try { File.Delete(setupPath); } catch (Exception) { }
                    throw new InvalidOperationException("Downloaded installer failed SHA-256 verification.");
                }
            }
        }

        public static void DownloadAndRunUpdate(ReleaseUpdateInfo upd)
        {
            if (upd == null || !upd.CanSelfInstall || !IsTrustedUrl(upd.AssetUrl))
                throw new InvalidOperationException("No trusted Windows Setup installer was found for this release.");

            var tmpDir = Path.Combine(Path.GetTempPath(), "BrainTumbler-update-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(tmpDir);
            var safeName = Regex.Replace(Path.GetFileName(upd.AssetName), @"[^A-Za-z0-9._-]", "_");
            var setupPath = Path.Combine(tmpDir, safeName);

            DownloadVerified(upd, setupPath);

            var appDir = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\');
            var args = "/install /open /keepshortcuts /dir=\"" + appDir + "\" /waitpid=" + Process.GetCurrentProcess().Id;
            Process.Start(new ProcessStartInfo(setupPath, args)
            {
                UseShellExecute = false,
                WorkingDirectory = tmpDir,
            });
        }
    }
}
