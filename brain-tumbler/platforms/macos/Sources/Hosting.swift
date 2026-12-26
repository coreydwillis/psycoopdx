import Foundation

/// The value of a rule: on or off, a number, or a name
enum HostingValue: Hashable {
    case on(Bool)
    case number(Double)
    case text(String)

    init?(_ json: Any?) {
        if let number = json as? NSNumber {
            // JSON's true and 1 are both an NSNumber
            self = CFGetTypeID(number) == CFBooleanGetTypeID() ? .on(number.boolValue) : .number(number.doubleValue)
        } else if let text = json as? String {
            self = .text(text)
        } else {
            return nil
        }
    }

    var json: Any {
        switch self {
        case .on(let on): return on
        case .number(let number): return number == number.rounded() ? Int(number) as Any : number as Any
        case .text(let text): return text
        }
    }

    var isOn: Bool { self == .on(true) }

    var label: String {
        switch self {
        case .on(let on): return on ? "On" : "Off"
        case .number(let number): return String(format: "%g", number)
        case .text(let text): return text
        }
    }
}

struct HostingChoice: Identifiable {
    let id: String
    let name: String
    let help: String
}

struct HostingRuleChoice {
    let value: HostingValue
    let label: String
}

struct HostingRule: Identifiable {
    let id: String
    let label: String
    let group: String
    let help: String
    let type: String
    let normal: HostingValue
    let normalInFreeRoam: HostingValue
    let min: Double
    let max: Double
    let whole: Bool
    let choices: [HostingRuleChoice]
    let modes: [String]? // nil for all of them

    init?(_ json: [String: Any]) {
        guard let key = json["key"] as? String, let label = json["label"] as? String, let group = json["group"] as? String,
              let type = json["type"] as? String, let normal = HostingValue(json["normal"]) else { return nil }
        id = key
        self.label = label
        self.group = group
        self.type = type
        self.normal = normal
        help = json["help"] as? String ?? ""
        normalInFreeRoam = HostingValue(json["normal_in_freeroam"]) ?? normal
        min = (json["min"] as? NSNumber)?.doubleValue ?? 0
        max = (json["max"] as? NSNumber)?.doubleValue ?? 0
        whole = (json["whole"] as? NSNumber)?.boolValue ?? false
        choices = (json["choices"] as? [[Any]] ?? []).compactMap { pair in
            guard pair.count == 2, let value = HostingValue(pair[0]), let label = pair[1] as? String else { return nil }
            return HostingRuleChoice(value: value, label: label)
        }
        modes = json["modes"] as? [String]
    }

    func normal(in mode: String) -> HostingValue { mode == "freeroam" ? normalInFreeRoam : normal }
    func applies(to mode: String) -> Bool { modes?.contains(mode) ?? true }

    func allows(_ value: HostingValue) -> Bool {
        switch (type, value) {
        case ("switch", .on): return true
        case ("text", .text): return choices.contains { $0.value == value }
        case ("number", .number(let number)): return number >= min && number <= max && (!whole || number == number.rounded())
        default: return false
        }
    }
}

struct HostingSetup: Equatable {
    var mode = "freeroam"
    var startLevel = "CAMA"
    var storyCutscenes = true
    var roomName = ""
    var who = "anyone"
    var roomCode = ""
    var invitesIncludePassword = false
    var port = 27777
    var rules = Hosting.normalRules(in: "freeroam")

    /// The story starts at camp unless all areas are unlocked, and Boss Rush picks its own
    var picksWorld: Bool { mode == "coop" ? rules["free_roam_override"] == .on(true) : mode != "boss_rush" }

    /// Rules nobody touched move to what's normal in the new mode
    mutating func setMode(_ new: String) {
        for rule in Hosting.rules where rules[rule.id] == rule.normal(in: mode) {
            rules[rule.id] = rule.normal(in: new)
        }
        mode = new
    }
}

struct HostingError: LocalizedError {
    let errorDescription: String?
    init(_ text: String) { errorDescription = text }
}

struct HostingImport {
    var setup: HostingSetup
    var password: String? // nil when the file has none
    var skipped: [String] = [] // settings that aren't real ones, or can't have that value
}

/// Every setting for hosting a multiplayer game. The game's Host menu keeps the last one in hosting.json, and
/// the Hosting tab reads and writes the same file. Exported ones use the same format (docs/hosting-setups.md).
/// The Linux launcher's core/hosting.py does the same.
enum Hosting {
    static let format = "brain-tumbler-hosting"
    static let version = 1
    static let maxFile = 64 * 1024

