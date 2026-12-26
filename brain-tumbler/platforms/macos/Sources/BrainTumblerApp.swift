import AppKit
import CoreGraphics
import CryptoKit
import Foundation
import GameController
import SwiftUI

enum LauncherTab: String, CaseIterable, Identifiable {
    case display = "Display"
    case graphics = "Graphics"
    case controls = "Controls"
    case gameplay = "Gameplay"
    case fixes = "Fixes"
    case launch = "Launch"
    case hosting = "Hosting"
    case cutContent = "Cut Content"

    var id: String { rawValue }

    var icon: String {
        switch self {
        case .display: return "display"
        case .graphics: return "sparkles"
        case .controls: return "gamecontroller"
        case .gameplay: return "slider.horizontal.3"
        case .fixes: return "wrench.and.screwdriver"
        case .launch: return "play.circle"
        case .hosting: return "person.3"
        case .cutContent: return "opticaldisc"
        }
    }

    var shortcut: KeyEquivalent {
        switch self {
        case .display: return "1"
        case .graphics: return "2"
        case .controls: return "3"
        case .gameplay: return "4"
        case .fixes: return "5"
        case .launch: return "6"
        case .hosting: return "7"
        case .cutContent: return "8"
        }
    }
}

struct DisplaySettingsData: Codable, Equatable {
    var screen_width: Int = 1280
    var screen_height: Int = 800
    var fullscreen: Bool = true
    var vsync: Bool = false
    var fsaa: Bool = true
    var fsfx: Bool = true
    var advanced_shading: Bool = true
    var shadows: Bool = true
    var gamma_correction: Double = 1.0
}

struct ModernizationFixesData: Codable, Equatable {
    var uninvert_camera: Bool = true
    var disable_smart_camera: Bool = true
    var fix_controller_spin: Bool = true
    var macos_disable_retina_hidpi: Bool = false
    var macos_disable_steam_overlay: Bool = true
    // Bugs in the original game's scripts, fixed while it runs (shared/tweaks/tweaks.lua)
    var fix_raz_lines: Bool = true
    var fix_boyd_items: Bool = true
    var fix_fred_props: Bool = true
    var fix_cleaver_fire: Bool = true

    static let bugFixes: [WritableKeyPath<ModernizationFixesData, Bool>] =
        [\.fix_raz_lines, \.fix_boyd_items, \.fix_fred_props, \.fix_cleaver_fire]

    var bugFixesOn: Int { Self.bugFixes.filter { self[keyPath: $0] }.count }

    var allBugFixes: Bool {
        get { bugFixesOn == Self.bugFixes.count }
        set { for fix in Self.bugFixes { self[keyPath: fix] = newValue } }
    }
}

/// Single-player options. The defaults are the original game.
struct GameplayData: Equatable {
    /// Percentages of the original game. The choices are the same in multiplayer (shared/tweaks/options.json).
    static let percentChoices: [String: [(Int, String)]] = [
        "damage_taken": [(0, "None"), (50, "0.5x"), (100, "1x"), (150, "1.5x"), (200, "2x"), (300, "3x"), (400, "4x")],
        "enemy_health": [(50, "0.5x"), (100, "1x"), (150, "1.5x"), (200, "2x"), (300, "3x"), (500, "5x")],
        "enemy_speed": [(75, "0.75x"), (100, "1x"), (125, "1.25x"), (150, "1.5x"), (200, "2x")],
        "gravity": [(50, "Moon"), (75, "Low"), (100, "Normal"), (150, "Heavy")],
        "player_speed": [(75, "Slow"), (100, "Normal"), (125, "Fast"), (150, "Turbo"), (200, "Hyper")],
        "player_size": [(55, "Tiny"), (75, "Small"), (100, "Normal"), (135, "Big"), (165, "Giant")],
    ]

    var hostile_camp_animals: Bool = true
    var protect_animals: Bool = false
    var enemies_attack: Bool = true
    var enemy_health: Int = 100
    var enemy_speed: Int = 100
    var one_hit_ko: Bool = false
    var gravity: Int = 100
    var player_speed: Int = 100
    var player_size: Int = 100
    var damage_taken: Int = 100
    var regenerate_health: Bool = false
    var unlimited_lives: Bool = false
    var unlimited_ammo: Bool = false
    var unlock_powers: Bool = false
    var unlock_items: Bool = false

    /// The PSY_TWEAKS value, which is empty when the game should run unchanged.
    /// The names are the ones that shared/tweaks/tweaks.lua checks.
    func tweakList(fixes: ModernizationFixesData) -> String {
        let options: [(String, Bool)] = [
            ("peaceful_predators", !hostile_camp_animals),
            ("protect_animals", protect_animals),
            ("peaceful_enemies", !enemies_attack),
            ("one_hit_ko", one_hit_ko),
            ("damage_\(damage_taken)", damage_taken != 100),
            ("enemy_health_\(enemy_health)", enemy_health != 100),
            ("enemy_speed_\(enemy_speed)", enemy_speed != 100),
            ("gravity_\(gravity)", gravity != 100),
            ("player_speed_\(player_speed)", player_speed != 100),
            ("player_size_\(player_size)", player_size != 100),
            ("regenerate_health", regenerate_health),
            ("unlimited_lives", unlimited_lives),
            ("unlimited_ammo", unlimited_ammo),
            ("unlock_powers", unlock_powers),
            ("unlock_items", unlock_items),
            ("fix_raz_lines", fixes.fix_raz_lines),
            ("fix_boyd_items", fixes.fix_boyd_items),
            ("fix_fred_props", fixes.fix_fred_props),
            ("fix_cleaver_fire", fixes.fix_cleaver_fire),
        ]
        return options.filter { $0.1 }.map { $0.0 }.joined(separator: ",")
    }

    static func percent(_ saved: [String: Any], _ name: String) -> Int {
        let value = saved[name] as? Int ?? 100
        return percentChoices[name, default: []].contains { $0.0 == value } ? value : 100
    }
}

struct EnhancedGraphicsData: Codable, Equatable {
    var lod_mode: String = "default"
    var draw_distance_scale: Double = 1.0
    var fog_mode: String = "default"
    var anisotropic_filtering: Int = 0
    var texture_lod_bias: Double = 0.0
    var fov_override: Int = 0
    var blur_quality: Int = 1
    var shadow_resolution: Int = 1
    var alpha_to_coverage: Bool = false
    var trilinear_filtering: Bool = false
    var disable_bloom: Bool = false
    var disable_motion_blur: Bool = false
    var disable_screen_distortion: Bool = false

    /// What new installs and Reset to Recommended use. The same on every platform.
    static let recommended = EnhancedGraphicsData(
        lod_mode: "max",
        draw_distance_scale: 4.0,
        fog_mode: "minimal",
        anisotropic_filtering: 16,
        fov_override: 115,
        blur_quality: 8,
        shadow_resolution: 8,
        alpha_to_coverage: true,
        trilinear_filtering: true
    )

    var isDefault: Bool {
        lod_mode == "default"
            && abs(draw_distance_scale - 1.0) < 0.01
            && fog_mode == "default"
            && anisotropic_filtering == 0
            && abs(texture_lod_bias) < 0.01
            && fov_override == 0
            && blur_quality == 1
            && shadow_resolution == 1
            && !alpha_to_coverage
            && !trilinear_filtering
            && !disable_bloom
            && !disable_motion_blur
            && !disable_screen_distortion
    }

    func envVars() -> [String: String] {
        [
            "PSY_GFX_LOD": lod_mode,
            "PSY_GFX_DRAW_DIST": String(format: "%.2f", draw_distance_scale),
            "PSY_GFX_FOG": fog_mode,
            "PSY_GFX_AF": "\(anisotropic_filtering)",
            "PSY_GFX_MIP_BIAS": String(format: "%.2f", texture_lod_bias),
            "PSY_GFX_FOV": "\(fov_override)",
            "PSY_GFX_BLUR_QUALITY": "\(blur_quality)",
            "PSY_GFX_SHADOW_RES": "\(shadow_resolution)",
            "PSY_GFX_ALPHA_TO_COV": alpha_to_coverage ? "1" : "0",
            "PSY_GFX_TRILINEAR": trilinear_filtering ? "1" : "0",
            "PSY_GFX_NO_BLOOM": disable_bloom ? "1" : "0",
            "PSY_GFX_NO_MOTION_BLUR": disable_motion_blur ? "1" : "0",
            "PSY_GFX_NO_DISTORTION": disable_screen_distortion ? "1" : "0",
        ]
    }
}

struct ControlSettingsData: Codable, Equatable {
    var modern_cam_horiz: Bool = true
    var modern_cam_vert: Bool = true
    var invert_fp_vert: Bool = false
    var auto_center_camera: Bool = false
    var auto_level_camera_pitch: Bool = false
    var enable_rumble: Bool = true
    var mouse_sensitivity: Double = 0.50
    var joystick_deadzone: Double = 0.15
    var controller_prompts: String = "auto"
    var controller_hotplug_fix: Bool = true
    var controller_swap_abxy: Bool = false
    var keyboard_bindings: [String: String] = ControlPresets.modernKeyboard
    var gamepad_bindings: [String: String] = ControlPresets.modernGamepad
}

extension ControlSettingsData {
    init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        modern_cam_horiz = try c.decodeIfPresent(Bool.self, forKey: .modern_cam_horiz) ?? true
        modern_cam_vert = try c.decodeIfPresent(Bool.self, forKey: .modern_cam_vert) ?? true
        invert_fp_vert = try c.decodeIfPresent(Bool.self, forKey: .invert_fp_vert) ?? false
        auto_center_camera = try c.decodeIfPresent(Bool.self, forKey: .auto_center_camera) ?? false
        auto_level_camera_pitch = try c.decodeIfPresent(Bool.self, forKey: .auto_level_camera_pitch) ?? false
        enable_rumble = try c.decodeIfPresent(Bool.self, forKey: .enable_rumble) ?? true
        mouse_sensitivity = try c.decodeIfPresent(Double.self, forKey: .mouse_sensitivity) ?? 0.50
        joystick_deadzone = try c.decodeIfPresent(Double.self, forKey: .joystick_deadzone) ?? 0.15
        let rawPrompts = (try c.decodeIfPresent(String.self, forKey: .controller_prompts) ?? "auto").lowercased()
        controller_prompts = ["auto", "original", "xbox", "playstation", "switch"].contains(rawPrompts) ? rawPrompts : "original"
        controller_hotplug_fix = try c.decodeIfPresent(Bool.self, forKey: .controller_hotplug_fix) ?? true
        controller_swap_abxy = try c.decodeIfPresent(Bool.self, forKey: .controller_swap_abxy) ?? false
        keyboard_bindings = try c.decodeIfPresent([String: String].self, forKey: .keyboard_bindings) ?? ControlPresets.modernKeyboard
        gamepad_bindings = try c.decodeIfPresent([String: String].self, forKey: .gamepad_bindings) ?? ControlPresets.modernGamepad
    }
}

struct ActionCatalogItem: Identifiable, Equatable {
    let key: String
    let label: String
    let group: String
    var id: String { key }
}

struct TokenOptionItem: Identifiable, Equatable {
    let token: String
    let label: String
    var id: String { token }
}

enum ControlPresets {
    static let actions: [ActionCatalogItem] = [
        .init(key: "MoveForward", label: "Move Forward", group: "movement"),
        .init(key: "MoveBackward", label: "Move Backward", group: "movement"),
        .init(key: "MoveLeft", label: "Strafe Left", group: "movement"),
        .init(key: "MoveRight", label: "Strafe Right", group: "movement"),
        .init(key: "Jump", label: "Jump / Double Jump / Glide", group: "actions"),
        .init(key: "Attack", label: "Melee Attack / PSI-Punch", group: "actions"),
        .init(key: "Use", label: "Interact / Talk / Pick Up", group: "actions"),
        .init(key: "Cancel", label: "Cancel / Put Away", group: "actions"),
        .init(key: "LockOn/Float", label: "Lock-On / Levitation Ball", group: "actions"),
        .init(key: "FirstPerson", label: "First-Person Look / Aim", group: "actions"),
        .init(key: "PsiPower1", label: "PSI Power Slot 1", group: "psi"),
        .init(key: "PsiPower2", label: "PSI Power Slot 2", group: "psi"),
        .init(key: "PsiPower3", label: "PSI Power Slot 3", group: "psi"),
        .init(key: "InventoryMenu", label: "Inventory Ring", group: "menus"),
        .init(key: "PsiPowersMenu", label: "PSI Powers Ring", group: "menus"),
        .init(key: "Stats", label: "Cadet Stats", group: "menus"),
        .init(key: "Journal", label: "Pause / Journal", group: "menus"),
    ]

    static let keyboardOptions: [TokenOptionItem] = [
        .init(token: "LeftMouse", label: "Left Mouse"),
        .init(token: "RightMouse", label: "Right Mouse"),
        .init(token: "MiddleMouse", label: "Middle Mouse"),
        .init(token: "W", label: "W"), .init(token: "A", label: "A"),
        .init(token: "S", label: "S"), .init(token: "D", label: "D"),
        .init(token: "E", label: "E"), .init(token: "F", label: "F"),
        .init(token: "Q", label: "Q"), .init(token: "R", label: "R"),
        .init(token: "C", label: "C"), .init(token: "V", label: "V"),
        .init(token: "X", label: "X"), .init(token: "Z", label: "Z"),
        .init(token: "G", label: "G"), .init(token: "T", label: "T"),
        .init(token: "B", label: "B"),
        .init(token: "Spacebar", label: "Spacebar"),
        .init(token: "LShift", label: "Left Shift"),
        .init(token: "LCtrl", label: "Left Ctrl"),
        .init(token: "LAlt", label: "Left Alt"),
        .init(token: "Tab", label: "Tab"),
        .init(token: "Escape", label: "Escape"),
        .init(token: "Enter", label: "Enter"),
        .init(token: "Backspace", label: "Backspace"),
        .init(token: "1", label: "1"), .init(token: "2", label: "2"),
        .init(token: "3", label: "3"), .init(token: "4", label: "4"),
        .init(token: "5", label: "5"), .init(token: "6", label: "6"),
        .init(token: "7", label: "7"), .init(token: "8", label: "8"),
        .init(token: "9", label: "9"), .init(token: "0", label: "0"),
        .init(token: "RShift", label: "Right Shift"),
        .init(token: "RCtrl", label: "Right Ctrl"),
        .init(token: "RAlt", label: "Right Alt"),
        .init(token: "Up", label: "Arrow Up"),
        .init(token: "Down", label: "Arrow Down"),
        .init(token: "Left", label: "Arrow Left"),
        .init(token: "Right", label: "Arrow Right"),
        .init(token: "H", label: "H"), .init(token: "I", label: "I"),
        .init(token: "J", label: "J"), .init(token: "K", label: "K"),
        .init(token: "L", label: "L"), .init(token: "M", label: "M"),
        .init(token: "N", label: "N"), .init(token: "O", label: "O"),
        .init(token: "P", label: "P"), .init(token: "U", label: "U"),
        .init(token: "Y", label: "Y"),
        .init(token: "F1", label: "F1"), .init(token: "F2", label: "F2"),
        .init(token: "F3", label: "F3"), .init(token: "F4", label: "F4"),
        .init(token: "F5", label: "F5"), .init(token: "F6", label: "F6"),
        .init(token: "F7", label: "F7"), .init(token: "F8", label: "F8"),
        .init(token: "F9", label: "F9"), .init(token: "F10", label: "F10"),
        .init(token: "Numpad0", label: "Numpad 0"),
        .init(token: "Numpad1", label: "Numpad 1"),
        .init(token: "Numpad2", label: "Numpad 2"),
        .init(token: "Numpad3", label: "Numpad 3"),
        .init(token: "Numpad4", label: "Numpad 4"),
        .init(token: "Numpad5", label: "Numpad 5"),
        .init(token: "Numpad6", label: "Numpad 6"),
        .init(token: "Numpad7", label: "Numpad 7"),
        .init(token: "Numpad8", label: "Numpad 8"),
        .init(token: "Numpad9", label: "Numpad 9"),
    ]

    static let gamepadOptions: [TokenOptionItem] = [
        .init(token: "Joy1", label: "A / Cross (Joy1)"),
        .init(token: "Joy2", label: "B / Circle (Joy2)"),
        .init(token: "Joy3", label: "X / Square (Joy3)"),
        .init(token: "Joy4", label: "Y / Triangle (Joy4)"),
        .init(token: "Joy5", label: "LB / L1 Bumper (Joy5)"),
        .init(token: "Joy6", label: "RB / R1 Bumper (Joy6)"),
        .init(token: "DPadUp", label: "D-Pad Up"),
        .init(token: "DPadDown", label: "D-Pad Down"),
        .init(token: "DPadLeft", label: "D-Pad Left"),
        .init(token: "DPadRight", label: "D-Pad Right"),
        .init(token: "Joy7", label: "View / Select (Joy7)"),
        .init(token: "Joy8", label: "Menu / Start (Joy8)"),
        .init(token: "Joy9", label: "L3 / Guide (Joy9)"),
        .init(token: "Joy10", label: "Stick Click (Joy10)"),
        .init(token: "Joy11", label: "Stick Click (Joy11)"),
        .init(token: "Joy12", label: "Stick Click (Joy12)"),
        .init(token: "Joy13", label: "Joy13"),
        .init(token: "Joy14", label: "Joy14"),
        .init(token: "Joy15", label: "Joy15"),
        .init(token: "Joy16", label: "Joy16"),
        .init(token: "Up", label: "Arrow Up"),
        .init(token: "Down", label: "Arrow Down"),
        .init(token: "Left", label: "Arrow Left"),
        .init(token: "Right", label: "Arrow Right"),
    ]

    static let modernKeyboard: [String: String] = [
        "MoveForward": "W", "MoveBackward": "S", "MoveLeft": "A", "MoveRight": "D",
        "Jump": "Spacebar", "Attack": "LeftMouse", "Use": "E", "Cancel": "C",
        "LockOn/Float": "LShift", "FirstPerson": "V",
        "PsiPower1": "RightMouse", "PsiPower2": "Q", "PsiPower3": "F",
        "InventoryMenu": "1", "PsiPowersMenu": "2", "Stats": "Tab", "Journal": "Escape",
    ]

    static let classicKeyboard: [String: String] = [
        "MoveForward": "W", "MoveBackward": "S", "MoveLeft": "A", "MoveRight": "D",
        "Jump": "Spacebar", "Attack": "LeftMouse", "Use": "F", "Cancel": "X",
        "LockOn/Float": "LShift", "FirstPerson": "Z",
        "PsiPower1": "RightMouse", "PsiPower2": "Q", "PsiPower3": "E",
        "InventoryMenu": "1", "PsiPowersMenu": "2", "Stats": "Tab", "Journal": "Escape",
    ]

    static let esdfKeyboard: [String: String] = [
        "MoveForward": "E", "MoveBackward": "D", "MoveLeft": "S", "MoveRight": "F",
        "Jump": "Spacebar", "Attack": "LeftMouse", "Use": "R", "Cancel": "C",
        "LockOn/Float": "LShift", "FirstPerson": "V",
        "PsiPower1": "RightMouse", "PsiPower2": "W", "PsiPower3": "G",
        "InventoryMenu": "1", "PsiPowersMenu": "2", "Stats": "Tab", "Journal": "Escape",
    ]