    /// Made from the game's own rules, so the launcher has no list of its own
    private static let options: [String: Any] = {
        guard let url = Bundle.main.url(forResource: "hosting-options", withExtension: "json"),
              let data = try? Data(contentsOf: url) else { return [:] }
        return (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] ?? [:]
    }()
    static let modes = choices("modes")
    static let worlds = choices("worlds")
    static let rules = (options["rules"] as? [[String: Any]] ?? []).compactMap(HostingRule.init)
    /// In the order the rules come in
    static let groups = rules.reduce(into: [String]()) { if !$0.contains($1.group) { $0.append($1.group) } }
    static let whoCanJoin = [
        HostingChoice(id: "anyone", name: "Anyone Online", help: "Your room is in the public list."),
        HostingChoice(id: "friends", name: "Friends I Invite",
                      help: "Online, but not in the public list. Friends join with your invite or room code."),
        HostingChoice(id: "network", name: "My Network Only", help: "People on the same network find it in Join a Game, Local."),
    ]

    private static func choices(_ key: String) -> [HostingChoice] {
        (options[key] as? [[String: Any]] ?? []).compactMap { item in
            guard let id = item["id"] as? String, let name = item["name"] as? String else { return nil }
            return HostingChoice(id: id, name: name, help: item["help"] as? String ?? "")
        }
    }

    static func normalRules(in mode: String) -> [String: HostingValue] {
        Dictionary(rules.map { ($0.id, $0.normal(in: mode)) }, uniquingKeysWith: { first, _ in first })
    }

    /// The setup the game and the launcher share (src/core/menu_settings.h)
    static var fileURL: URL {
        FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Application Support/BrainTumblerMultiplayer/hosting.json")
    }

    static func validRoomCode(_ text: String) -> Bool {
        text.isEmpty || (4...32).contains(text.utf8.count) && text.unicodeScalars.allSatisfy {
            ("a"..."z").contains($0) || ("A"..."Z").contains($0) || ("0"..."9").contains($0) || $0 == "-" || $0 == "_"
        }
    }

    /// The game keeps names in an ini file
    static func validRoomName(_ text: String) -> Bool {
        validText(text, limit: 48) && !text.contains { "=#;[]".contains($0) }
    }

    static func validText(_ text: String, limit: Int) -> Bool {
        text.utf8.count <= limit && !text.unicodeScalars.contains { $0.properties.generalCategory == .control }
    }

    private static func validMode(_ text: String) -> Bool {
        if text.hasPrefix("mod_") { // from a Lua mod, which only the game knows about
            return text.utf8.count <= 48 && text.unicodeScalars.allSatisfy {
                ("a"..."z").contains($0) || ("0"..."9").contains($0) || $0 == "-" || $0 == "_"
            }
        }
        return modes.contains { $0.id == text }
    }

    /// A rule the file doesn't have is normal, and anything else it doesn't have stays as in `current`.
    /// Throws when none of it can be used.
    static func parse(_ data: Data, current: HostingSetup) throws -> HostingImport {
        guard data.count <= maxFile else { throw HostingError("The file is too big to be a hosting setup.") }
        guard let json = try? JSONSerialization.jsonObject(with: data) else { throw HostingError("The file isn't JSON.") }
        guard let fields = json as? [String: Any], fields["format"] as? String == format else {
            throw HostingError("The file isn't a hosting setup.")
        }
        guard case .number(let made)? = HostingValue(fields["version"]), made >= 1 else {
            throw HostingError("The hosting setup has no version.")
        }
        guard made <= Double(version) else {
            throw HostingError("The hosting setup is from a newer version. Update Brain Tumbler to use it.")
        }

        var out = HostingImport(setup: current, password: nil)
        var given: [String: Any] = [:]
        for (key, value) in fields {
            var ok = false
            switch (key, HostingValue(value)) {
            case ("format", _), ("version", _):
                ok = true
            case ("game_mode", .text(let text)?) where validMode(text):
                out.setup.mode = text
                ok = true
            case ("start_level", .text(let text)?) where worlds.contains(where: { $0.id == text }):
                out.setup.startLevel = text
                ok = true
            case ("story_cutscenes", .on(let on)?):
                out.setup.storyCutscenes = on
                ok = true
            case ("room_name", .text(let text)?) where validRoomName(text):
                out.setup.roomName = text
                ok = true
            case ("who_can_join", .text(let text)?) where whoCanJoin.contains(where: { $0.id == text }):
                out.setup.who = text
                ok = true
            case ("room_code", .text(let text)?) where validRoomCode(text):
                out.setup.roomCode = text
                ok = true
            case ("password", .text(let text)?) where validText(text, limit: 64):
                out.password = text
                ok = true
            case ("invites_include_password", .on(let on)?):
                out.setup.invitesIncludePassword = on
                ok = true
            case ("port", .number(let port)?) where port >= 1024 && port <= 65535 && port == port.rounded():
                out.setup.port = Int(port)
                ok = true
            case ("rules", nil):
                if let rules = value as? [String: Any] {
                    given = rules
                    ok = true
                }
            default:
                break
            }
            if !ok { out.skipped.append(key) }
        }
        out.setup.rules = normalRules(in: out.setup.mode)
        for (key, value) in given {
            if let rule = rules.first(where: { $0.id == key }), let value = HostingValue(value), rule.allows(value) {
                out.setup.rules[key] = value
            } else {
                out.skipped.append(key)
            }
        }
        out.skipped = out.skipped.sorted().map { key in
            String(String.UnicodeScalarView(key.unicodeScalars.filter { $0.properties.generalCategory != .control }).prefix(48))
        }
        return out
    }