    static let modernGamepad: [String: String] = [
        "MoveForward": "Up", "MoveBackward": "Down", "MoveLeft": "Left", "MoveRight": "Right",
        "Jump": "Joy1", "Attack": "Joy3", "Use": "Joy4", "Cancel": "Joy2",
        "LockOn/Float": "Joy5", "FirstPerson": "Joy10",
        "PsiPower1": "Joy6", "PsiPower2": "DPadUp", "PsiPower3": "DPadDown",
        "InventoryMenu": "DPadLeft", "PsiPowersMenu": "DPadRight",
        "Stats": "Joy7", "Journal": "Joy8",
    ]

    static let classicGamepad: [String: String] = [
        "MoveForward": "Up", "MoveBackward": "Down", "MoveLeft": "Left", "MoveRight": "Right",
        "Jump": "Joy2", "Attack": "Joy1", "Use": "Joy4", "Cancel": "Joy3",
        "LockOn/Float": "Joy5", "FirstPerson": "Joy12",
        "PsiPower1": "Joy6", "PsiPower2": "Joy7", "PsiPower3": "Joy8",
        "InventoryMenu": "DPadLeft", "PsiPowersMenu": "DPadRight",
        "Stats": "Joy11", "Journal": "Joy9",
    ]
}

struct ResolutionOption: Identifiable, Hashable {
    let id: String
    let label: String
    let width: Int?
    let height: Int?
    let isDisplaySupported: Bool

    static let custom = ResolutionOption(
        id: "custom",
        label: "Custom",
        width: nil,
        height: nil,
        isDisplaySupported: false
    )
}

enum MacDisplayModes {
    static func detect() -> (recommended: (Int, Int)?, supported: [(Int, Int)]) {
        var screenSize: (Int, Int)? = nil
        if let screen = NSScreen.main {
            let w = Int(round(screen.frame.width))
            let h = Int(round(screen.frame.height))
            if w >= 640 && h >= 480 {
                screenSize = (w, h)
            }
        }

        var seen = Set<String>()
        var modes: [(Int, Int)] = []

        let modeOpts: CFDictionary = [kCGDisplayShowDuplicateLowResolutionModes: kCFBooleanTrue] as CFDictionary
        if let rawModes = CGDisplayCopyAllDisplayModes(CGMainDisplayID(), modeOpts) as? [CGDisplayMode] {
            for mode in rawModes {
                let w = mode.width
                let h = mode.height
                guard w >= 800 && h >= 600 else { continue }
                let key = "\(w)x\(h)"
                if seen.insert(key).inserted {
                    modes.append((w, h))
                }
            }
        }

        modes.sort { a, b in
            if a.0 != b.0 { return a.0 > b.0 }
            return a.1 > b.1
        }

        var recommended: (Int, Int)? = nil
        if let s = screenSize, seen.contains("\(s.0)x\(s.1)") {
            recommended = s
        } else if seen.contains("1280x800") {
            recommended = (1280, 800)
        } else {
            recommended = modes.first
        }
        return (recommended, modes)
    }

    static func buildOptions() -> (recommended: (Int, Int)?, supportedSet: Set<String>, options: [ResolutionOption]) {
        let info = detect()
        var supportedSet = Set<String>()
        var options: [ResolutionOption] = []
        var addedKeys = Set<String>()

        for (w, h) in info.supported {
            let key = "\(w)x\(h)"
            supportedSet.insert(key)
            addedKeys.insert(key)
            let isRec = (info.recommended?.0 == w && info.recommended?.1 == h)
            let suffix = isRec ? " (Recommended ★)" : " (Fullscreen ★)"
            options.append(ResolutionOption(
                id: key,
                label: "\(w) × \(h)\(suffix)",
                width: w,
                height: h,
                isDisplaySupported: true
            ))
        }

        let standardPresets: [(Int, Int, String)] = [
            (1280, 720, "1280 × 720 (720p)"),
            (1280, 800, "1280 × 800 (16:10)"),
            (1920, 1080, "1920 × 1080 (1080p)"),
            (2560, 1440, "2560 × 1440 (1440p)"),
            (3840, 2160, "3840 × 2160 (4K)"),
        ]
        for (w, h, label) in standardPresets {
            let key = "\(w)x\(h)"
            if addedKeys.insert(key).inserted {
                options.append(ResolutionOption(
                    id: key,
                    label: label,
                    width: w,
                    height: h,
                    isDisplaySupported: false
                ))
            }
        }

        options.append(.custom)
        return (info.recommended, supportedSet, options)
    }
}

struct ReleaseUpdate: Equatable {
    let tag: String
    let title: String
    let htmlURL: String
    let assetName: String
    let assetURL: String
    let sha256: String
    let prerelease: Bool

    var label: String { prerelease ? "\(tag) (test version)" : tag }

    var hasInstaller: Bool {
        !assetURL.isEmpty && assetName.lowercased().hasSuffix(".dmg")
    }

    var canSelfInstall: Bool {
        hasInstaller && sha256.range(of: "^[0-9a-f]{64}$", options: .regularExpression) != nil
    }
}

/// 100% pure native Swift backend for macOS (zero Python dependency, zero Accessibility prompts).
enum MacLauncherCore {
    static let repo = "coreydwillis/brain-tumbler"
    static let allowedHosts: Set<String> = [
        "github.com",
        "api.github.com",
        "objects.githubusercontent.com",
        "release-assets.githubusercontent.com",
        "github-releases.githubusercontent.com",
    ]

    static var currentVersion: String {
        (Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String) ?? "1.0.0"
    }

    static var psychonautsDataDir: URL {
        FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Application Support/Psychonauts", isDirectory: true)
    }

    static var displaySettingsURL: URL {
        psychonautsDataDir.appendingPathComponent("DisplaySettings.ini")
    }

    static var launcherConfigURL: URL {
        FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Application Support/BrainTumbler/config.json")
    }