    static func read(_ url: URL, current: HostingSetup) throws -> HostingImport {
        let file = try FileHandle(forReadingFrom: url)
        defer { try? file.close() }
        return try parse(try file.read(upToCount: maxFile + 1) ?? Data(), current: current)
    }

    private static func fields(_ setup: HostingSetup, withRoomCode: Bool = true) -> [String: Any] {
        var fields: [String: Any] = [
            "format": format, "version": version, "game_mode": setup.mode, "start_level": setup.startLevel,
            "story_cutscenes": setup.storyCutscenes, "room_name": setup.roomName, "who_can_join": setup.who,
            "invites_include_password": setup.invitesIncludePassword, "port": setup.port,
            "rules": setup.rules.mapValues(\.json),
        ]
        if withRoomCode { fields["room_code"] = setup.roomCode }
        return fields
    }

    /// Saves a file the player chose. It has the password only when they asked for that.
    static func export(_ setup: HostingSetup, to url: URL, password: String, withRoomCode: Bool) throws {
        var fields = Self.fields(setup, withRoomCode: withRoomCode)
        if !password.isEmpty { fields["password"] = password }
        try write(fields, to: url)
    }

    private static func write(_ fields: [String: Any], to url: URL) throws {
        let data = try JSONSerialization.data(withJSONObject: fields, options: [.prettyPrinted, .sortedKeys, .withoutEscapingSlashes])
        try data.write(to: url, options: .atomic)
    }

    /// The setup used last, in the game or here
    static func load() -> HostingSetup {
        (try? read(fileURL, current: HostingSetup()))?.setup ?? HostingSetup()
    }

    /// Never with the password, which isn't kept anywhere
    static func save(_ setup: HostingSetup) throws {
        try FileManager.default.createDirectory(at: fileURL.deletingLastPathComponent(), withIntermediateDirectories: true)
        try write(fields(setup), to: fileURL)
    }

    /// `--check-hosting FILE` prints what a file has wrong and quits. The checks on GitHub use it.
    static func runCheck() {
        let args = CommandLine.arguments
        guard let i = args.firstIndex(of: "--check-hosting"), i + 1 < args.count else { return }
        do {
            let given = try read(URL(fileURLWithPath: args[i + 1]), current: HostingSetup())
            let copy = FileManager.default.temporaryDirectory.appendingPathComponent("hosting-check-\(UUID().uuidString).json")
            defer { try? FileManager.default.removeItem(at: copy) }
            try write(fields(given.setup), to: copy)
            let back = try read(copy, current: HostingSetup())
            guard back.setup == given.setup, back.skipped.isEmpty, back.password == nil, !rules.isEmpty else {
                print("The setup changed when it was saved")
                exit(1)
            }
            if let password = given.password {
                // Saving must leave it out, and an export that was asked for it must have it
                let saved = try Data(contentsOf: copy)
                try export(given.setup, to: copy, password: password, withRoomCode: true)
                let exported = try Data(contentsOf: copy)
                guard saved.range(of: Data(password.utf8)) == nil, exported.range(of: Data(password.utf8)) != nil else {
                    print("The password was saved")
                    exit(1)
                }
                print("password left out")
            }
            print(given.skipped.joined(separator: " "))
            exit(0)
        } catch {
            print(error.localizedDescription)
            exit(1)
        }
    }
}