    static func isValidGameDir(_ path: String) -> Bool {
        let trimmed = path.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return false }
        let url = URL(fileURLWithPath: trimmed)
        let fm = FileManager.default
        var isDir: ObjCBool = false
        guard fm.fileExists(atPath: url.path, isDirectory: &isDir), isDir.boolValue else { return false }
        if url.pathExtension.lowercased() == "app" { return true }
        return fm.fileExists(atPath: url.appendingPathComponent("Psychonauts.app").path)
    }

    static func findGameDir() -> String {
        let home = FileManager.default.homeDirectoryForCurrentUser
        let candidates = [
            "/Applications/Psychonauts.app",
            home.appendingPathComponent("Applications/Psychonauts.app").path,
            home.appendingPathComponent("Library/Application Support/Steam/steamapps/common/Psychonauts/Psychonauts.app").path,
            home.appendingPathComponent("Library/Application Support/Steam/steamapps/common/Psychonauts").path,
            home.appendingPathComponent("Games/GOG/Psychonauts").path,
        ]
        for cand in candidates where isValidGameDir(cand) {
            return cand
        }
        return ""
    }

    static func resolveAppBundle(from gameDir: String) -> URL? {
        let url = URL(fileURLWithPath: gameDir)
        let bundle = url.pathExtension.lowercased() == "app"
            ? url
            : url.appendingPathComponent("Psychonauts.app")
        var isDir: ObjCBool = false
        guard FileManager.default.fileExists(atPath: bundle.path, isDirectory: &isDir), isDir.boolValue else {
            return nil
        }
        return bundle
    }

    /// Where the app keeps the game's data: Contents, next to MacOS, or Contents/Resources.
    /// The game stops with a crash report when it isn't started from there.
    static func dataFolder(in appBundle: URL) -> URL {
        let contents = appBundle.appendingPathComponent("Contents", isDirectory: true)
        let resources = contents.appendingPathComponent("Resources", isDirectory: true)
        let fm = FileManager.default
        for folder in [contents, resources] {
            for name in ["WorkResource", "Psychonautsdata2.pkg"]
            where fm.fileExists(atPath: folder.appendingPathComponent(name).path) {
                return folder
            }
        }
        return contents
    }

    static func resolveBundleExecutable(in appBundle: URL) -> URL? {
        let macOSDir = appBundle.appendingPathComponent("Contents/MacOS", isDirectory: true)
        let plistURL = appBundle.appendingPathComponent("Contents/Info.plist")
        if let data = try? Data(contentsOf: plistURL),
           let plist = try? PropertyListSerialization.propertyList(from: data, format: nil) as? [String: Any],
           let exeName = plist["CFBundleExecutable"] as? String, !exeName.isEmpty {
            let cand = macOSDir.appendingPathComponent(exeName)
            if FileManager.default.isExecutableFile(atPath: cand.path) { return cand }
        }
        for name in ["Psychonauts", "psychonauts"] {
            let cand = macOSDir.appendingPathComponent(name)
            if FileManager.default.isExecutableFile(atPath: cand.path) { return cand }
        }
        return nil
    }

    private static func parseBool(_ raw: String, fallback: Bool) -> Bool {
        switch raw.trimmingCharacters(in: .whitespacesAndNewlines).lowercased() {
        case "true", "1", "yes": return true
        case "false", "0", "no": return false
        default: return fallback
        }
    }

    static func displaySettingsReadCandidates(gameDir: String) -> [URL] {
        var urls: [URL] = []
        if let appBundle = resolveAppBundle(from: gameDir) {
            urls.append(appBundle.appendingPathComponent("DisplaySettings.ini"))
            urls.append(appBundle.appendingPathComponent("Contents/DisplaySettings.ini"))
            urls.append(appBundle.appendingPathComponent("Contents/Resources/DisplaySettings.ini"))
        }
        urls.append(displaySettingsURL)
        var unique: [URL] = []
        var seen = Set<String>()
        for u in urls {
            let key = u.resolvingSymlinksInPath().path
            if seen.insert(key).inserted { unique.append(u) }
        }
        return unique
    }

    static func loadDisplaySettings(gameDir: String = "") -> DisplaySettingsData {
        var s = DisplaySettingsData()
        let fm = FileManager.default
        let existing = displaySettingsReadCandidates(gameDir: gameDir).filter { fm.fileExists(atPath: $0.path) }
        let targetURL = existing.max(by: {
            let d0 = (try? $0.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
            let d1 = (try? $1.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
            return d0 < d1
        }) ?? displaySettingsURL

        guard let raw = try? String(contentsOf: targetURL, encoding: .utf8) else {
            return s
        }
        var kv: [String: String] = [:]
        for line in raw.components(separatedBy: .newlines) {
            let trimmed = line.trimmingCharacters(in: .whitespacesAndNewlines)
            if trimmed.isEmpty || trimmed.hasPrefix("#") || trimmed.hasPrefix(";") || trimmed.hasPrefix("[") { continue }
            guard let eq = trimmed.firstIndex(of: "=") else { continue }
            let k = trimmed[..<eq].trimmingCharacters(in: .whitespaces).lowercased()
            let v = trimmed[trimmed.index(after: eq)...].trimmingCharacters(in: .whitespaces)
            kv[k] = v
        }
        if let v = kv["screenwidth"], let n = Int(v) { s.screen_width = max(640, n) }
        if let v = kv["screenheight"], let n = Int(v) { s.screen_height = max(480, n) }
        if let v = kv["gammacorrection"], let d = Double(v) { s.gamma_correction = max(0.5, min(2.0, d)) }
        if let v = kv["fullscreen"] { s.fullscreen = parseBool(v, fallback: s.fullscreen) }
        if let v = kv["vsync"] { s.vsync = parseBool(v, fallback: s.vsync) }
        if let v = kv["fsaa"] { s.fsaa = parseBool(v, fallback: s.fsaa) }
        if let v = kv["fsfx"] { s.fsfx = parseBool(v, fallback: s.fsfx) }
        if let v = kv["advancedshading"] { s.advanced_shading = parseBool(v, fallback: s.advanced_shading) }
        if let v = kv["shadows"] { s.shadows = parseBool(v, fallback: s.shadows) }
        return s
    }

    static func saveDisplaySettings(_ s: DisplaySettingsData, gameDir: String = "") throws {
        let fm = FileManager.default
        let b: (Bool) -> String = { $0 ? "true" : "false" }
        let content = [
            "[DisplaySettings]",
            "ScreenWidth=\(s.screen_width)",
            "ScreenHeight=\(s.screen_height)",
            "FullScreen=\(b(s.fullscreen))",
            "VSync=\(b(s.vsync))",
            "FSAA=\(b(s.fsaa))",
            "FSFX=\(b(s.fsfx))",
            "AdvancedShading=\(b(s.advanced_shading))",
            "Shadows=\(b(s.shadows))",
            String(format: "GammaCorrection=%.6f", s.gamma_correction),
            "",
        ].joined(separator: "\n")

        var wroteAny = false
        var lastError: Error? = nil

        // GOG macOS stores DisplaySettings.ini inside Psychonauts.app/DisplaySettings.ini
        if let appBundle = resolveAppBundle(from: gameDir) {
            let bundlePrimary = appBundle.appendingPathComponent("DisplaySettings.ini")
            do {
                try content.write(to: bundlePrimary, atomically: true, encoding: .utf8)
                wroteAny = true
            } catch {
                lastError = error
            }
            for sub in ["Contents/DisplaySettings.ini", "Contents/Resources/DisplaySettings.ini"] {
                let extra = appBundle.appendingPathComponent(sub)
                if fm.fileExists(atPath: extra.path) {
                    try? content.write(to: extra, atomically: true, encoding: .utf8)
                }
            }
        }

        // Steam / standard macOS builds store DisplaySettings.ini under ~/Library/Application Support/Psychonauts/
        let appSupportExists = fm.fileExists(atPath: psychonautsDataDir.path)
        if appSupportExists || !wroteAny {
            do {
                try fm.createDirectory(at: psychonautsDataDir, withIntermediateDirectories: true)
                try content.write(to: displaySettingsURL, atomically: true, encoding: .utf8)
                wroteAny = true
            } catch {
                lastError = error
            }
        }

        if !wroteAny, let err = lastError {
            throw err
        }
    }

    static let ignoredININames: Set<String> = [
        "displaysettings.ini",
        "brain-tumbler.ini",
        "savegameprefs.ini",
    ]

    static func formatProfileName(_ iniURL: URL) -> String {
        let stem = iniURL.deletingPathExtension().lastPathComponent.trimmingCharacters(in: .whitespacesAndNewlines)
        if !stem.isEmpty {
            if !stem.contains(" - ") && stem.contains("- ") {
                return stem.replacingOccurrences(of: "- ", with: " - ")
            }
            return stem
        }
        return iniURL.deletingLastPathComponent().lastPathComponent
    }

    static func listProfileNames(gameDir: String) -> [String] {
        var names: [String] = []
        var seen = Set<String>()
        for ini in findProfileINIs(gameDir: gameDir) {
            let label = formatProfileName(ini)
            if seen.insert(label.lowercased()).inserted {
                names.append(label)
            }
        }
        return names
    }

    static func findProfileINIs(gameDir: String) -> [URL] {
        let fm = FileManager.default
        var roots: [URL] = []
        if let appBundle = resolveAppBundle(from: gameDir) {
            roots.append(appBundle.appendingPathComponent("Profiles", isDirectory: true))
            roots.append(appBundle.appendingPathComponent("Contents/Profiles", isDirectory: true))
            roots.append(appBundle.appendingPathComponent("Contents/Resources/Profiles", isDirectory: true))
        }
        roots.append(psychonautsDataDir.appendingPathComponent("Profiles", isDirectory: true))
        if !gameDir.isEmpty {
            let g = URL(fileURLWithPath: gameDir)
            if g.pathExtension.lowercased() != "app" {
                roots.append(g.appendingPathComponent("Profiles", isDirectory: true))
            }
        }
        var found: [URL] = []
        var seen = Set<String>()
        for root in roots {
            guard let enumerator = fm.enumerator(at: root, includingPropertiesForKeys: [.isRegularFileKey]) else { continue }
            for case let fileURL as URL in enumerator {
                guard fileURL.pathExtension.lowercased() == "ini" else { continue }
                if ignoredININames.contains(fileURL.lastPathComponent.lowercased()) { continue }
                let resolved = fileURL.resolvingSymlinksInPath().path
                if seen.insert(resolved).inserted {
                    found.append(fileURL)
                }
            }
        }
        return found.sorted { $0.path < $1.path }
    }

    static func readControlsFromProfile(_ iniURL: URL) -> ControlSettingsData {
        var ctrl = ControlSettingsData(
            keyboard_bindings: ControlPresets.classicKeyboard,
            gamepad_bindings: ControlPresets.classicGamepad
        )
        guard let rawOrig = try? String(contentsOf: iniURL, encoding: .utf8) else { return ctrl }
        let raw = rawOrig.hasPrefix("\u{FEFF}") ? String(rawOrig.dropFirst()) : rawOrig
        let actionByLow = Dictionary(uniqueKeysWithValues: ControlPresets.actions.map { ($0.key.lowercased(), $0.key) })
        let altByLow = Dictionary(uniqueKeysWithValues: ControlPresets.actions.map { ("\($0.key.lowercased())_alt", $0.key) })
        var section = ""
        for line in raw.components(separatedBy: .newlines) {
            let trimmed = line.trimmingCharacters(in: .whitespacesAndNewlines)
            if trimmed.isEmpty || trimmed.hasPrefix("#") || trimmed.hasPrefix(";") { continue }
            if trimmed.hasPrefix("[") && trimmed.hasSuffix("]") {
                section = String(trimmed.dropFirst().dropLast()).trimmingCharacters(in: .whitespaces).lowercased()
                continue
            }
            guard let eq = trimmed.firstIndex(of: "=") else { continue }
            let kLow = trimmed[..<eq].trimmingCharacters(in: .whitespaces).lowercased()
            let val = trimmed[trimmed.index(after: eq)...].trimmingCharacters(in: .whitespaces)
            if section == "global" {
                switch kLow {
                case "invertcamhoriz": ctrl.modern_cam_horiz = parseBool(val, fallback: ctrl.modern_cam_horiz)
                case "invertcamvert": ctrl.modern_cam_vert = parseBool(val, fallback: ctrl.modern_cam_vert)
                case "invertfpcam": ctrl.invert_fp_vert = parseBool(val, fallback: ctrl.invert_fp_vert)
                case "smartcamera": ctrl.auto_center_camera = parseBool(val, fallback: ctrl.auto_center_camera)
                case "cameraaltitudedampening": ctrl.auto_level_camera_pitch = parseBool(val, fallback: ctrl.auto_level_camera_pitch)
                case "enablerumble": ctrl.enable_rumble = parseBool(val, fallback: ctrl.enable_rumble)
                case "mousesensitivity":
                    if let d = Double(val) { ctrl.mouse_sensitivity = max(0.05, min(2.0, (d * 100).rounded() / 100)) }
                case "joystickdeadzone":
                    if let d = Double(val) { ctrl.joystick_deadzone = max(0.0, min(0.5, (d * 100).rounded() / 100)) }
                default: break
                }
            } else if section == "input" {
                if let act = actionByLow[kLow], !val.isEmpty {
                    ctrl.keyboard_bindings[act] = val
                } else if let act = altByLow[kLow], !val.isEmpty {
                    ctrl.gamepad_bindings[act] = val
                }
            }
        }
        return ctrl
    }

    @discardableResult
    static func patchProfileINI(_ iniURL: URL, controls: ControlSettingsData, fixControllerSpin: Bool) -> Bool {
        guard let rawData = try? Data(contentsOf: iniURL),
              let rawOrig = String(data: rawData, encoding: .utf8) ?? String(data: rawData, encoding: .isoLatin1) else {
            return false
        }
        let raw = rawOrig.hasPrefix("\u{FEFF}") ? String(rawOrig.dropFirst()) : rawOrig
        let b: (Bool) -> String = { $0 ? "true" : "false" }
        let globalUpdates: [(String, String)] = [
            ("InvertCamVert", b(controls.modern_cam_vert)),
            ("InvertCamHoriz", b(controls.modern_cam_horiz)),
            ("InvertFPCam", b(controls.invert_fp_vert)),
            ("SmartCamera", b(controls.auto_center_camera)),
            ("CameraAltitudeDampening", b(controls.auto_level_camera_pitch)),
            ("EnableRumble", b(controls.enable_rumble)),
            ("MouseSensitivity", String(format: "%.6f", controls.mouse_sensitivity)),
            ("JoystickDeadzone", String(format: "%.6f", controls.joystick_deadzone)),
        ]
        var inputUpdates: [(String, String)] = []
        for act in ControlPresets.actions {
            if let kb = controls.keyboard_bindings[act.key], !kb.isEmpty {
                inputUpdates.append((act.key, kb))
            }
        }
        for act in ControlPresets.actions {
            if let gp = controls.gamepad_bindings[act.key], !gp.isEmpty {
                inputUpdates.append(("\(act.key)_Alt", gp))
            }
        }
        if fixControllerSpin {
            inputUpdates.append(("LookUp_Alt", "JoyRotY"))
            inputUpdates.append(("LookDown_Alt", "JoyRotY"))
            inputUpdates.append(("LookLeft_Alt", "JoyRotX"))
            inputUpdates.append(("LookRight_Alt", "JoyRotX"))
        }

        let newline = raw.contains("\r\n") ? "\r\n" : "\n"
        let trailingNL = raw.hasSuffix("\n") || raw.hasSuffix("\r")
        let normalized = raw.replacingOccurrences(of: "\r\n", with: "\n").replacingOccurrences(of: "\r", with: "\n")
        var lines = normalized.split(separator: "\n", omittingEmptySubsequences: false).map(String.init)
        if trailingNL && lines.last == "" { lines.removeLast() }

        let targets: [String: [(String, String)]] = ["global": globalUpdates, "input": inputUpdates]
        var lowerMaps: [String: [String: (String, String)]] = [:]
        for (sec, pairs) in targets {
            var m: [String: (String, String)] = [:]
            for (k, v) in pairs { m[k.lowercased()] = (k, v) }
            lowerMaps[sec] = m
        }
        var applied: [String: Set<String>] = ["global": [], "input": []]
        var outLines: [String] = []
        var curSec = ""

        func flushMissing(_ sec: String) {
            guard let pairs = targets[sec] else { return }
            let missing = pairs.filter { !(applied[sec]?.contains($0.0.lowercased()) ?? false) }
                .map { "\($0.0)=\($0.1)" }
            guard !missing.isEmpty else { return }
            var insertAt = outLines.count
            while insertAt > 0 && outLines[insertAt - 1].trimmingCharacters(in: .whitespaces).isEmpty {
                insertAt -= 1
            }
            for (idx, entry) in missing.enumerated() {
                outLines.insert(entry, at: insertAt + idx)
            }
            for (k, _) in pairs { applied[sec, default: []].insert(k.lowercased()) }
        }

        for line in lines {
            let trimmed = line.trimmingCharacters(in: .whitespaces)
            if trimmed.hasPrefix("[") && trimmed.hasSuffix("]") {
                flushMissing(curSec)
                curSec = String(trimmed.dropFirst().dropLast()).trimmingCharacters(in: .whitespaces).lowercased()
                outLines.append(line)
                continue
            }
            if let lmap = lowerMaps[curSec], !trimmed.hasPrefix("#"), !trimmed.hasPrefix(";"),
               let eq = line.firstIndex(of: "=") {
                let kLow = line[..<eq].trimmingCharacters(in: .whitespaces).lowercased()
                if let (canonKey, newVal) = lmap[kLow] {
                    if applied[curSec]?.contains(kLow) == true {
                        // Drop duplicate managed key so the game never reads a stale value
                        continue
                    }
                    outLines.append("\(canonKey)=\(newVal)")
                    applied[curSec, default: []].insert(kLow)
                    continue
                }
            }
            outLines.append(line)
        }
        flushMissing(curSec)

        for (sec, header) in [("global", "[Global]"), ("input", "[Input]")] {
            let pairs = targets[sec] ?? []
            let remaining = pairs.filter { !(applied[sec]?.contains($0.0.lowercased()) ?? false) }
                .map { "\($0.0)=\($0.1)" }
            if !remaining.isEmpty {
                if let last = outLines.last, !last.trimmingCharacters(in: .whitespaces).isEmpty {
                    outLines.append("")
                }
                outLines.append(header)
                outLines.append(contentsOf: remaining)
            }
        }

        var updated = outLines.joined(separator: newline)
        if trailingNL || raw.isEmpty { updated += newline }
        if updated == raw { return false }
        try? updated.data(using: .utf8)?.write(to: iniURL, options: .atomic)
        return true
    }

    static func applyProfileFixes(controls: ControlSettingsData, fixControllerSpin: Bool, gameDir: String) -> (Int, Int) {
        let inis = findProfileINIs(gameDir: gameDir)
        var modified = 0
        for ini in inis {
            if patchProfileINI(ini, controls: controls, fixControllerSpin: fixControllerSpin) {
                modified += 1
            }
        }
        return (modified, inis.count)
    }

    /// Settings saved before Brain Tumbler have no defaults_version. They get the bug fixes, recommended graphics
    /// and automatic button prompts once, unless the player had changed the graphics or picked prompts.
    static let defaultsVersion = 2

    static func loadAll() -> (
        settings: DisplaySettingsData,
        fixes: ModernizationFixesData,
        controls: ControlSettingsData,
        enhancedGraphics: EnhancedGraphicsData,
        gameplay: GameplayData,
        gameDir: String,
        extraArgs: String,
        multiplayer: Bool,
        profilesFound: Int,
        profileNames: [String]
    ) {
        var gameDir = ""
        var extraArgs = ""
        var multiplayer = false
        var fixes = ModernizationFixesData()
        var loadedControls: ControlSettingsData? = nil
        var enhancedGraphics = EnhancedGraphicsData()
        var gameplay = GameplayData()

        let firstStart = !FileManager.default.fileExists(atPath: launcherConfigURL.path)
        if firstStart {
            enhancedGraphics = .recommended
        }
        if let data = try? Data(contentsOf: launcherConfigURL),
           let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any] {
            gameDir = (json["game_dir"] as? String) ?? ""
            extraArgs = (json["extra_args"] as? String) ?? ""
            multiplayer = (json["multiplayer"] as? Bool) ?? false
            if let f = json["fixes"] as? [String: Any] {
                if let v = f["uninvert_camera"] as? Bool { fixes.uninvert_camera = v }
                if let v = f["disable_smart_camera"] as? Bool { fixes.disable_smart_camera = v }
                if let v = f["fix_controller_spin"] as? Bool { fixes.fix_controller_spin = v }
                if let v = f["macos_disable_retina_hidpi"] as? Bool { fixes.macos_disable_retina_hidpi = v }
                if let v = f["macos_disable_steam_overlay"] as? Bool { fixes.macos_disable_steam_overlay = v }
                if let v = f["fix_raz_lines"] as? Bool { fixes.fix_raz_lines = v }
                if let v = f["fix_boyd_items"] as? Bool { fixes.fix_boyd_items = v }
                if let v = f["fix_fred_props"] as? Bool { fixes.fix_fred_props = v }
                if let v = f["fix_cleaver_fire"] as? Bool { fixes.fix_cleaver_fire = v }
            }
            if let g = json["gameplay"] as? [String: Any] {
                if let v = g["hostile_camp_animals"] as? Bool { gameplay.hostile_camp_animals = v }
                if let v = g["protect_animals"] as? Bool { gameplay.protect_animals = v }
                if let v = g["enemies_attack"] as? Bool { gameplay.enemies_attack = v }
                if let v = g["one_hit_ko"] as? Bool { gameplay.one_hit_ko = v }
                gameplay.damage_taken = GameplayData.percent(g, "damage_taken")
                gameplay.enemy_health = GameplayData.percent(g, "enemy_health")
                gameplay.enemy_speed = GameplayData.percent(g, "enemy_speed")
                gameplay.gravity = GameplayData.percent(g, "gravity")
                gameplay.player_speed = GameplayData.percent(g, "player_speed")
                gameplay.player_size = GameplayData.percent(g, "player_size")
                if let v = g["regenerate_health"] as? Bool { gameplay.regenerate_health = v }
                if let v = g["unlimited_lives"] as? Bool { gameplay.unlimited_lives = v }
                if let v = g["unlimited_ammo"] as? Bool { gameplay.unlimited_ammo = v }
                if let v = g["unlock_powers"] as? Bool { gameplay.unlock_powers = v }
                if let v = g["unlock_items"] as? Bool { gameplay.unlock_items = v }
            }
            if let cDict = json["controls"] as? [String: Any],
               let cData = try? JSONSerialization.data(withJSONObject: cDict),
               let decoded = try? JSONDecoder().decode(ControlSettingsData.self, from: cData) {
                loadedControls = decoded
            }
            if let eg = json["enhanced_graphics"] as? [String: Any] {
                if let v = eg["lod_mode"] as? String, ["default", "extended", "ultra", "max"].contains(v) {
                    enhancedGraphics.lod_mode = v
                }
                if let v = eg["draw_distance_scale"] as? Double {
                    enhancedGraphics.draw_distance_scale = max(1.0, min(4.0, (v * 2.0).rounded() / 2.0))
                }
                if let v = eg["fog_mode"] as? String, ["default", "far", "minimal", "off"].contains(v) {
                    enhancedGraphics.fog_mode = v
                }
                if let v = eg["anisotropic_filtering"] as? Int, [0, 2, 4, 8, 16].contains(v) {
                    enhancedGraphics.anisotropic_filtering = v
                }
                if let v = eg["texture_lod_bias"] as? Double {
                    enhancedGraphics.texture_lod_bias = max(-2.0, min(1.0, v))
                }
                if let v = eg["fov_override"] as? Int {
                    enhancedGraphics.fov_override = (v == 0) ? 0 : max(75, min(120, v))
                }
                if let v = eg["blur_quality"] as? Int, [1, 2, 4, 8].contains(v) {
                    enhancedGraphics.blur_quality = v
                }
                if let v = eg["shadow_resolution"] as? Int, [1, 2, 4, 8].contains(v) {
                    enhancedGraphics.shadow_resolution = v
                }
                if let v = eg["alpha_to_coverage"] as? Bool { enhancedGraphics.alpha_to_coverage = v }
                if let v = eg["trilinear_filtering"] as? Bool { enhancedGraphics.trilinear_filtering = v }
                if let v = eg["disable_bloom"] as? Bool { enhancedGraphics.disable_bloom = v }
                if let v = eg["disable_motion_blur"] as? Bool { enhancedGraphics.disable_motion_blur = v }
                if let v = eg["disable_screen_distortion"] as? Bool { enhancedGraphics.disable_screen_distortion = v }
            }
            if json["defaults_version"] == nil {
                fixes.allBugFixes = true
                if enhancedGraphics == EnhancedGraphicsData() { enhancedGraphics = .recommended }
                if loadedControls?.controller_prompts == "original" { loadedControls?.controller_prompts = "auto" }
            }
        }

        if !isValidGameDir(gameDir) {
            let detected = findGameDir()
            if !detected.isEmpty { gameDir = detected }
        }

        var settings = loadDisplaySettings(gameDir: gameDir)
        if firstStart, let screen = MacDisplayModes.detect().recommended {
            settings.screen_width = screen.0
            settings.screen_height = screen.1
        }
        let inis = findProfileINIs(gameDir: gameDir)
        let controls: ControlSettingsData
        if let existing = loadedControls {
            controls = existing
            // Auto-sync any newly created or out-of-sync profiles on startup
            _ = applyProfileFixes(controls: controls, fixControllerSpin: fixes.fix_controller_spin, gameDir: gameDir)
        } else if let newest = inis.max(by: {
            let d0 = (try? $0.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
            let d1 = (try? $1.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
            return d0 < d1
        }) {
            var seeded = readControlsFromProfile(newest)
            if fixes.uninvert_camera {
                seeded.modern_cam_horiz = true
                seeded.modern_cam_vert = true
                seeded.invert_fp_vert = false
            }
            if fixes.disable_smart_camera { seeded.auto_center_camera = false }
            controls = seeded
        } else {
            controls = ControlSettingsData()
        }

        let names = listProfileNames(gameDir: gameDir)
        return (settings, fixes, controls, enhancedGraphics, gameplay, gameDir, extraArgs, multiplayer, inis.count, names)
    }

    static func saveAll(
        settings: DisplaySettingsData,
        fixes: ModernizationFixesData,
        controls: ControlSettingsData,
        enhancedGraphics: EnhancedGraphicsData,
        gameplay: GameplayData,
        gameDir: String,
        extraArgs: String,
        multiplayer: Bool
    ) throws -> (modified: Int, total: Int) {
        let fm = FileManager.default
        try fm.createDirectory(at: launcherConfigURL.deletingLastPathComponent(), withIntermediateDirectories: true)

        var syncedFixes = fixes
        syncedFixes.uninvert_camera = controls.modern_cam_horiz && controls.modern_cam_vert && !controls.invert_fp_vert
        syncedFixes.disable_smart_camera = !controls.auto_center_camera

        let configDict: [String: Any] = [
            "game_dir": gameDir,
            "extra_args": extraArgs,
            "multiplayer": multiplayer,
            "defaults_version": defaultsVersion,
            // Multiplayer reads this, so the A/B and X/Y swap works there too
            "sdl_controller_config": buildSDLGameControllerConfig(swapABXY: controls.controller_swap_abxy),
            "fixes": [
                "uninvert_camera": syncedFixes.uninvert_camera,
                "disable_smart_camera": syncedFixes.disable_smart_camera,
                "fix_controller_spin": syncedFixes.fix_controller_spin,
                "macos_disable_retina_hidpi": syncedFixes.macos_disable_retina_hidpi,
                "macos_disable_steam_overlay": syncedFixes.macos_disable_steam_overlay,
                "fix_raz_lines": syncedFixes.fix_raz_lines,
                "fix_boyd_items": syncedFixes.fix_boyd_items,
                "fix_fred_props": syncedFixes.fix_fred_props,
                "fix_cleaver_fire": syncedFixes.fix_cleaver_fire,
            ],
            "gameplay": [
                "hostile_camp_animals": gameplay.hostile_camp_animals,
                "protect_animals": gameplay.protect_animals,
                "enemies_attack": gameplay.enemies_attack,
                "one_hit_ko": gameplay.one_hit_ko,
                "damage_taken": gameplay.damage_taken,
                "enemy_health": gameplay.enemy_health,
                "enemy_speed": gameplay.enemy_speed,
                "gravity": gameplay.gravity,
                "player_speed": gameplay.player_speed,
                "player_size": gameplay.player_size,
                "regenerate_health": gameplay.regenerate_health,
                "unlimited_lives": gameplay.unlimited_lives,
                "unlimited_ammo": gameplay.unlimited_ammo,
                "unlock_powers": gameplay.unlock_powers,
                "unlock_items": gameplay.unlock_items,
            ] as [String: Any],
            "controls": [
                "modern_cam_horiz": controls.modern_cam_horiz,
                "modern_cam_vert": controls.modern_cam_vert,
                "invert_fp_vert": controls.invert_fp_vert,
                "auto_center_camera": controls.auto_center_camera,
                "auto_level_camera_pitch": controls.auto_level_camera_pitch,
                "enable_rumble": controls.enable_rumble,
                "mouse_sensitivity": controls.mouse_sensitivity,
                "joystick_deadzone": controls.joystick_deadzone,
                "controller_prompts": controls.controller_prompts,
                "controller_hotplug_fix": controls.controller_hotplug_fix,
                "controller_swap_abxy": controls.controller_swap_abxy,
                "keyboard_bindings": controls.keyboard_bindings,
                "gamepad_bindings": controls.gamepad_bindings,
            ],
            "enhanced_graphics": [
                "lod_mode": enhancedGraphics.lod_mode,
                "draw_distance_scale": enhancedGraphics.draw_distance_scale,
                "fog_mode": enhancedGraphics.fog_mode,
                "anisotropic_filtering": enhancedGraphics.anisotropic_filtering,
                "texture_lod_bias": enhancedGraphics.texture_lod_bias,
                "fov_override": enhancedGraphics.fov_override,
                "blur_quality": enhancedGraphics.blur_quality,
                "shadow_resolution": enhancedGraphics.shadow_resolution,
                "alpha_to_coverage": enhancedGraphics.alpha_to_coverage,
                "trilinear_filtering": enhancedGraphics.trilinear_filtering,
                "disable_bloom": enhancedGraphics.disable_bloom,
                "disable_motion_blur": enhancedGraphics.disable_motion_blur,
                "disable_screen_distortion": enhancedGraphics.disable_screen_distortion,
            ],
        ]
        let jsonData = try JSONSerialization.data(withJSONObject: configDict, options: [.prettyPrinted, .sortedKeys])
        try jsonData.write(to: launcherConfigURL, options: .atomic)

        try saveDisplaySettings(settings, gameDir: gameDir)
        applyControllerPromptPack(gameDir: gameDir, style: controls.controller_prompts)
        return applyProfileFixes(controls: controls, fixControllerSpin: syncedFixes.fix_controller_spin, gameDir: gameDir)
    }

    static func buildSDLGameControllerConfig(swapABXY: Bool) -> String {
        let swFace = swapABXY ? "b:b1,a:b0,y:b3,x:b2" : "a:b1,b:b0,x:b3,y:b2"
        let stdAxes = "dpdown:h0.4,dpleft:h0.8,dpright:h0.2,dpup:h0.1,leftshoulder:b4,rightshoulder:b5,leftx:a0,lefty:a1"
        let dsTail = "back:b8,guide:b10,leftstick:b11,lefttrigger:a2,rightstick:b12,righttrigger:a5,rightx:a3,righty:a4,start:b9,x:b3,y:b2,"
        return [
            "030000004c050000c405000011010000,PS4 Controller,a:b0,b:b1,\(stdAxes),\(dsTail)",
            "030000004c050000cc09000011010000,PS4 Controller v2,a:b0,b:b1,\(stdAxes),\(dsTail)",
            "030000004c050000e60c000011010000,PS5 DualSense,a:b0,b:b1,\(stdAxes),\(dsTail)",
            "030000007e0500000920000011010000,Switch Pro Controller,\(swFace),back:b8,guide:b12,\(stdAxes),leftstick:b10,lefttrigger:b6,rightstick:b11,righttrigger:b7,rightx:a2,righty:a3,start:b9,",
            "030000005e040000120b000005050000,Xbox Series Controller,a:b0,b:b1,back:b6,guide:b8,\(stdAxes),leftstick:b9,lefttrigger:a2,rightstick:b10,righttrigger:a5,rightx:a3,righty:a4,start:b7,x:b2,y:b3,",
        ].joined(separator: "\n")
    }

    private static func resolveUIIconsDir(gameDir: String) -> URL? {
        guard !gameDir.isEmpty else { return nil }
        let root = URL(fileURLWithPath: gameDir)
        let rel = "WorkResource/Textures/Icons/UI_Icons"
        if let appBundle = resolveAppBundle(from: gameDir) {
            return dataFolder(in: appBundle).appendingPathComponent(rel)
        }
        return root.appendingPathComponent(rel)
    }

    private static func renderButtonTGA(
        isCircle: Bool,
        symbol: String,
        fill: (UInt8, UInt8, UInt8),
        fg: (UInt8, UInt8, UInt8)
    ) -> Data {
        let size = 64
        var bytes = [UInt8](repeating: 0, count: 18 + size * size * 4)
        bytes[2] = 2
        bytes[12] = UInt8(size & 0xFF)
        bytes[14] = UInt8(size & 0xFF)
        bytes[16] = 32
        bytes[17] = 0x28

        let cx = Double(size - 1) * 0.5
        let cy = Double(size - 1) * 0.5
        func setPx(_ x: Int, _ y: Int, _ r: UInt8, _ g: UInt8, _ b: UInt8, _ a: UInt8) {
            guard x >= 0 && x < size && y >= 0 && y < size else { return }
            let idx = 18 + (y * size + x) * 4
            bytes[idx] = b; bytes[idx + 1] = g; bytes[idx + 2] = r; bytes[idx + 3] = a
        }

        for y in 0..<size {
            for x in 0..<size {
                if isCircle {
                    let dist = hypot(Double(x) - cx, Double(y) - cy)
                    if dist <= 28.0 {
                        let a = UInt8(max(0.0, min(1.0, 28.0 - dist)) * 255.0)
                        if dist >= 24.5 { setPx(x, y, 235, 240, 245, a) }
                        else { setPx(x, y, fill.0, fill.1, fill.2, a) }
                    }
                } else {
                    let dx = max(0.0, abs(Double(x) - cx) - 17.0)
                    let dy = max(0.0, abs(Double(y) - cy) - 7.0)
                    let dist = hypot(dx, dy)
                    if dist <= 10.5 {
                        let a = UInt8(max(0.0, min(1.0, 10.5 - dist)) * 255.0)
                        if dist >= 7.5 { setPx(x, y, 225, 232, 240, a) }
                        else { setPx(x, y, fill.0, fill.1, fill.2, a) }
                    }
                }
            }
        }

        let font: [Character: [String]] = [
            "A": ["01110", "10001", "10001", "11111", "10001", "10001", "10001"],
            "B": ["11110", "10001", "10001", "11110", "10001", "10001", "11110"],
            "X": ["10001", "10001", "01010", "00100", "01010", "10001", "10001"],
            "Y": ["10001", "10001", "01010", "00100", "00100", "00100", "00100"],
            "L": ["10000", "10000", "10000", "10000", "10000", "10000", "11111"],
            "R": ["11110", "10001", "10001", "11110", "10100", "10010", "10001"],
            "T": ["11111", "00100", "00100", "00100", "00100", "00100", "00100"],
            "Z": ["11111", "00001", "00010", "00100", "01000", "10000", "11111"],
            "1": ["00100", "01100", "00100", "00100", "00100", "00100", "01110"],
            "2": ["01110", "10001", "00001", "00110", "01000", "10000", "11111"],
        ]

        if symbol == "CROSS" {
            let inv = 1.0 / sqrt(2.0)
            for y in 18..<46 {
                for x in 18..<46 {
                    let d1 = abs((Double(x) - cx) - (Double(y) - cy)) * inv
                    let d2 = abs((Double(x) - cx) + (Double(y) - cy)) * inv
                    if min(d1, d2) <= 2.8 && max(abs(Double(x) - cx), abs(Double(y) - cy)) <= 12.0 {
                        setPx(x, y, fg.0, fg.1, fg.2, 255)
                    }
                }
            }
        } else if symbol == "CIRCLE" {
            for y in 16..<48 {
                for x in 16..<48 {
                    let d = hypot(Double(x) - cx, Double(y) - cy)
                    if d >= 9.5 && d <= 14.0 { setPx(x, y, fg.0, fg.1, fg.2, 255) }
                }
            }
        } else if symbol == "SQUARE" {
            for y in 19..<45 {
                for x in 19..<45 {
                    let m = max(abs(Double(x) - cx), abs(Double(y) - cy))
                    if m >= 8.5 && m <= 12.5 { setPx(x, y, fg.0, fg.1, fg.2, 255) }
                }
            }
        } else if symbol == "TRIANGLE" {
            func segDist(_ x0: Double, _ y0: Double, _ x1: Double, _ y1: Double, _ x2: Double, _ y2: Double) -> Double {
                let vx = x2 - x1, vy = y2 - y1
                let wx = x0 - x1, wy = y0 - y1
                let denom = vx * vx + vy * vy
                let t = denom > 0 ? max(0.0, min(1.0, (wx * vx + wy * vy) / denom)) : 0.0
                return hypot(x0 - (x1 + t * vx), y0 - (y1 + t * vy))
            }
            for y in 15..<47 {
                for x in 15..<49 {
                    let d = min(
                        segDist(Double(x), Double(y), cx, 18.0, 19.0, 42.0),
                        min(segDist(Double(x), Double(y), 19.0, 42.0, 45.0, 42.0),
                            segDist(Double(x), Double(y), 45.0, 42.0, cx, 18.0))
                    )
                    if d <= 2.4 { setPx(x, y, fg.0, fg.1, fg.2, 255) }
                }
            }
        } else {
            let chars = Array(symbol)
            let scale = chars.count == 1 ? 4 : 3
            let charW = 5 * scale
            let charH = 7 * scale
            let gap = chars.count > 1 ? scale : 0
            let totalW = chars.count * charW + (chars.count - 1) * gap
            let startX = Int((cx - Double(totalW) * 0.5).rounded())
            let startY = Int((cy - Double(charH) * 0.5).rounded())
            for (ci, ch) in chars.enumerated() {
                guard let rows = font[ch] else { continue }
                let ox = startX + ci * (charW + gap)
                for (ry, row) in rows.enumerated() {
                    for (rx, bit) in row.enumerated() where bit == "1" {
                        for sy in 0..<scale {
                            for sx in 0..<scale {
                                setPx(ox + rx * scale + sx, startY + ry * scale + sy, fg.0, fg.1, fg.2, 255)
                            }
                        }
                    }
                }
            }
        }
        return Data(bytes)
    }

    /// The prompts for the connected controller, or "original" when there isn't one
    static func connectedControllerStyle() -> String {
        guard let name = GCController.controllers().first?.productCategory.lowercased() else { return "original" }
        if name.contains("dualshock") || name.contains("dualsense") { return "playstation" }
        if name.contains("switch") || name.contains("joy-con") { return "switch" }
        return "xbox"
    }

    static func applyControllerPromptPack(gameDir: String, style: String) {
        var norm = style.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        if norm == "auto" { norm = connectedControllerStyle() }
        let activeStyle = ["xbox", "playstation", "switch"].contains(norm) ? norm : "original"
        guard let iconsDir = resolveUIIconsDir(gameDir: gameDir) else { return }
        let fm = FileManager.default
        let backupDir = iconsDir.appendingPathComponent(".psylauncher_orig_backup", isDirectory: true)
        let manifestURL = iconsDir.appendingPathComponent(".psylauncher_prompts_manifest")

        if activeStyle == "original" {
            if let backups = try? fm.contentsOfDirectory(at: backupDir, includingPropertiesForKeys: nil) {
                for orig in backups where orig.pathExtension.lowercased() == "tga" {
                    let dst = iconsDir.appendingPathComponent(orig.lastPathComponent)
                    try? fm.removeItem(at: dst)
                    try? fm.copyItem(at: orig, to: dst)
                }
            }
            if let manifestText = try? String(contentsOf: manifestURL, encoding: .utf8) {
                for line in manifestText.components(separatedBy: .newlines) {
                    let fname = line.trimmingCharacters(in: .whitespacesAndNewlines)
                    // The list is in the game folder, so never follow a path out of the icons folder.
                    guard fname.range(of: "^[A-Za-z0-9_.-]+\\.tga$", options: [.regularExpression, .caseInsensitive]) != nil else { continue }
                    let dst = iconsDir.appendingPathComponent(fname)
                    let bak = backupDir.appendingPathComponent(fname)
                    if fm.fileExists(atPath: dst.path) && !fm.fileExists(atPath: bak.path) {
                        try? fm.removeItem(at: dst)
                    }
                }
                try? fm.removeItem(at: manifestURL)
            }
            return
        }

        try? fm.createDirectory(at: iconsDir, withIntermediateDirectories: true)
        try? fm.createDirectory(at: backupDir, withIntermediateDirectories: true)
        let hadManifest = fm.fileExists(atPath: manifestURL.path)

        let slots: [(String, String)] = [
            ("button_a.tga", "south"), ("button_b.tga", "east"),
            ("button_x.tga", "west"), ("button_y.tga", "north"),
            ("button_lb.tga", "lb"), ("button_rb.tga", "rb"),
            ("button_white.tga", "lb"), ("button_black.tga", "rb"),
            ("button_lt.tga", "lt"), ("button_rt.tga", "rt"),
            ("button_l.tga", "lt"), ("button_r.tga", "rt"),
        ]

        var written: [String] = []
        for (fname, slot) in slots {
            let dst = iconsDir.appendingPathComponent(fname)
            let bak = backupDir.appendingPathComponent(fname)
            if fm.fileExists(atPath: dst.path) && !fm.fileExists(atPath: bak.path) && !hadManifest {
                try? fm.copyItem(at: dst, to: bak)
            }
            var isCircle = true
            var sym = "A"
            var fill: (UInt8, UInt8, UInt8) = (16, 124, 16)
            var fg: (UInt8, UInt8, UInt8) = (255, 255, 255)
            if activeStyle == "xbox" {
                switch slot {
                case "south": sym = "A"; fill = (16, 124, 16)
                case "east": sym = "B"; fill = (216, 59, 1)
                case "west": sym = "X"; fill = (0, 120, 212)
                case "north": sym = "Y"; fill = (230, 165, 0); fg = (20, 20, 20)
                case "lb": isCircle = false; sym = "LB"; fill = (55, 65, 81)
                case "rb": isCircle = false; sym = "RB"; fill = (55, 65, 81)
                case "lt": isCircle = false; sym = "LT"; fill = (31, 41, 55)
                default: isCircle = false; sym = "RT"; fill = (31, 41, 55)
                }
            } else if activeStyle == "playstation" {
                fill = (30, 41, 59)
                switch slot {
                case "south": sym = "CROSS"; fg = (94, 155, 255)
                case "east": sym = "CIRCLE"; fg = (255, 102, 102)
                case "west": sym = "SQUARE"; fg = (232, 121, 249)
                case "north": sym = "TRIANGLE"; fg = (45, 212, 191)
                case "lb": isCircle = false; sym = "L1"; fill = (45, 55, 72)
                case "rb": isCircle = false; sym = "R1"; fill = (45, 55, 72)
                case "lt": isCircle = false; sym = "L2"
                default: isCircle = false; sym = "R2"
                }
            } else {
                switch slot {
                case "south": sym = "B"; fill = (220, 38, 38)
                case "east": sym = "A"; fill = (220, 38, 38)
                case "west": sym = "Y"; fill = (51, 65, 85)
                case "north": sym = "X"; fill = (51, 65, 85)
                case "lb": isCircle = false; sym = "L"; fill = (51, 65, 85)
                case "rb": isCircle = false; sym = "R"; fill = (51, 65, 85)
                case "lt": isCircle = false; sym = "ZL"; fill = (30, 41, 59)
                default: isCircle = false; sym = "ZR"; fill = (30, 41, 59)
                }
            }
            let data = renderButtonTGA(isCircle: isCircle, symbol: sym, fill: fill, fg: fg)
            if (try? data.write(to: dst, options: .atomic)) != nil {
                written.append(fname)
            }
        }
        try? (written.joined(separator: "\n") + "\n").write(to: manifestURL, atomically: true, encoding: .utf8)
    }

    static func splitShellArgs(_ raw: String) -> [String] {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return [] }
        var args: [String] = []
        var cur = ""
        var quote: Character? = nil
        var escaped = false
        for ch in trimmed {
            if escaped { cur.append(ch); escaped = false; continue }
            if ch == "\\" && quote != "'" { escaped = true; continue }
            if let q = quote {
                if ch == q { quote = nil } else { cur.append(ch) }
            } else if ch == "\"" || ch == "'" {
                quote = ch
            } else if ch.isWhitespace {
                if !cur.isEmpty { args.append(cur); cur = "" }
            } else {
                cur.append(ch)
            }
        }
        if !cur.isEmpty { args.append(cur) }
        return args
    }

    static func launchGame(
        gameDir: String,
        settings: DisplaySettingsData,
        fixes: ModernizationFixesData,
        controls: ControlSettingsData,
        enhancedGraphics: EnhancedGraphicsData,
        gameplay: GameplayData,
        extraArgs: String,
        cutLevel: String = ""
    ) throws -> pid_t {
        _ = try saveAll(
            settings: settings,
            fixes: fixes,
            controls: controls,
            enhancedGraphics: enhancedGraphics,
            gameplay: gameplay,
            gameDir: gameDir,
            extraArgs: extraArgs,
            multiplayer: false
        )
        guard let appBundle = resolveAppBundle(from: gameDir) else {
            throw NSError(
                domain: "BrainTumbler",
                code: 1,
                userInfo: [NSLocalizedDescriptionKey: "Choose your Psychonauts.app or install folder first."]
            )
        }

        var env = ProcessInfo.processInfo.environment
        let sdlCfg = buildSDLGameControllerConfig(swapABXY: controls.controller_swap_abxy)
        if let existingSDL = env["SDL_GAMECONTROLLERCONFIG"], !existingSDL.isEmpty {
            env["SDL_GAMECONTROLLERCONFIG"] = "\(existingSDL)\n\(sdlCfg)"
        } else {
            env["SDL_GAMECONTROLLERCONFIG"] = sdlCfg
        }
        if fixes.macos_disable_retina_hidpi {
            env["SDL_VIDEO_HIGHDPI_DISABLED"] = "1"
        } else {
            env.removeValue(forKey: "SDL_VIDEO_HIGHDPI_DISABLED")
        }
        if fixes.macos_disable_steam_overlay {
            env["SteamNoOverlayUIDrawing"] = "1"
            env.removeValue(forKey: "DYLD_INSERT_LIBRARIES")
        }
        let tweaks = ((cutLevel.isEmpty ? [] : ["cut_level_\(cutLevel)"]) + [gameplay.tweakList(fixes: fixes)])
            .filter { !$0.isEmpty }.joined(separator: ",")
        let needsNativeHook = !enhancedGraphics.isDefault || !controls.auto_level_camera_pitch || !tweaks.isEmpty
        if needsNativeHook,
           let dylibURL = Bundle.main.resourceURL?.appendingPathComponent("libpsygraphics.dylib"),
           FileManager.default.fileExists(atPath: dylibURL.path) {
            for (k, v) in enhancedGraphics.envVars() {
                env[k] = v
            }
            if !controls.auto_level_camera_pitch {
                env["PSY_CAM_NO_AUTO_LEVEL"] = "1"
            }
            if !tweaks.isEmpty {
                env["PSY_TWEAKS"] = tweaks
            }
            if let existing = env["DYLD_INSERT_LIBRARIES"], !existing.isEmpty {
                env["DYLD_INSERT_LIBRARIES"] = "\(dylibURL.path):\(existing)"
            } else {
                env["DYLD_INSERT_LIBRARIES"] = dylibURL.path
            }
        } else if !cutLevel.isEmpty {
            throw NSError(
                domain: "BrainTumbler",
                code: 2,
                userInfo: [NSLocalizedDescriptionKey: "The graphics library is missing. Install Brain Tumbler again to put it back."]
            )
        }

        var gameArgs = ["-width", "\(settings.screen_width)", "-height", "\(settings.screen_height)"]
        if settings.fullscreen {
            gameArgs.append("-fullscreen")
        }
        gameArgs.append(contentsOf: splitShellArgs(extraArgs))

        let proc = Process()
        if let exeURL = resolveBundleExecutable(in: appBundle) {
            proc.executableURL = exeURL
            proc.currentDirectoryURL = dataFolder(in: appBundle)
            proc.arguments = gameArgs
        } else {
            proc.executableURL = URL(fileURLWithPath: "/usr/bin/open")
            proc.arguments = ["-a", appBundle.path, "--args"] + gameArgs
        }
        proc.environment = env
        proc.standardInput = FileHandle.nullDevice
        proc.standardOutput = FileHandle.nullDevice
        proc.standardError = FileHandle.nullDevice
        try proc.run()
        return proc.processIdentifier
    }

    static func isTrustedGitHubURL(_ urlString: String) -> Bool {
        guard let url = URL(string: urlString),
              url.scheme?.lowercased() == "https",
              let host = url.host?.lowercased() else { return false }
        return allowedHosts.contains(host)
    }

    static func parseSemver(_ tag: String) -> (Int, Int, Int, Int, Int) {
        let clean = tag.trimmingCharacters(in: .whitespacesAndNewlines)
            // A test build's label, like +128.7120afe, doesn't make it newer
            .replacingOccurrences(of: "^[vV]|\\+.*$", with: "", options: .regularExpression)
        let parts = clean.split(separator: "-", maxSplits: 1)
        let nums = parts.first?.split(separator: ".").compactMap { Int($0) } ?? []
        let major = nums.count > 0 ? nums[0] : 0
        let minor = nums.count > 1 ? nums[1] : 0
        let patch = nums.count > 2 ? nums[2] : 0
        if parts.count < 2 { return (major, minor, patch, 3, 0) }
        let pre = String(parts[1]).lowercased()
        let rank = pre.hasPrefix("rc") ? 2 : (pre.hasPrefix("beta") ? 1 : 0)
        let digits = pre.filter { $0.isNumber }
        return (major, minor, patch, rank, Int(digits) ?? 0)
    }

    /// The player's choice in the menu. Until they make one, only test versions are offered test versions.
    /// It isn't in config.json, because saving the settings rewrites that file.
    static var testVersions: Bool {
        get { UserDefaults.standard.object(forKey: "testVersions") as? Bool ?? currentVersion.contains("-") }
        set { UserDefaults.standard.set(newValue, forKey: "testVersions") }
    }

    static func checkForUpdate(testVersions: Bool) async throws -> ReleaseUpdate? {
        try await findRelease(repo: repo, name: "Brain Tumbler", newerThan: "v\(currentVersion)", prereleases: testVersions, assetPrefix: "Brain_Tumbler_")
    }

    /// The newest release of a repository after `newerThan`, with its disk image, or nil
    static func findRelease(repo: String, name: String, newerThan: String, prereleases: Bool, assetPrefix: String = "") async throws -> ReleaseUpdate? {
        guard let url = URL(string: "https://api.github.com/repos/\(repo)/releases?per_page=10") else { return nil }
        var req = URLRequest(url: url)
        req.timeoutInterval = 15
        req.setValue("BrainTumbler/\(currentVersion)", forHTTPHeaderField: "User-Agent")
        req.setValue("application/vnd.github+json", forHTTPHeaderField: "Accept")
        let (data, _) = try await URLSession.shared.data(for: req)
        guard let releases = try JSONSerialization.jsonObject(with: data) as? [[String: Any]] else { return nil }

        var bestTuple = parseSemver(newerThan)
        var bestUpdate: ReleaseUpdate? = nil
        for rel in releases {
            if (rel["draft"] as? Bool) == true { continue }
            if !prereleases, (rel["prerelease"] as? Bool) == true { continue }
            guard let tag = (rel["tag_name"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines), !tag.isEmpty else { continue }
            let ver = parseSemver(tag)
            if !(ver > bestTuple) { continue }

            // A release with files, but none of this app's, is the other app's.
            let names = ((rel["assets"] as? [[String: Any]]) ?? []).compactMap { ($0["name"] as? String)?.lowercased() }
            if !assetPrefix.isEmpty && !names.isEmpty && !names.contains(where: { $0.hasPrefix(assetPrefix.lowercased()) }) { continue }

            let rawHTML = (rel["html_url"] as? String) ?? ""
            let htmlURL = isTrustedGitHubURL(rawHTML) ? rawHTML : "https://github.com/\(repo)/releases"
            var assetName = ""
            var assetURL = ""
            var sha256 = ""
            if let assets = rel["assets"] as? [[String: Any]] {
                for asset in assets {
                    let file = (asset["name"] as? String) ?? ""
                    let dl = (asset["browser_download_url"] as? String) ?? ""
                    if file.lowercased().hasSuffix(".dmg"),
                       (assetPrefix.isEmpty || file.lowercased().hasPrefix(assetPrefix.lowercased())),
                       isTrustedGitHubURL(dl) {
                        assetName = file
                        assetURL = dl
                        let digest = ((asset["digest"] as? String) ?? "").lowercased()
                        if digest.hasPrefix("sha256:") { sha256 = String(digest.dropFirst("sha256:".count)) }
                        break
                    }
                }
            }
            bestTuple = ver
            bestUpdate = ReleaseUpdate(
                tag: tag,
                title: (rel["name"] as? String) ?? "\(name) \(tag)",
                htmlURL: htmlURL,
                assetName: assetName,
                assetURL: assetURL,
                sha256: sha256,
                prerelease: (rel["prerelease"] as? Bool) == true
            )
        }
        return bestUpdate
    }

    static func installDMGUpdate(_ upd: ReleaseUpdate) async throws -> String {
        let target = Bundle.main.bundlePath.hasSuffix(".app")
            ? URL(fileURLWithPath: Bundle.main.bundlePath)
            : URL(fileURLWithPath: "/Applications/Brain Tumbler.app")
        // Opened from the disk image, or moved by macOS to a read-only copy because it was never put in a folder
        if target.path.hasPrefix("/Volumes/") || target.path.contains("/AppTranslocation/") {
            throw NSError(domain: "BrainTumbler", code: 7, userInfo: [NSLocalizedDescriptionKey: "Move Brain Tumbler to your Applications folder, open it from there, and try again."])
        }
        try await installDMG(upd, appName: "Brain Tumbler.app", target: target)
        return "Updated to Brain Tumbler \(upd.tag). Restarting…"
    }

    /// Downloads a release's disk image, checks it against the SHA-256 GitHub published for it and puts
    /// its app at `target`, keeping the old copy until the new one is in place.
    static func installDMG(_ upd: ReleaseUpdate, appName: String, target targetApp: URL) async throws {
        guard isTrustedGitHubURL(upd.assetURL), let url = URL(string: upd.assetURL) else {
            throw NSError(domain: "BrainTumbler", code: 2, userInfo: [NSLocalizedDescriptionKey: "No trusted DMG asset found."])
        }
        guard upd.sha256.range(of: "^[0-9a-f]{64}$", options: .regularExpression) != nil else {
            throw NSError(domain: "BrainTumbler", code: 6, userInfo: [NSLocalizedDescriptionKey: "\(upd.tag) has no checksum to verify the download, so it wasn't installed."])
        }
        let fm = FileManager.default
        let tmpDir = fm.temporaryDirectory.appendingPathComponent("brain-tumbler-update-\(UUID().uuidString)", isDirectory: true)
        try fm.createDirectory(at: tmpDir, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: tmpDir) }

        var req = URLRequest(url: url)
        req.timeoutInterval = 60
        req.setValue("BrainTumbler/\(currentVersion)", forHTTPHeaderField: "User-Agent")
        let (data, response) = try await URLSession.shared.data(for: req)
        guard (response as? HTTPURLResponse)?.statusCode == 200 else {
            throw NSError(domain: "BrainTumbler", code: 4, userInfo: [NSLocalizedDescriptionKey: "The download from GitHub failed. Try again later."])
        }
        let actual = SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
        guard actual == upd.sha256 else {
            throw NSError(domain: "BrainTumbler", code: 5, userInfo: [NSLocalizedDescriptionKey: "The download doesn't match the file GitHub published, so it wasn't installed."])
        }
        let dmgURL = tmpDir.appendingPathComponent("update.dmg")
        try data.write(to: dmgURL)

        let mntURL = tmpDir.appendingPathComponent("mnt", isDirectory: true)
        try fm.createDirectory(at: mntURL, withIntermediateDirectories: true)

        func runTool(_ path: String, _ args: [String]) throws {
            let p = Process()
            p.executableURL = URL(fileURLWithPath: path)
            p.arguments = args
            let errPipe = Pipe()
            p.standardOutput = FileHandle.nullDevice
            p.standardError = errPipe
            try p.run()
            let errData = errPipe.fileHandleForReading.readDataToEndOfFile()
            p.waitUntilExit()
            if p.terminationStatus != 0 {
                let msg = String(data: errData, encoding: .utf8)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? "Command failed"
                throw NSError(domain: "BrainTumbler", code: Int(p.terminationStatus), userInfo: [NSLocalizedDescriptionKey: msg])
            }
        }

        try runTool("/usr/bin/hdiutil", ["attach", "-nobrowse", "-quiet", "-mountpoint", mntURL.path, dmgURL.path])
        defer { try? runTool("/usr/bin/hdiutil", ["detach", "-quiet", mntURL.path]) }

        var srcApp = mntURL.appendingPathComponent(appName)
        if !fm.fileExists(atPath: srcApp.path),
           let firstApp = (try? fm.contentsOfDirectory(at: mntURL, includingPropertiesForKeys: nil))?.first(where: { $0.pathExtension.lowercased() == "app" }) {
            srcApp = firstApp
        }
        guard fm.fileExists(atPath: srcApp.path) else {
            throw NSError(domain: "BrainTumbler", code: 3, userInfo: [NSLocalizedDescriptionKey: "The disk image did not contain \(appName)."])
        }

        try fm.createDirectory(at: targetApp.deletingLastPathComponent(), withIntermediateDirectories: true)
        let stagedApp = targetApp.deletingLastPathComponent().appendingPathComponent(".\(targetApp.lastPathComponent).new")
        let backupApp = targetApp.deletingLastPathComponent().appendingPathComponent(".\(targetApp.lastPathComponent).old")

        try? fm.removeItem(at: stagedApp)
        try runTool("/usr/bin/ditto", [srcApp.path, stagedApp.path])
        try? fm.removeItem(at: backupApp)
        var movedOld = false
        if fm.fileExists(atPath: targetApp.path) {
            try fm.moveItem(at: targetApp, to: backupApp)
            movedOld = true
        }
        do {
            try fm.moveItem(at: stagedApp, to: targetApp)
        } catch {
            if movedOld, fm.fileExists(atPath: backupApp.path), !fm.fileExists(atPath: targetApp.path) {
                try? fm.moveItem(at: backupApp, to: targetApp)
            }
            throw error
        }
        try? fm.removeItem(at: backupApp)
    }
}

struct StatusPill: View {
    let text: String
    let tint: Color

    var body: some View {
        Text(text)
            .font(.caption.weight(.semibold))
            .padding(.horizontal, 9)
            .padding(.vertical, 3)
            .background(tint.opacity(0.18), in: Capsule())
            .foregroundStyle(tint)
    }
}

struct PlayButtonPressStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .scaleEffect(configuration.isPressed ? 0.97 : 1.0)
            .brightness(configuration.isPressed ? -0.06 : 0.0)
            .animation(.easeOut(duration: 0.1), value: configuration.isPressed)
    }
}

struct ProminentPlayButton: View {
    let isEnabled: Bool
    var title = "Play Psychonauts"
    let action: () -> Void
    @State private var isHovered = false

    var body: some View {
        Button(action: action) {
            HStack(spacing: 9) {
                Image(systemName: "play.fill")
                    .font(.system(size: 14, weight: .bold))
                Text(title)
                    .font(.system(size: 15, weight: .semibold))
            }
            .foregroundStyle(isEnabled ? Color.white : Color.secondary)
            .padding(.horizontal, 28)
            .padding(.vertical, 11)
            .background {
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .fill(
                        isEnabled
                            ? AnyShapeStyle(
                                LinearGradient(
                                    colors: [
                                        Color.accentColor.opacity(isHovered ? 1.0 : 0.96),
                                        Color.accentColor.opacity(isHovered ? 0.88 : 0.78)
                                    ],
                                    startPoint: .top,
                                    endPoint: .bottom
                                )
                            )
                            : AnyShapeStyle(Color.secondary.opacity(0.18))
                    )
            }
            .overlay {
                RoundedRectangle(cornerRadius: 10, style: .continuous)
                    .stroke(
                        isEnabled
                            ? Color.white.opacity(isHovered ? 0.35 : 0.22)
                            : Color.secondary.opacity(0.25),
                        lineWidth: 1
                    )
            }
            .shadow(
                color: isEnabled ? Color.accentColor.opacity(isHovered ? 0.42 : 0.28) : .clear,
                radius: isHovered ? 10 : 6,
                y: 3
            )
            .contentShape(RoundedRectangle(cornerRadius: 10, style: .continuous))
        }
        .buttonStyle(PlayButtonPressStyle())
        .disabled(!isEnabled)
        .onHover { hovering in
            withAnimation(.easeOut(duration: 0.14)) {
                isHovered = hovering
            }
        }
        .keyboardShortcut(.return, modifiers: .command)
        .help(isEnabled ? "Launch Psychonauts (⌘Return)" : "Select a valid Psychonauts folder to launch")
    }
}

/// `--snapshot FOLDER [--dark]` saves a picture of the front page and each tab, and quits. The checks on GitHub use it.
@MainActor
enum Snapshot {
    static var folder: URL? {
        let args = CommandLine.arguments
        guard let i = args.firstIndex(of: "--snapshot"), i + 1 < args.count else { return nil }
        return URL(fileURLWithPath: args[i + 1], isDirectory: true)
    }

    static func take(into folder: URL, show: (LauncherTab?) -> Void) async {
        NSApp.appearance = NSAppearance(named: CommandLine.arguments.contains("--dark") ? .darkAqua : .aqua)
        for tab in [nil] + LauncherTab.allCases.map(Optional.some) {
            show(tab)
            try? await Task.sleep(nanoseconds: 1_500_000_000)
            guard let content = NSApp.windows.first(where: { $0.isVisible })?.contentView else { exit(1) }
            let view = content.superview ?? content // with the title bar
            guard let picture = view.bitmapImageRepForCachingDisplay(in: view.bounds) else { exit(1) }
            view.cacheDisplay(in: view.bounds, to: picture)
            do {
                try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
                try picture.representation(using: .png, properties: [:])?
                    .write(to: folder.appendingPathComponent("macos-\(tab.map { "\($0)" } ?? "home").png"))
            } catch {
                exit(1)
            }
        }
        exit(0)
    }
}

enum SettingsReset: String {
    case recommended = "Reset to Recommended"
    case gameDefaults = "Reset to Game Defaults"
}

enum BrainTumblerScreen {
    case home
    case chooseGame
    case settings
}

private struct SettingSearchItem: Identifiable {
    let title: String
    let tab: LauncherTab
    let keywords: String
    var id: String { "\(tab.rawValue):\(title)" }

    static let catalog: [SettingSearchItem] = [
        .init(title: "Resolution & Fullscreen", tab: .display, keywords: "resolution screen width height fullscreen window"),
        .init(title: "VSync & Gamma", tab: .display, keywords: "vsync vertical sync gamma brightness"),
        .init(title: "Graphics Quality & Enhanced Graphics", tab: .graphics, keywords: "graphics lod draw distance fog anisotropic fov shadows bloom motion blur fsaa fsfx shading"),
        .init(title: "Camera Behavior & Inversion", tab: .controls, keywords: "camera invert horizontal vertical auto center pitch"),
        .init(title: "Controller Prompts & Swap A/B", tab: .controls, keywords: "controller gamepad xbox playstation switch prompts rumble deadzone"),
        .init(title: "Keyboard & Gamepad Bindings", tab: .controls, keywords: "keyboard mouse rebind keys bindings sensitivity"),
        .init(title: "Gameplay & Cheats", tab: .gameplay, keywords: "cheats gravity speed size health damage lives ammo powers items animals enemies"),
        .init(title: "Bug Fixes & Workarounds", tab: .fixes, keywords: "fixes raz boyd fred butcher cleaver retina steam overlay"),
        .init(title: "Runtime Engine (Native / Apple Silicon)", tab: .launch, keywords: "engine recomp metal arm64 gog installer windows launch arguments folder reset"),
        .init(title: "Hosting a Multiplayer Game", tab: .hosting, keywords: "hosting multiplayer room password port rules import export json"),
        .init(title: "Levels From the PS2 Disc", tab: .cutContent, keywords: "cut content unused leftover level ps2 disc image iso"),
    ]
}

struct ContentView: View {
    private let displayInfo = MacDisplayModes.buildOptions()

    @State private var screen: BrainTumblerScreen = (Snapshot.folder != nil ? .settings : .home)
    @State private var searchQuery = ""
    @State private var activeTab: LauncherTab = .display
    @State private var s = DisplaySettingsData()
    @State private var fixes = ModernizationFixesData()
    @State private var controls = ControlSettingsData()
    @State private var enhancedGraphics = EnhancedGraphicsData()
    @State private var gameplay = GameplayData()
    @State private var selectedResID: String = "custom"
    @State private var customWidthText = "1280"
    @State private var customHeightText = "800"
    @State private var gameDir = ""
    @State private var validGame = false
    @State private var engineKind: RecompEngineKind = .native
    @State private var windowsGameDir = ""
    @State private var recompReadiness = RecompBuilder.readiness(windowsGameDir: nil)
    @State private var isBuildingRecomp = false
    @State private var recompBuildProgress = RecompBuildProgress.idle
    @State private var recompBuildLog = ""
    @State private var recompBuildJob: RecompBuildJob? = nil
    @State private var isCancellingRecomp = false
    @State private var hasRecompBuildCache = RecompBuilder.hasBuildCache()
    @State private var hasEarlierRecompWork = RecompBuilder.hasEarlierWork()
    @State private var recompBuildError: String? = nil
    @State private var pendingRecompCheck: DispatchWorkItem?
    @State private var extraArgs = ""
    @State private var multiplayer = false
    @StateObject private var hosting = HostingModel()
    @State private var askReset: SettingsReset?
    @State private var profilesFound = 0
    @State private var profileNames: [String] = []
    @State private var toastMessage: String? = nil
    @State private var toastWorkItem: DispatchWorkItem?
    @State private var availableUpdate: ReleaseUpdate?
    @State private var testVersions = MacLauncherCore.testVersions
    @State private var updateError: String?
    @State private var gameState: HomeGameState?
    @State private var changingCutLevels = false
    @State private var gameWatchTimer: Timer?
    @State private var isUpdating = false
    @State private var onlinePlayers: Int?
    @State private var onlineServer: String?
    @State private var onlineChecked = Date.distantPast
    @State private var isCheckingOnline = false
    @State private var isLoading = true
    @State private var pendingSave: DispatchWorkItem?
    @State private var profileWatchTimer: Timer? = nil

    private var isSelectedResFullscreenSupported: Bool {
        displayInfo.supportedSet.contains("\(s.screen_width)x\(s.screen_height)")
    }

    private var canLaunchSelectedEngine: Bool {
        switch engineKind {
        case .native: return validGame
        case .recomp: return recompReadiness.canLaunch && !isBuildingRecomp
        }
    }

    private var playButtonTitle: String {
        if engineKind == .recomp {
            return isBuildingRecomp ? "Building…" : "Play Apple Silicon"
        }
        return "Play Single Player"
    }

    private var launchBarSubtitle: String {
        if engineKind == .recomp {
            if isBuildingRecomp {
                return "\(recompBuildProgress.stage) \(Int((recompBuildProgress.fraction * 100).rounded()))%"
            }
            if recompReadiness.canLaunch {
                return "Apple Silicon Recomp (Metal) · \((windowsGameDir as NSString).abbreviatingWithTildeInPath)"
            }
            if windowsGameDir.isEmpty {
                return "Select your Windows Steam/GOG Psychonauts folder under Engine."
            }
            if !recompReadiness.hasSupportedWindowsExe {
                return "Selected folder does not contain a supported Steam/GOG Psychonauts.exe."
            }
            if !recompReadiness.missingSystemTools.isEmpty {
                return "Apple Command Line Tools are needed to build. Click Choose Game to install them."
            }
            return "Click Build Apple Silicon Version under Choose Game to compile locally."
        }
        guard validGame else {
            return "Choose your Psychonauts folder or .app under Game."
        }
        let mode = s.fullscreen ? "Fullscreen" : "Windowed"
        let profileNote = profilesFound > 0
            ? "\(profilesFound) profile\(profilesFound == 1 ? "" : "s") synced"
            : "Auto-sync ready"
        return "\(s.screen_width)×\(s.screen_height) · \(mode) · \(profileNote)"
    }

    // The same frame as on Windows and Linux: a banner with the menu, tabs down the left side, and a
    // bottom bar with the status and Play.
    var body: some View {
        Group {
            switch screen {
            case .home:
                BrainTumblerHomeView(
                    version: MacLauncherCore.currentVersion,
                    singleBadge: engineKind == .recomp ? "Apple Silicon Metal" : "Native macOS",
                    multiBadge: onlinePlayers.map(OnlinePlayers.label)
                        ?? (engineKind == .recomp ? "Original Mac Version" : "Online & LAN"),
                    statusReady: canLaunchSelectedEngine,
                    statusTitle: canLaunchSelectedEngine ? "Ready to play" : (engineKind == .recomp ? "Apple Silicon build required" : "Choose your game copy"),
                    statusSubtitle: launchBarSubtitle,
                    canPlaySingle: canLaunchSelectedEngine,
                    canPlayMulti: validGame,
                    game: gameState,
                    update: availableUpdate,
                    isUpdating: isUpdating,
                    updateError: updateError,
                    onUpdate: { if let upd = availableUpdate { installUpdate(upd) } },
                    onSinglePlayer: { launchFromHome(multiplayerMode: false) },
                    onMultiplayer: { launchFromHome(multiplayerMode: true) },
                    onHostGame: {
                        activeTab = .hosting
                        screen = .settings
                    },
                    onOpenSettings: { screen = .settings },
                    onChooseGame: { screen = .chooseGame }
                )
            case .chooseGame:
                BrainTumblerGameChooserView(
                    engineKind: $engineKind,
                    nativeGameDir: $gameDir,
                    nativeValid: validGame,
                    windowsGameDir: $windowsGameDir,
                    recompReadiness: recompReadiness,
                    isBuildingRecomp: isBuildingRecomp,
                    recompBuildProgress: recompBuildProgress,
                    recompBuildLog: recompBuildLog,
                    isCancellingRecomp: isCancellingRecomp,
                    hasRecompBuildCache: hasRecompBuildCache,
                    hasEarlierRecompWork: hasEarlierRecompWork,
                    recompStatusIcon: recompStatusIcon,
                    recompStatusColor: recompStatusColor,
                    recompStatusText: recompStatusText,
                    onChooseNative: { chooseGameDir() },
                    onChooseWindowsOrGog: { chooseWindowsGameDir() },
                    onBuildRecomp: { buildAppleSiliconRecomp() },
                    onCancelRecomp: { cancelRecompBuild() },
                    onClearRecompCache: { clearRecompBuildCache() },
                    onStartFreshRecomp: { startFreshRecomp(rebuild: $0) },
                    onBack: { screen = .home }
                )
            case .settings:
                settingsShell
            }
        }
        .overlay(alignment: .bottom) { toast }
        .onAppear {
            load()
            if let folder = Snapshot.folder {
                Task {
                    await Snapshot.take(into: folder) { tab in
                        screen = tab == nil ? .home : .settings
                        if let tab { activeTab = tab }
                    }
                }
                return
            }
            checkUpdates(manual: false)
            refreshOnlinePlayers()
            Multiplayer.registerInviteLinks()
        }
        .onChange(of: selectedResID) { _, newID in
            guard !isLoading else { return }
            if let opt = displayInfo.options.first(where: { $0.id == newID }),
               let w = opt.width, let h = opt.height {
                s.screen_width = w
                s.screen_height = h
                customWidthText = "\(w)"
                customHeightText = "\(h)"
            }
        }
        .onChange(of: s.fullscreen) { _, isFS in
            guard !isLoading else { return }
            if isFS && !isSelectedResFullscreenSupported, let rec = displayInfo.recommended {
                applyNativeDisplayResolution(rec)
                showToast("Adjusted resolution to \(rec.0)×\(rec.1) for macOS fullscreen.")
            }
        }
        .onChange(of: s) { _, _ in scheduleAutoSave() }
        .onChange(of: fixes) { _, _ in scheduleAutoSave() }
        .onChange(of: controls) { _, _ in scheduleAutoSave() }
        .onChange(of: enhancedGraphics) { _, _ in scheduleAutoSave() }
        .onChange(of: gameplay) { _, _ in scheduleAutoSave() }
        .onChange(of: gameDir) { _, _ in scheduleAutoSave() }
        .onChange(of: extraArgs) { _, _ in scheduleAutoSave() }
        .onChange(of: multiplayer) { _, _ in scheduleAutoSave() }
        .alert(
            "\(askReset?.rawValue ?? "Reset")?",
            isPresented: Binding(get: { askReset != nil }, set: { if !$0 { askReset = nil } }),
            presenting: askReset
        ) { reset in
            Button("Reset", role: .destructive) {
                if reset == .recommended { restoreDefaults() } else { restoreGameDefaults() }
            }
            Button("Cancel", role: .cancel) {}
        } message: { _ in
            Text("This changes every setting in the launcher, including your key bindings. Your saves aren't touched.")
        }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
            guard !isLoading else { return }
            syncProfilesNow(showFeedback: false)
            refreshRecompReadiness()
            refreshOnlinePlayers()
            hosting.reload()
        }
        // Starts again when the wait changes
        .task(id: OnlinePlayers.refreshSeconds(onlinePlayers)) {
            while !Task.isCancelled {
                try? await Task.sleep(nanoseconds: OnlinePlayers.refreshSeconds(onlinePlayers) * 1_000_000_000)
                // Not while a game is in front
                if !Task.isCancelled, NSApp.isActive { refreshOnlinePlayers() }
            }
        }
        .onChange(of: screen) { _, _ in refreshOnlinePlayers() }
        .onDisappear {
            if let pending = pendingSave {
                pending.cancel()
                pendingSave = nil
                saveImmediate()
            }
            profileWatchTimer?.invalidate()
            profileWatchTimer = nil
            gameWatchTimer?.invalidate()
        }
    }

    private var settingsShell: some View {
        VStack(spacing: 0) {
            banner
            HStack(spacing: 0) {
                sidebar
                Divider()
                page
            }
            Divider()
            playBar
        }
    }

    private func launchFromHome(multiplayerMode: Bool, host: Bool = false) {
        guard gameState == nil else { return }
        if multiplayerMode {
            // Multiplayer always uses the original Mac version, also when single player uses the Recomp
            guard validGame else {
                screen = .chooseGame
                showToast("Multiplayer needs the original Mac version of Psychonauts. Choose it here first.")
                return
            }
            startFromHome(multiplayerMode: true) {
                multiplayer = true
                saveImmediate()
                return playMultiplayer(host: host)
            }
            return
        }
        if !canLaunchSelectedEngine {
            screen = .chooseGame
            return
        }
        startFromHome(multiplayerMode: false) {
            if engineKind != .recomp {
                multiplayer = false
                saveImmediate()
            }
            return play()
        }
    }

    /// Shows on the pressed button that the game is starting, and locks both until it closes or fails to start.
    /// `start` returns false if it already showed why the game can't start.
    private func startFromHome(multiplayerMode: Bool, start: @escaping () -> Bool) {
        guard !changingCutLevels else {
            showToast("Wait for the level files to finish updating.")
            return
        }
        gameState = HomeGameState(
            multiplayer: multiplayerMode, playing: false,
            status: multiplayerMode ? "Opening the multiplayer menu…" : "Starting Psychonauts…"
        )
        DispatchQueue.main.async { // after the button has been drawn
            if !GameProcess.isRunning(), !start() {
                gameState = nil
                return
            }
            let started = Date()
            var lastSeen = started
            var seen = false
            gameWatchTimer?.invalidate()
            gameWatchTimer = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { timer in
                let playing = gameState?.playing ?? false
                if GameProcess.isRunning() {
                    seen = true
                    lastSeen = Date()
                    if !playing, GameProcess.hasOpened() || Date().timeIntervalSince(started) > 20 {
                        gameState = HomeGameState(multiplayer: multiplayerMode, playing: true, status: "Psychonauts is running")
                    }
                    return
                }
                // Steam can close the game and start it again, so wait a little before giving up
                let wait: TimeInterval = playing ? 2 : seen ? 8 : multiplayerMode ? 60 : 20
                guard Date().timeIntervalSince(lastSeen) >= wait else { return }
                timer.invalidate()
                gameWatchTimer = nil
                gameState = nil
                if !playing {
                    showToast(seen
                        ? "Psychonauts closed before it opened. Try again, or try other settings."
                        : "Psychonauts didn't start. Check your copy under Choose Game, then try again.")
                }
            }
        }
    }

    private var banner: some View {
        HStack(spacing: 16) {
            if let appIcon = NSApp.applicationIconImage {
                Image(nsImage: appIcon)
                    .resizable()
                    .aspectRatio(contentMode: .fit)
                    .frame(width: 56, height: 56)
            }
            VStack(alignment: .leading, spacing: 2) {
                Text("PSYCHONAUTS (2005)")
                    .font(.caption)
                HStack(spacing: 8) {
                    Text("Brain Tumbler")
                        .font(.title2.weight(.bold))
                    StatusPill(text: "v\(MacLauncherCore.currentVersion)", tint: .orange)
                }
                Text("Settings, graphics, controls, fixes, and engine options")
                    .font(.subheadline)
                    .lineLimit(1)
            }
            Spacer(minLength: 12)
            Button {
                screen = .home
            } label: {
                Label("Home", systemImage: "chevron.left")
            }
            .buttonStyle(.bordered)
            Menu("Menu") {
                Menu("Updates") {
                    Button("Check for Updates") { checkUpdates(manual: true) }
                    Toggle("Get Test Versions", isOn: Binding(get: { testVersions }, set: { setTestVersions($0) }))
                        .disabled(isUpdating)
                }
                Menu("Advanced") {
                    Button("Open Settings Folder") {
                        let folder = MacLauncherCore.launcherConfigURL.deletingLastPathComponent()
                        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
                        NSWorkspace.shared.open(folder)
                    }
                    Button("Open Multiplayer Mods Folder") {
                        let folder = FileManager.default.homeDirectoryForCurrentUser
                            .appendingPathComponent("Library/Application Support/BrainTumblerMultiplayer/mods", isDirectory: true)
                        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
                        NSWorkspace.shared.open(folder)
                    }
                    Button("Open Multiplayer Logs") {
                        let logs = FileManager.default.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs", isDirectory: true)
                        let log = logs.appendingPathComponent("brain-tumbler.log")
                        if FileManager.default.fileExists(atPath: log.path) {
                            NSWorkspace.shared.activateFileViewerSelecting([log])
                        } else {
                            NSWorkspace.shared.open(logs)
                        }
                    }
                }
            }
            .fixedSize()
        }
        .foregroundStyle(.white)
        .padding(.horizontal, 20)
        .padding(.vertical, 12)
        .background {
            RoundedRectangle(cornerRadius: 10, style: .continuous)
                .fill(LinearGradient(
                    colors: [Color.accentColor.opacity(0.3), .clear],
                    startPoint: .leading,
                    endPoint: .trailing
                ))
                .background(Color(white: 0.06), in: RoundedRectangle(cornerRadius: 10, style: .continuous))
        }
        .environment(\.colorScheme, .dark)
        .padding(12)
    }

    private var filteredSearchItems: [SettingSearchItem] {
        let q = searchQuery.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !q.isEmpty else { return [] }
        return SettingSearchItem.catalog.filter {
            $0.title.lowercased().contains(q) || $0.keywords.lowercased().contains(q)
        }
    }

    private var sidebar: some View {
        VStack(spacing: 6) {
            TextField("Find a setting…", text: $searchQuery)
                .textFieldStyle(.roundedBorder)
                .padding(.bottom, 6)

            if !filteredSearchItems.isEmpty {
                VStack(alignment: .leading, spacing: 4) {
                    ForEach(filteredSearchItems) { item in
                        Button {
                            activeTab = item.tab
                            searchQuery = ""
                        } label: {
                            VStack(alignment: .leading, spacing: 1) {
                                Text(item.title)
                                    .font(.system(size: 12, weight: .medium))
                                    .lineLimit(1)
                                Text(item.tab.rawValue)
                                    .font(.system(size: 10.5))
                                    .foregroundStyle(.secondary)
                            }
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .padding(.horizontal, 10)
                            .padding(.vertical, 6)
                            .background(Color.primary.opacity(0.06), in: RoundedRectangle(cornerRadius: 6))
                        }
                        .buttonStyle(.plain)
                    }
                }
                .padding(.bottom, 6)
                Divider()
            }

            ForEach(LauncherTab.allCases) { tab in
                Button {
                    activeTab = tab
                } label: {
                    HStack(spacing: 12) {
                        Image(systemName: tab.icon)
                            .frame(width: 20)
                        Text(tab.rawValue)
                        Spacer(minLength: 0)
                    }
                    .padding(.horizontal, 12)
                    .frame(height: 36)
                    .background(
                        Color.primary.opacity(activeTab == tab ? 0.09 : 0),
                        in: RoundedRectangle(cornerRadius: 6, style: .continuous)
                    )
                    .overlay(alignment: .leading) {
                        if activeTab == tab {
                            Capsule()
                                .fill(Color.accentColor)
                                .frame(width: 3, height: 16)
                        }
                    }
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .keyboardShortcut(tab.shortcut, modifiers: .command)
                .accessibilityAddTraits(activeTab == tab ? .isSelected : [])
                .accessibilityIdentifier("\(tab.rawValue) tab")
            }
            Spacer(minLength: 0)
        }
        .padding(.horizontal, 12)
        .padding(.top, 8)
        .frame(width: 220)
    }

    private var page: some View {
        Form {
            if let upd = availableUpdate {
                Section {
                    HStack(spacing: 12) {
                        Image(systemName: "arrow.down.circle.fill")
                            .font(.title3)
                            .foregroundStyle(Color.accentColor)
                        Text("Brain Tumbler \(upd.label) is available.")
                            .font(.subheadline.weight(.medium))
                        Spacer()
                        if upd.canSelfInstall {
                            Button(isUpdating ? "Updating…" : "Install Update") {
                                installUpdate(upd)
                            }
                            .disabled(isUpdating)
                            .buttonStyle(.borderedProminent)
                        } else if let url = URL(string: upd.htmlURL) {
                            Link("View Release", destination: url)
                        }
                    }
                    .padding(.vertical, 2)
                }
            }

            switch activeTab {
            case .display: displayTabSections
            case .graphics: graphicsTabSections
            case .controls: controlsTabSections
            case .gameplay: gameplayTabSections
            case .fixes: fixesTabSections
            case .launch: launchTabSections
            case .hosting:
                HostingSections(
                    model: hosting,
                    start: { launchFromHome(multiplayerMode: true, host: true) },
                    notify: { showToast($0) }
                )
            case .cutContent:
                CutContentSections(gameDir: gameDir, changingFiles: $changingCutLevels,
                                   gameRunning: { gameState != nil || GameProcess.isRunning() },
                                   play: playCutLevel, notify: { showToast($0) })
            }
        }
        .formStyle(.grouped)
        .id(activeTab) // each tab opens at its top
    }

    /// A short message at the bottom of any screen
    @ViewBuilder private var toast: some View {
        if let msg = toastMessage {
            Text(msg)
                .font(.subheadline.weight(.medium))
                .padding(.horizontal, 14)
                .padding(.vertical, 8)
                .background(.regularMaterial, in: Capsule())
                .overlay(Capsule().stroke(Color.primary.opacity(0.12), lineWidth: 1))
                .shadow(color: .black.opacity(0.18), radius: 8, y: 3)
                .padding(.bottom, screen == .settings ? 84 : 14)
                .transition(.move(edge: .bottom).combined(with: .opacity))
        }
    }

    private var playBar: some View {
        HStack(spacing: 14) {
            VStack(alignment: .leading, spacing: 2) {
                HStack(spacing: 6) {
                    Circle()
                        .fill(canLaunchSelectedEngine ? Color.green : Color.orange)
                        .frame(width: 8, height: 8)
                    Text(canLaunchSelectedEngine ? "Ready to Play" : (engineKind == .recomp ? "Apple Silicon Build Required" : "Game Folder Required"))
                        .font(.subheadline.weight(.semibold))
                }
                Text(launchBarSubtitle)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .lineLimit(1)
            }

            Spacer(minLength: 12)

            ProminentPlayButton(isEnabled: canLaunchSelectedEngine, title: playButtonTitle) {
                saveImmediate()
                play()
            }
        }
        .padding(.horizontal, 20)
        .padding(.vertical, 12)
        .background(.bar)
    }

    @ViewBuilder
    private var displayTabSections: some View {
        Section("Display") {
            Picker("Resolution", selection: $selectedResID) {
                ForEach(displayInfo.options) { opt in
                    Text(opt.label).tag(opt.id)
                }
            }
            if selectedResID == ResolutionOption.custom.id {
                TextField("Custom Width", text: $customWidthText)
                    .onChange(of: customWidthText) { _, val in
                        if let w = Int(val), w >= 640 {
                            s.screen_width = w
                        }
                    }
                TextField("Custom Height", text: $customHeightText)
                    .onChange(of: customHeightText) { _, val in
                        if let h = Int(val), h >= 480 {
                            s.screen_height = h
                        }
                    }
            }
            Toggle("Fullscreen", isOn: $s.fullscreen)
            if s.fullscreen {
                Text("Note: The 64-bit macOS port ignores FullScreen=true on startup on Apple Silicon. Press Control + Command + F once the window opens, or toggle Fullscreen in-game.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }
            if s.fullscreen && !isSelectedResFullscreenSupported && !displayInfo.supportedSet.isEmpty {
                HStack(spacing: 8) {
                    Text("macOS fullscreen requires a display-supported mode (marked ★) or Psychonauts falls back to 800×600 windowed.")
                        .font(.caption)
                        .foregroundStyle(.orange)
                    if let rec = displayInfo.recommended {
                        Button("Use \(rec.0)×\(rec.1)") {
                            applyNativeDisplayResolution(rec)
                        }
                        .controlSize(.small)
                    }
                }
            }
            Toggle("Vertical Sync (VSync, disable to fix mouse lag)", isOn: $s.vsync)
            Slider(value: $s.gamma_correction, in: 0.5...2.0, step: 0.05) {
                Text(String(format: "Gamma (%.2f)", s.gamma_correction))
            }
        }
    }

    @ViewBuilder
    private var graphicsTabSections: some View {
        Section("Graphics Quality") {
            Toggle("Shadows", isOn: $s.shadows)
            Toggle("Anti-Aliasing (FSAA)", isOn: $s.fsaa)
            Toggle("Full-Screen Effects (FSFX)", isOn: $s.fsfx)
            Toggle("Advanced Shading", isOn: $s.advanced_shading)
        }

        Section {
            Picker("Object Detail Distance (LOD)", selection: $enhancedGraphics.lod_mode) {
                Text("Default").tag("default")
                Text("Extended (2x)").tag("extended")
                Text("Ultra (3x)").tag("ultra")
                Text("Maximum (No Fade / Full Detail)").tag("max")
            }
            HStack {
                Text("Draw Distance")
                Slider(value: $enhancedGraphics.draw_distance_scale, in: 1.0...4.0, step: 0.5)
                Text(String(format: "%.1fx", enhancedGraphics.draw_distance_scale))
                    .monospacedDigit()
                    .frame(width: 44, alignment: .trailing)
            }
            Picker("Distance Fog", selection: $enhancedGraphics.fog_mode) {
                Text("Default").tag("default")
                Text("2x Farther").tag("far")
                Text("4x Farther").tag("minimal")
                Text("Disabled").tag("off")
            }
            Picker("Anisotropic Filtering", selection: $enhancedGraphics.anisotropic_filtering) {
                Text("Default").tag(0)
                Text("2x").tag(2)
                Text("4x").tag(4)
                Text("8x").tag(8)
                Text("16x (Best)").tag(16)
            }
            Picker("Texture Sharpness (Mipmap Bias)", selection: $enhancedGraphics.texture_lod_bias) {
                Text("Default (0.0)").tag(0.0)
                Text("Sharp (-0.5)").tag(-0.5)
                Text("Extra Sharp (-1.0)").tag(-1.0)
            }
            HStack {
                Text("Camera FOV")
                Slider(
                    value: Binding(
                        get: { Double(enhancedGraphics.fov_override == 0 ? 74 : enhancedGraphics.fov_override) },
                        set: { let v = Int($0.rounded()); enhancedGraphics.fov_override = v <= 74 ? 0 : v }
                    ),
                    in: 74...120,
                    step: 1
                )
                Text(enhancedGraphics.fov_override == 0 ? "Default" : "\(enhancedGraphics.fov_override)°")
                    .monospacedDigit()
                    .frame(width: 52, alignment: .trailing)
            }
            Picker("Menu Blur / Effects Quality", selection: $enhancedGraphics.blur_quality) {
                Text("Default (1x)").tag(1)
                Text("2x").tag(2)
                Text("4x").tag(4)
                Text("8x").tag(8)
            }
            Picker("Character Shadow Resolution", selection: $enhancedGraphics.shadow_resolution) {
                Text("Default (1x)").tag(1)
                Text("2x (256 / 128)").tag(2)
                Text("4x (512 / 256)").tag(4)
                Text("8x (1024 / 512)").tag(8)
            }
            Toggle("Alpha-to-Coverage (Foliage Anti-Aliasing)", isOn: $enhancedGraphics.alpha_to_coverage)
            Toggle("Force Trilinear Texture Filtering", isOn: $enhancedGraphics.trilinear_filtering)
            Toggle("Disable Bloom / Glare", isOn: $enhancedGraphics.disable_bloom)
            Toggle("Disable Motion Blur", isOn: $enhancedGraphics.disable_motion_blur)
            Toggle("Disable Screen Distortion / Psychedelic Warp", isOn: $enhancedGraphics.disable_screen_distortion)
            Text("Applied at launch via libpsygraphics.dylib. When all options are Default, Psychonauts launches untouched.")
                .font(.caption)
                .foregroundStyle(.secondary)
        } header: {
            HStack {
                Text("Enhanced Graphics")
                Spacer()
                Button("Recommended") { resetEnhancedGraphics(to: .recommended) }
                    .controlSize(.small)
                    .disabled(enhancedGraphics == .recommended)
                Button("Game Defaults") { resetEnhancedGraphics(to: EnhancedGraphicsData()) }
                    .controlSize(.small)
                    .disabled(enhancedGraphics.isDefault)
            }
        }
    }

    @ViewBuilder
    private var launchTabSections: some View {
        Section("Engine") {
            engineSectionContent
        }
        .onChange(of: engineKind) { _, newValue in
            guard !isLoading else { return }
            UserDefaults.standard.set(newValue.rawValue, forKey: RecompBuilder.engineDefaultsKey)
            scheduleRecompReadinessCheck(immediate: true)
        }
        .onChange(of: windowsGameDir) { _, newValue in
            guard !isLoading else { return }
            UserDefaults.standard.set(newValue, forKey: RecompBuilder.windowsDirDefaultsKey)
            recompBuildError = nil
            scheduleRecompReadinessCheck(immediate: false)
        }

        Section("Game") {
            HStack {
                TextField("Psychonauts Folder or .app", text: $gameDir)
                Button("Choose…") { chooseGameDir() }
            }
            TextField("Extra Launch Arguments", text: $extraArgs)
            Text("Settings: \(MacLauncherCore.displaySettingsURL.path)")
                .font(.caption)
                .foregroundStyle(.secondary)
        }

        Section("Reset All Settings") {
            resetRow(.recommended, "See farther with more detail and a wider view, and use modern controls.")
            resetRow(.gameDefaults, "Everything the way the game shipped in 2005.")
        }
    }

    @ViewBuilder
    private var engineSectionContent: some View {
        Picker("Runtime Engine", selection: $engineKind) {
            Text("Native macOS App").tag(RecompEngineKind.native)
            Text("Apple Silicon Recomp (Metal)").tag(RecompEngineKind.recomp)
        }
        .pickerStyle(.segmented)
        .disabled(isBuildingRecomp)

        if engineKind == .recomp {
            HStack {
                TextField("Windows Steam/GOG Folder or GOG setup_psychonauts_*.exe", text: $windowsGameDir)
                    .disabled(isBuildingRecomp)
                Button("Choose Folder or GOG Installer…") { chooseWindowsGameDir() }
                    .disabled(isBuildingRecomp)
            }

            HStack(spacing: 10) {
                Image(systemName: recompStatusIcon)
                    .foregroundStyle(recompStatusColor)
                Text(recompStatusText)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                Spacer()
                Button(recompReadiness.hasCachedBinary ? "Rebuild Apple Silicon" : "Build Apple Silicon Version") {
                    buildAppleSiliconRecomp()
                }
                .buttonStyle(.borderedProminent)
                .disabled(isBuildingRecomp || !recompReadiness.canBuild)
            }

            RecompBuildDetails(
                isBuilding: isBuildingRecomp,
                isCancelling: isCancellingRecomp,
                progress: recompBuildProgress,
                log: recompBuildLog,
                hasBuildCache: hasRecompBuildCache,
                hasEarlierWork: hasEarlierRecompWork,
                canBuild: recompReadiness.canBuild,
                onCancel: { cancelRecompBuild() },
                onClearCache: { clearRecompBuildCache() },
                onStartFresh: { startFreshRecomp(rebuild: $0) }
            )

            Text("Cached binary: \((recompReadiness.cachedBinaryURL.path as NSString).abbreviatingWithTildeInPath)")
                .font(.caption2)
                .foregroundStyle(.secondary)
        } else {
            Text("Uses your installed macOS Psychonauts.app with Enhanced Graphics and multiplayer.")
                .font(.caption)
                .foregroundStyle(.secondary)
        }
    }

    private func resetRow(_ reset: SettingsReset, _ detail: String) -> some View {
        LabeledContent {
            Button("Reset") { askReset = reset }
        } label: {
            Text(reset.rawValue)
            Text(detail)
        }
    }

    private func toggle(_ title: String, _ detail: String, isOn: Binding<Bool>) -> some View {
        Toggle(isOn: isOn) {
            Text(title)
            Text(detail)
        }
    }

    private func percentPicker(_ title: String, _ detail: String, _ name: String, _ value: Binding<Int>) -> some View {
        Picker(selection: value) {
            ForEach(GameplayData.percentChoices[name, default: []], id: \.0) { choice in
                Text(choice.1).tag(choice.0)
            }
        } label: {
            Text(title)
            Text(detail)
        }
    }

    @ViewBuilder
    private var gameplayTabSections: some View {
        Section {
            toggle("Friendly Animals at Camp",
                   "Bears and cougars leave Raz alone, and he can't hurt them.",
                   isOn: Binding(
                       get: { !gameplay.hostile_camp_animals },
                       set: { gameplay.hostile_camp_animals = !$0 }
                   ))
            toggle("Protect Harmless Animals",
                   "Raz can't attack squirrels, birds, or seagulls, as in Psychonauts 2. Leave off for the Holiday Dinner achievement.",
                   isOn: $gameplay.protect_animals)
        } header: {
            Text("Animals")
        } footer: {
            Text("Gameplay options are for single player. In multiplayer, the host picks the rules.")
        }

        Section("Difficulty") {
            toggle("Enemies Attack",
                   "When off, enemies leave Raz alone and nothing hurts him. A boss fight may need this on.",
                   isOn: $gameplay.enemies_attack)
            percentPicker("Enemy Health", "How many hits enemies and bosses take.", "enemy_health", $gameplay.enemy_health)
            percentPicker("Enemy Speed", "How fast enemies move and attack.", "enemy_speed", $gameplay.enemy_speed)
            toggle("One-Hit KO", "Any hit knocks Raz out.", isOn: $gameplay.one_hit_ko)
        }

        Section("Speed and Size") {
            percentPicker("Gravity", "How fast Raz falls. Lower gravity also means higher jumps.", "gravity", $gameplay.gravity)
            percentPicker("Player Speed", "How fast Raz runs, rolls, and grinds.", "player_speed", $gameplay.player_speed)
            percentPicker("Player Size", "How big Raz is.", "player_size", $gameplay.player_size)
        }

        Section("Cheats") {
            toggle("Unlock All Abilities",
                   "Raz has every PSI power. Turn this off to go back to the ones he has earned.",
                   isOn: $gameplay.unlock_powers)
            toggle("Unlock All Items",
                   "Raz gets every shop item and tool, but no story items. They stay in your save.",
                   isOn: $gameplay.unlock_items)
            percentPicker("Damage Taken", "How much health Raz loses when he gets hurt.", "damage_taken", $gameplay.damage_taken)
            toggle("Regenerate Health",
                   "Raz slowly heals, as he does at a high rank.",
                   isOn: $gameplay.regenerate_health)
            toggle("Unlimited Lives",
                   "Raz is never thrown out of a mind for running out of lives.",
                   isOn: $gameplay.unlimited_lives)
            toggle("Unlimited PSI Blast and Confusion",
                   "Ammo refills by itself.",
                   isOn: $gameplay.unlimited_ammo)
        }
    }

    private var bugFixStatus: String {
        let total = ModernizationFixesData.bugFixes.count
        return fixes.bugFixesOn > 0 && fixes.bugFixesOn < total
            ? "\(fixes.bugFixesOn) of \(total) fixes are on."
            : "Fixes \(total) mistakes in the original game."
    }

    @ViewBuilder
    private var fixesTabSections: some View {
        Section {
            toggle("Fix Known Bugs", bugFixStatus, isOn: $fixes.allBugFixes)
            if !fixes.allBugFixes {
                toggle("Raz Speaks His Own Lines",
                       "Boyd the milkman and Dr. Loboto no longer say Raz's replies for him.",
                       isOn: $fixes.fix_raz_lines)
                toggle("Boyd's Missing Replies",
                       "Boyd answers when Raz shows him the hedge trimmers or Lili's bracelet.",
                       isOn: $fixes.fix_boyd_items)
                toggle("Fred's Missing Comments",
                       "Fred talks about his gnome, teddy bear, and gurney wheel when you use them.",
                       isOn: $fixes.fix_fred_props)
                toggle("Butcher's Leftover Flames",
                       "The cleaver flames go out when the Butcher leaves, instead of burning in the air.",
                       isOn: $fixes.fix_cleaver_fire)
            }
        } header: {
            Text("Original Game Bugs")
        } footer: {
            Text("Fixed while the game runs, in single player. The game's files aren't changed.")
        }

        Section("macOS Compatibility") {
            Toggle("Disable Retina HiDPI Scaling (Optional, enable if cursor is offset)", isOn: $fixes.macos_disable_retina_hidpi)
            Toggle("Disable Steam Overlay Injection (Prevents Startup Crashes)", isOn: $fixes.macos_disable_steam_overlay)
        }
    }

    @ViewBuilder
    private var controlsTabSections: some View {
        Section("Save Profiles") {
            HStack(spacing: 10) {
                VStack(alignment: .leading, spacing: 2) {
                    if profileNames.isEmpty {
                        Text("No save profiles found yet")
                            .font(.subheadline.weight(.medium))
                        Text("Create a profile in-game and the launcher will auto-sync your camera and controls to it.")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    } else {
                        Text("Auto-synced to \(profileNames.count) profile\(profileNames.count == 1 ? "" : "s")")
                            .font(.subheadline.weight(.medium))
                        Text(profileNames.joined(separator: ", "))
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                }
                Spacer()
                Button("Sync Profiles") {
                    syncProfilesNow(showFeedback: true)
                }
                .controlSize(.small)
            }
        }

        Section("Camera Behavior & Feel") {
            Picker("Horizontal Camera (X)", selection: $controls.modern_cam_horiz) {
                Text("Modern (Right = Look Right)").tag(true)
                Text("Classic 2005 (Inverted X)").tag(false)
            }
            Picker("Vertical Camera (Y)", selection: $controls.modern_cam_vert) {
                Text("Modern (Up = Look Up)").tag(true)
                Text("Inverted (Flight Style)").tag(false)
            }
            Picker("First-Person Vertical Aim", selection: $controls.invert_fp_vert) {
                Text("Standard (Up = Aim Up)").tag(false)
                Text("Inverted (Flight Style)").tag(true)
            }
            Toggle("Auto-Center Camera Behind Raz While Moving", isOn: $controls.auto_center_camera)
            Toggle("Auto-Level Camera Pitch While Moving (Off = Keep Camera Pitch)", isOn: $controls.auto_level_camera_pitch)
            Slider(value: $controls.mouse_sensitivity, in: 0.10...2.00, step: 0.05) {
                Text(String(format: "Mouse Sensitivity (%.2f)", controls.mouse_sensitivity))
            }
            Slider(value: $controls.joystick_deadzone, in: 0.05...0.40, step: 0.01) {
                Text(String(format: "Controller Deadzone (%.2f)", controls.joystick_deadzone))
            }
            Toggle("Controller Vibration (Rumble)", isOn: $controls.enable_rumble)
            Toggle("Fix Modern Controller Camera Spin (Remap Right Stick)", isOn: $fixes.fix_controller_spin)
            Picker("In-Game Button Prompts", selection: $controls.controller_prompts) {
                Text("Auto (Match Your Controller)").tag("auto")
                Text("Original (Game Default)").tag("original")
                Text("Xbox (A / B / X / Y)").tag("xbox")
                Text("PlayStation (Cross / Circle / Square / Triangle)").tag("playstation")
                Text("Nintendo Switch (B / A / Y / X)").tag("switch")
            }
            Toggle("Swap Nintendo Switch A/B & X/Y Face Buttons", isOn: $controls.controller_swap_abxy)
            Text(
                profilesFound > 0
                    ? "Synced automatically with \(profilesFound) saved profile(s)."
                    : "Synced automatically to player profiles as soon as one is created."
            )
            .font(.caption)
            .foregroundStyle(.secondary)
        }

        Section("Keyboard & Mouse Bindings") {
            HStack {
                Text("Layout Preset")
                Spacer()
                Button("Modern PC (E Interact)") {
                    controls.keyboard_bindings = ControlPresets.modernKeyboard
                    showToast("Applied Modern PC keyboard & mouse preset.")
                }
                .controlSize(.small)
                Button("Classic PC (F Interact)") {
                    controls.keyboard_bindings = ControlPresets.classicKeyboard
                    showToast("Applied Classic Psychonauts keyboard preset.")
                }
                .controlSize(.small)
                Button("ESDF") {
                    controls.keyboard_bindings = ControlPresets.esdfKeyboard
                    showToast("Applied ESDF keyboard preset.")
                }
                .controlSize(.small)
            }

            ForEach(ControlPresets.actions) { act in
                Picker(act.label, selection: bindingForAction(act.key, isGamepad: false)) {
                    ForEach(ControlPresets.keyboardOptions) { opt in
                        Text(opt.label).tag(opt.token)
                    }
                }
            }
        }

        Section("Controller / Gamepad Bindings") {
            HStack {
                Text("Controller Preset")
                Spacer()
                Button("Modern Controller (Xbox / PS / Deck)") {
                    controls.gamepad_bindings = ControlPresets.modernGamepad
                    showToast("Applied Modern Controller layout.")
                }
                .controlSize(.small)
                Button("Classic Gamepad") {
                    controls.gamepad_bindings = ControlPresets.classicGamepad
                    showToast("Applied Classic Psychonauts gamepad layout.")
                }
                .controlSize(.small)
            }

            ForEach(ControlPresets.actions) { act in
                Picker(act.label, selection: bindingForAction(act.key, isGamepad: true)) {
                    ForEach(ControlPresets.gamepadOptions) { opt in
                        Text(opt.label).tag(opt.token)
                    }
                }
            }
        }
    }

    private func bindingForAction(_ actionKey: String, isGamepad: Bool) -> Binding<String> {
        Binding(
            get: {
                let map = isGamepad ? controls.gamepad_bindings : controls.keyboard_bindings
                let fallbackOpts = isGamepad ? ControlPresets.gamepadOptions : ControlPresets.keyboardOptions
                let current = map[actionKey] ?? fallbackOpts.first?.token ?? ""
                if let match = fallbackOpts.first(where: { $0.token.caseInsensitiveCompare(current) == .orderedSame }) {
                    return match.token
                }
                return fallbackOpts.first?.token ?? current
            },
            set: { newToken in
                setBindingWithSwap(action: actionKey, newToken: newToken, isGamepad: isGamepad)
            }
        )
    }

    private func setBindingWithSwap(action: String, newToken: String, isGamepad: Bool) {
        var map = isGamepad ? controls.gamepad_bindings : controls.keyboard_bindings
        let oldToken = map[action] ?? ""
        if oldToken.caseInsensitiveCompare(newToken) == .orderedSame {
            return
        }
        var swappedAction: String? = nil
        for (otherKey, otherVal) in map where otherKey != action {
            if otherVal.caseInsensitiveCompare(newToken) == .orderedSame {
                map[otherKey] = oldToken
                swappedAction = otherKey
                break
            }
        }
        map[action] = newToken
        if isGamepad {
            controls.gamepad_bindings = map
        } else {
            controls.keyboard_bindings = map
        }
        if let swapped = swappedAction {
            let label = ControlPresets.actions.first(where: { $0.key == swapped })?.label ?? swapped
            showToast("Swapped binding with \(label).")
        }
    }

    private func showToast(_ message: String) {
        toastWorkItem?.cancel()
        withAnimation(.easeInOut(duration: 0.2)) {
            toastMessage = message
        }
        let item = DispatchWorkItem {
            withAnimation(.easeInOut(duration: 0.25)) {
                toastMessage = nil
            }
        }
        toastWorkItem = item
        DispatchQueue.main.asyncAfter(deadline: .now() + 3.2, execute: item)
    }

    private func applyNativeDisplayResolution(_ native: (Int, Int)) {
        s.screen_width = native.0
        s.screen_height = native.1
        customWidthText = "\(native.0)"
        customHeightText = "\(native.1)"
        let key = "\(native.0)x\(native.1)"
        selectedResID = displayInfo.options.contains(where: { $0.id == key }) ? key : ResolutionOption.custom.id
    }

    private func syncResolutionSelection() {
        let key = "\(s.screen_width)x\(s.screen_height)"
        selectedResID = displayInfo.options.contains(where: { $0.id == key }) ? key : ResolutionOption.custom.id
        customWidthText = "\(s.screen_width)"
        customHeightText = "\(s.screen_height)"
    }

    private func load() {
        isLoading = true
        let loaded = MacLauncherCore.loadAll()
        s = loaded.settings
        fixes = loaded.fixes
        controls = loaded.controls
        enhancedGraphics = loaded.enhancedGraphics
        gameplay = loaded.gameplay
        gameDir = loaded.gameDir
        validGame = MacLauncherCore.isValidGameDir(gameDir)
        extraArgs = loaded.extraArgs
        multiplayer = loaded.multiplayer
        let defaults = UserDefaults.standard
        let savedEngineRaw = defaults.string(forKey: RecompBuilder.engineDefaultsKey)
        engineKind = RecompEngineKind(rawValue: savedEngineRaw ?? "") ?? .native
        windowsGameDir = defaults.string(forKey: RecompBuilder.windowsDirDefaultsKey) ?? ""
        if windowsGameDir.isEmpty {
            let nativeFound = validGame
            let hasSavedEngine = (savedEngineRaw != nil)
            DispatchQueue.global(qos: .userInitiated).async {
                if let detected = RecompBuilder.autoDetectWindowsSource() {
                    let isArm64 = RecompBuilder.isAppleSiliconHost()
                    DispatchQueue.main.async {
                        if windowsGameDir.isEmpty {
                            windowsGameDir = detected.path
                            defaults.set(detected.path, forKey: RecompBuilder.windowsDirDefaultsKey)
                            if !hasSavedEngine && !nativeFound && isArm64 {
                                engineKind = .recomp
                                defaults.set(RecompEngineKind.recomp.rawValue, forKey: RecompBuilder.engineDefaultsKey)
                            }
                            refreshRecompReadiness()
                        }
                    }
                }
            }
        }
        refreshRecompReadiness()
        profilesFound = loaded.profilesFound
        profileNames = loaded.profileNames
        syncResolutionSelection()
        DispatchQueue.main.async { isLoading = false }
    }

    private func syncProfilesNow(showFeedback: Bool) {
        let (modified, total) = MacLauncherCore.applyProfileFixes(
            controls: controls,
            fixControllerSpin: fixes.fix_controller_spin,
            gameDir: gameDir
        )
        profilesFound = total
        profileNames = MacLauncherCore.listProfileNames(gameDir: gameDir)
        if showFeedback {
            if total == 0 {
                showToast("No save profiles found yet. Launch Psychonauts and create a profile first.")
            } else if modified > 0 {
                showToast("Synced controls to \(modified) of \(total) profile\(total == 1 ? "" : "s").")
            } else {
                showToast("All \(total) profile\(total == 1 ? "" : "s") are already up to date.")
            }
        }
    }

    private func startProfileWatcher(pid: pid_t) {
        profileWatchTimer?.invalidate()
        profileWatchTimer = Timer.scheduledTimer(withTimeInterval: 2.5, repeats: true) { timer in
            let alive = (kill(pid, 0) == 0)
            let (modified, total) = MacLauncherCore.applyProfileFixes(
                controls: controls,
                fixControllerSpin: fixes.fix_controller_spin,
                gameDir: gameDir
            )
            profilesFound = total
            profileNames = MacLauncherCore.listProfileNames(gameDir: gameDir)
            if modified > 0 {
                showToast("Auto-synced new profile controls (\(total) total).")
            }
            if !alive {
                timer.invalidate()
                profileWatchTimer = nil
            }
        }
    }

    private func restoreDefaults() {
        isLoading = true
        s = DisplaySettingsData()
        if let rec = displayInfo.recommended {
            s.screen_width = rec.0
            s.screen_height = rec.1
        }
        fixes = ModernizationFixesData()
        enhancedGraphics = .recommended
        gameplay = GameplayData()
        controls = ControlSettingsData(
            keyboard_bindings: ControlPresets.modernKeyboard,
            gamepad_bindings: ControlPresets.modernGamepad
        )
        extraArgs = ""
        multiplayer = false
        syncResolutionSelection()
        DispatchQueue.main.async {
            isLoading = false
            saveImmediate()
            showToast("Reset all settings to recommended.")
        }
    }

    private func restoreGameDefaults() {
        isLoading = true
        s = DisplaySettingsData()
        if let rec = displayInfo.recommended {
            s.screen_width = rec.0
            s.screen_height = rec.1
        }
        fixes = ModernizationFixesData(
            uninvert_camera: false,
            disable_smart_camera: false,
            fix_controller_spin: false,
            macos_disable_retina_hidpi: false,
            macos_disable_steam_overlay: false,
            fix_raz_lines: false,
            fix_boyd_items: false,
            fix_fred_props: false,
            fix_cleaver_fire: false
        )
        enhancedGraphics = EnhancedGraphicsData()
        gameplay = GameplayData()
        controls = ControlSettingsData(
            modern_cam_horiz: false,
            modern_cam_vert: false,
            invert_fp_vert: false,
            auto_center_camera: true,
            auto_level_camera_pitch: true,
            enable_rumble: true,
            mouse_sensitivity: 0.50,
            joystick_deadzone: 0.15,
            controller_prompts: "original",
            keyboard_bindings: ControlPresets.classicKeyboard,
            gamepad_bindings: ControlPresets.classicGamepad
        )
        extraArgs = ""
        multiplayer = false
        syncResolutionSelection()
        DispatchQueue.main.async {
            isLoading = false
            saveImmediate()
            showToast("Reset all settings to game defaults.")
        }
    }

    private func resetEnhancedGraphics(to values: EnhancedGraphicsData) {
        enhancedGraphics = values
        saveImmediate()
        showToast("Enhanced Graphics reset.")
    }

    private func scheduleAutoSave() {
        guard !isLoading else { return }
        pendingSave?.cancel()
        let work = DispatchWorkItem { saveImmediate() }
        pendingSave = work
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.12, execute: work)
    }

    private func saveImmediate() {
        pendingSave?.cancel()
        pendingSave = nil
        do {
            let (_, total) = try MacLauncherCore.saveAll(
                settings: s,
                fixes: fixes,
                controls: controls,
                enhancedGraphics: enhancedGraphics,
                gameplay: gameplay,
                gameDir: gameDir,
                extraArgs: extraArgs,
                multiplayer: multiplayer
            )
            validGame = MacLauncherCore.isValidGameDir(gameDir)
            profilesFound = total
            profileNames = MacLauncherCore.listProfileNames(gameDir: gameDir)
        } catch {
            showToast("Could not apply settings: \(error.localizedDescription)")
        }
    }

    private func chooseGameDir() {
        let panel = NSOpenPanel()
        panel.title = "Choose Psychonauts Folder or .app"
        panel.canChooseDirectories = true
        panel.canChooseFiles = true
        panel.allowsMultipleSelection = false
        if panel.runModal() == .OK, let url = panel.url {
            gameDir = url.path
        }
    }

    private func chooseWindowsGameDir() {
        let panel = NSOpenPanel()
        panel.title = "Choose Windows Psychonauts Folder or GOG Offline Installer"
        panel.message = "Select your installed Windows Steam/GOG Psychonauts folder (with Psychonauts.exe) or a folder/file containing GOG offline installer setup_psychonauts_*.exe + -1.bin + -2.bin."
        panel.canChooseDirectories = true
        panel.canChooseFiles = true
        panel.allowsMultipleSelection = false
        if panel.runModal() == .OK, let url = panel.url {
            windowsGameDir = url.path
        }
    }

    private func refreshRecompReadiness() {
        scheduleRecompReadinessCheck(immediate: true)
    }

    private func scheduleRecompReadinessCheck(immediate: Bool) {
        pendingRecompCheck?.cancel()
        let pathSnapshot = windowsGameDir.trimmingCharacters(in: .whitespacesAndNewlines)
        let work = DispatchWorkItem {
            let dirURL = pathSnapshot.isEmpty ? nil : URL(fileURLWithPath: pathSnapshot)
            DispatchQueue.global(qos: .userInitiated).async {
                let result = RecompBuilder.readiness(windowsGameDir: dirURL)
                DispatchQueue.main.async {
                    if windowsGameDir.trimmingCharacters(in: .whitespacesAndNewlines) == pathSnapshot {
                        recompReadiness = result
                    }
                }
            }
        }
        pendingRecompCheck = work
        if immediate {
            work.perform()
        } else {
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.25, execute: work)
        }
    }

    private var recompStatusIcon: String {
        if isBuildingRecomp { return "gearshape.2.fill" }
        if recompBuildError != nil { return "xmark.octagon.fill" }
        if recompReadiness.canLaunch { return recompReadiness.buildOutdated ? "arrow.triangle.2.circlepath" : "checkmark.circle.fill" }
        if windowsGameDir.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty { return "info.circle.fill" }
        if case .none = recompReadiness.sourceKind { return "xmark.octagon.fill" }
        if case .gogMissingParts = recompReadiness.sourceKind { return "exclamationmark.triangle.fill" }
        if case .installedFolder = recompReadiness.sourceKind, !recompReadiness.hasSupportedWindowsExe { return "xmark.octagon.fill" }
        if !recompReadiness.missingSystemTools.isEmpty { return "exclamationmark.triangle.fill" }
        return "hammer.fill"
    }

    private var recompStatusColor: Color {
        if isBuildingRecomp { return .accentColor }
        if recompBuildError != nil { return .red }
        if recompReadiness.canLaunch { return recompReadiness.buildOutdated ? .orange : .green }
        if windowsGameDir.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty { return .accentColor }
        if case .none = recompReadiness.sourceKind { return .red }
        if case .gogMissingParts = recompReadiness.sourceKind { return .orange }
        if case .installedFolder = recompReadiness.sourceKind, !recompReadiness.hasSupportedWindowsExe { return .red }
        if !recompReadiness.missingSystemTools.isEmpty { return .orange }
        return .accentColor
    }

    private var recompStatusText: String {
        if isBuildingRecomp {
            return "Setting up build tools, unpacking, and compiling native arm64 Apple Silicon app (1 to 2 minutes)..."
        }
        if let err = recompBuildError {
            return err
        }
        if recompReadiness.canLaunch && recompReadiness.buildOutdated {
            return "An engine update is available. Rebuild to get it, or keep playing this build."
        }
        if recompReadiness.canLaunch {
            return "Apple Silicon Metal build is ready to play (standalone native engine; multiplayer hooks in progress)."
        }
        if windowsGameDir.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty {
            return "Download your GOG offline installer into Downloads (auto-detected) or pick your Windows Steam/GOG Psychonauts folder."
        }
        switch recompReadiness.sourceKind {
        case .none:
            return "No supported Psychonauts.exe or GOG setup_psychonauts_*.exe found at the selected path."
        case .gogMissingParts(let exe):
            return "Found \(exe.lastPathComponent), but missing sibling -1.bin and/or -2.bin parts in the same folder."
        case .installedFolder:
            if !recompReadiness.hasSupportedWindowsExe {
                return "No supported Steam/GOG Psychonauts.exe found in the selected folder."
            }
            if !recompReadiness.missingSystemTools.isEmpty {
                return "Apple Command Line Tools are needed (missing \(recompReadiness.missingSystemTools.joined(separator: ", ")))."
            }
            return "Windows Psychonauts.exe verified. Click Build Apple Silicon Version to compile automatically."
        case .gogOfflineInstaller(let exe):
            if !recompReadiness.missingSystemTools.isEmpty {
                return "Apple Command Line Tools are needed (missing \(recompReadiness.missingSystemTools.joined(separator: ", ")))."
            }
            return "GOG offline installer detected (\(exe.lastPathComponent)). Click Build Apple Silicon Version to unpack and build automatically."
        }
    }

    private func buildAppleSiliconRecomp() {
        let trimmed = windowsGameDir.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, !isBuildingRecomp else { return }
        isBuildingRecomp = true
        recompBuildError = nil
        recompBuildLog = "Starting native Apple Silicon recompilation...\n"
        let dirURL = URL(fileURLWithPath: trimmed)
        recompBuildProgress = .starting
        let job = RecompBuildJob()
        recompBuildJob = job
        isCancellingRecomp = false
        RecompBuilder.build(
            windowsSource: dirURL,
            job: job,
            onLog: { chunk in
                DispatchQueue.main.async {
                    recompBuildLog += chunk
                    if recompBuildLog.count > 16000 {
                        recompBuildLog = String(recompBuildLog.suffix(12000))
                    }
                }
            },
            onProgress: { progress in
                DispatchQueue.main.async {
                    recompBuildProgress = progress
                }
            },
            onFinish: { err in
                DispatchQueue.main.async {
                    isBuildingRecomp = false
                    isCancellingRecomp = false
                    recompBuildJob = nil
                    checkEarlierRecompWork()
                    recompBuildError = job.isCancelled ? nil : err
                    if err == nil {
                        recompBuildProgress = RecompBuildProgress(fraction: 1.0, stage: "Apple Silicon build complete!")
                    }
                    refreshRecompReadiness()
                    if job.isCancelled {
                        showToast("Build cancelled.")
                    } else if let err {
                        showToast("Apple Silicon build failed: \(err)")
                    } else {
                        showToast("Apple Silicon build finished! Ready to play.")
                    }
                }
            }
        )
    }

    private func cancelRecompBuild() {
        isCancellingRecomp = true
        recompBuildJob?.cancel()
    }

    private func clearRecompBuildCache() {
        guard !isBuildingRecomp else { return }
        do {
            try RecompBuilder.clearBuildCache()
            showToast("Build cache cleared.")
        } catch {
            showToast("Couldn't clear the build cache: \(error.localizedDescription)")
        }
        checkEarlierRecompWork()
        refreshRecompReadiness()
    }

    private func checkEarlierRecompWork() {
        hasRecompBuildCache = RecompBuilder.hasBuildCache()
        hasEarlierRecompWork = RecompBuilder.hasEarlierWork()
    }

    private func startFreshRecomp(rebuild: Bool) {
        guard !isBuildingRecomp else { return }
        let path = windowsGameDir.trimmingCharacters(in: .whitespacesAndNewlines)
        // Deleting takes a while, so it shows as the first part of the build
        isBuildingRecomp = true
        isCancellingRecomp = false
        recompBuildJob = nil
        recompBuildError = nil
        recompBuildLog = ""
        recompBuildProgress = RecompBuildProgress(fraction: 0.0, stage: "Deleting earlier build files…")
        DispatchQueue.global(qos: .userInitiated).async {
            let result = Result {
                try RecompBuilder.deleteEarlierWork(source: path.isEmpty ? nil : URL(fileURLWithPath: path))
            }
            DispatchQueue.main.async {
                isBuildingRecomp = false
                checkEarlierRecompWork()
                refreshRecompReadiness()
                if case .failure(let error) = result {
                    recompBuildError = "Couldn't delete the earlier build files: \(error.localizedDescription)"
                } else if rebuild {
                    buildAppleSiliconRecomp()
                } else {
                    showToast("Earlier build files deleted.")
                }
            }
        }
    }

    /// Multiplayer applies the settings the launcher saved, so save them before starting it
    private func playMultiplayer(host: Bool = false) -> Bool {
        saveImmediate()
        guard let app = Multiplayer.findApp() else {
            showToast("The multiplayer files are missing. Install Brain Tumbler again to put them back.")
            return false
        }
        if host {
            do {
                try Hosting.save(hosting.setup)
            } catch {
                showToast("The hosting setup wasn't saved: \(error.localizedDescription)")
                return false
            }
        }
        Multiplayer.launch(app, gameApp: MacLauncherCore.resolveAppBundle(from: gameDir),
                           hostFile: host ? Hosting.fileURL : nil, password: hosting.password) { error in
            if let error {
                gameWatchTimer?.invalidate()
                gameState = nil
                showToast("Multiplayer didn't start: \(error.localizedDescription)")
            } else {
                showToast(host ? "Opening your room…" : "Opening the multiplayer menu…")
            }
        }
        return true
    }

    private func playCutLevel(_ name: String) {
        guard gameState == nil, !GameProcess.isRunning() else {
            showToast("Close Psychonauts first.")
            return
        }
        startFromHome(multiplayerMode: false) {
            multiplayer = false
            saveImmediate()
            return play(cutLevel: name)
        }
    }

    /// Starts single player, in a leftover level if there's one
    @discardableResult
    private func play(cutLevel: String = "") -> Bool {
        // The converted levels are in the original game, so it plays them
        if engineKind == .recomp && cutLevel.isEmpty {
            let trimmed = windowsGameDir.trimmingCharacters(in: .whitespacesAndNewlines)
            guard !trimmed.isEmpty else {
                showToast("Choose your Windows Steam/GOG Psychonauts folder first.")
                return false
            }
            do {
                let b: (Bool) -> String = { $0 ? "true" : "false" }
                let iniContent = [
                    "[DisplaySettings]",
                    "ScreenWidth=\(s.screen_width)",
                    "ScreenHeight=\(s.screen_height)",
                    "FullScreen=\(b(s.fullscreen))",
                    "VSync=\(b(s.vsync))",
                    "FSAA=\(b(s.fsaa))",
                    "FSFX=\(b(s.fsfx))",
                    "AdvancedShading=\(b(s.advanced_shading))",
                    "Shadows=\(b(s.shadows))",
                    String(format: "GammaCorrection=%.6f", s.gamma_correction),
                    "",
                ].joined(separator: "\n")

                // Sync controls & camera fixes into any existing Recomp save profiles
                _ = MacLauncherCore.applyProfileFixes(
                    controls: controls,
                    fixControllerSpin: fixes.fix_controller_spin,
                    gameDir: RecompBuilder.saveDirURL().path
                )

                var envOverrides = enhancedGraphics.envVars()
                envOverrides["SDL_GAMECONTROLLERCONFIG"] = MacLauncherCore.buildSDLGameControllerConfig(
                    swapABXY: controls.controller_swap_abxy
                )
                if !controls.auto_level_camera_pitch {
                    envOverrides["PSY_CAM_NO_AUTO_LEVEL"] = "1"
                }
                let tweaks = gameplay.tweakList(fixes: fixes)
                if !tweaks.isEmpty {
                    envOverrides["PSY_TWEAKS"] = tweaks
                }
                envOverrides["PSY_RECOMP_FULLSCREEN"] = s.fullscreen ? "1" : "0"
                envOverrides["PSY_RECOMP_VSYNC"] = s.vsync ? "1" : "0"
                envOverrides["PSY_RECOMP_GAMMA"] = String(format: "%.4f", s.gamma_correction)

                let pid = try RecompBuilder.launch(
                    windowsSource: URL(fileURLWithPath: trimmed),
                    displaySettingsINI: iniContent,
                    environmentOverrides: envOverrides,
                    extraArgs: MacLauncherCore.splitShellArgs(extraArgs)
                )
                showToast("Launching Apple Silicon Psychonauts…")
                let activateGame = {
                    if let running = NSRunningApplication(processIdentifier: pid) {
                        running.activate(options: [.activateIgnoringOtherApps])
                    }
                }
                activateGame()
                DispatchQueue.main.asyncAfter(deadline: .now() + 0.5, execute: activateGame)
                DispatchQueue.main.asyncAfter(deadline: .now() + 1.5, execute: activateGame)
                return true
            } catch {
                showToast(error.localizedDescription)
                return false
            }
        }
        do {
            let pid = try MacLauncherCore.launchGame(
                gameDir: gameDir,
                settings: s,
                fixes: fixes,
                controls: controls,
                enhancedGraphics: enhancedGraphics,
                gameplay: gameplay,
                extraArgs: extraArgs,
                cutLevel: cutLevel
            )
            showToast("Launching Psychonauts…")
            startProfileWatcher(pid: pid)
            let activateGame = {
                if let running = NSRunningApplication(processIdentifier: pid) {
                    running.activate(options: [.activateIgnoringOtherApps])
                }
            }
            activateGame()
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.5, execute: activateGame)
            DispatchQueue.main.asyncAfter(deadline: .now() + 1.5, execute: activateGame)
            return true
        } catch {
            showToast(error.localizedDescription)
            return false
        }
    }

    /// Updates the Multiplayer button's count on the front page, at most every 5 seconds
    private func refreshOnlinePlayers() {
        guard screen == .home, !isCheckingOnline, Date().timeIntervalSince(onlineChecked) >= 5 else { return }
        isCheckingOnline = true
        onlineChecked = Date()
        let known = onlineServer
        Task.detached {
            let server: String
            if let known { server = known } else { server = await OnlinePlayers.findServer() }
            let players = OnlinePlayers.count(server: server)
            await MainActor.run {
                // An address that doesn't answer is looked up again
                onlineServer = players == nil ? nil : server
                onlinePlayers = players
                isCheckingOnline = false
            }
        }
    }

    private func setTestVersions(_ on: Bool) {
        guard !isUpdating else { return }
        testVersions = on
        MacLauncherCore.testVersions = on
        availableUpdate = nil
        updateError = nil
        checkUpdates(manual: true)
    }

    private func checkUpdates(manual: Bool) {
        guard !isUpdating else { return }
        let tests = testVersions
        Task.detached {
            do {
                let info = try await MacLauncherCore.checkForUpdate(testVersions: tests)
                await MainActor.run {
                    // An answer from before Get Test Versions was switched, or before an update started, is out of date
                    guard !isUpdating, tests == testVersions else { return }
                    availableUpdate = info
                    updateError = nil
                    if info == nil && manual {
                        showToast("Brain Tumbler is up to date.")
                    }
                }
            } catch {
                if manual {
                    await MainActor.run {
                        guard !isUpdating, tests == testVersions else { return }
                        showToast("Update check failed: \(error.localizedDescription)")
                    }
                }
            }
        }
    }

    private func installUpdate(_ upd: ReleaseUpdate) {
        guard !isUpdating else { return }
        isUpdating = true
        updateError = nil
        showToast("Downloading & installing \(upd.tag)…")
        Task.detached {
            do {
                let msg = try await MacLauncherCore.installDMGUpdate(upd)
                await MainActor.run {
                    isUpdating = false
                    availableUpdate = nil
                    showToast(msg)
                    let targetApp = Bundle.main.bundlePath.hasSuffix(".app")
                        ? Bundle.main.bundlePath
                        : "/Applications/Brain Tumbler.app"
                    let relaunch = Process()
                    relaunch.executableURL = URL(fileURLWithPath: "/bin/sh")
                    relaunch.arguments = ["-c", "sleep 1 && open -n \"$1\"", "--", targetApp]
                    try? relaunch.run()
                    DispatchQueue.main.asyncAfter(deadline: .now() + 0.3) {
                        NSApp.terminate(nil)
                    }
                }
            } catch {
                await MainActor.run {
                    isUpdating = false
                    updateError = error.localizedDescription
                    showToast("Update failed: \(error.localizedDescription)")
                }
            }
        }
    }
}

@main
struct BrainTumblerApp: App {
    init() { Hosting.runCheck() }

    var body: some Scene {
        WindowGroup("Brain Tumbler") {
            ContentView().frame(minWidth: 840, minHeight: 600)
        }
        .defaultSize(width: 960, height: 760)
    }
}
