import Foundation
import Darwin

public struct CharacterOption: Identifiable, Hashable, Sendable {
    public let id: String
    public let displayName: String

    public init(id: String, displayName: String) {
        self.id = id
        self.displayName = displayName
    }
}

public struct GameModeOption: Identifiable, Hashable, Sendable {
    public let id: String
    public let displayName: String
    public let badge: String
    public let summary: String

    public init(id: String, displayName: String, badge: String = "", summary: String = "") {
        self.id = id
        self.displayName = displayName
        self.badge = badge.isEmpty ? displayName.uppercased() : badge
        self.summary = summary
    }
}

public struct LanLobby: Identifiable, Hashable, Sendable {
    public var id: String { "\(hostIP):\(gamePort)" }
    public let hostIP: String
    public let gamePort: UInt16
    public let playerCount: Int
    public let maxPlayers: Int
    public let gamemode: String
    public let hostLevel: String
    public let hostName: String
    public let lastSeen: Date
    public let hasPassword: Bool
    public let serverName: String
    public let version: Int
    public var joinable: Bool { version == NetworkUtils.protocolVersion }

    public static func == (lhs: LanLobby, rhs: LanLobby) -> Bool {
        lhs.hostIP == rhs.hostIP && lhs.gamePort == rhs.gamePort &&
        lhs.playerCount == rhs.playerCount && lhs.maxPlayers == rhs.maxPlayers &&
        lhs.gamemode == rhs.gamemode && lhs.hostLevel == rhs.hostLevel &&
        lhs.hostName == rhs.hostName && lhs.hasPassword == rhs.hasPassword &&
        lhs.serverName == rhs.serverName && lhs.version == rhs.version
    }

    public func hash(into hasher: inout Hasher) {
        hasher.combine(hostIP)
        hasher.combine(gamePort)
        hasher.combine(playerCount)
        hasher.combine(maxPlayers)
        hasher.combine(gamemode)
        hasher.combine(hostLevel)
        hasher.combine(hostName)
        hasher.combine(hasPassword)
        hasher.combine(serverName)
    }

    public init(hostIP: String, gamePort: UInt16, playerCount: Int, maxPlayers: Int,
                gamemode: String, hostLevel: String, hostName: String, lastSeen: Date = Date(),
                hasPassword: Bool = false, serverName: String = "", version: Int = NetworkUtils.protocolVersion) {
        self.version = version
        self.hostIP = hostIP
        self.gamePort = gamePort
        self.playerCount = playerCount
        self.maxPlayers = maxPlayers
        self.gamemode = gamemode
        self.hostLevel = hostLevel
        self.hostName = hostName
        self.lastSeen = lastSeen
        self.hasPassword = hasPassword
        self.serverName = serverName.isEmpty ? "\(hostName)'s Lobby" : serverName
    }
}

public struct StartLevelOption: Identifiable, Hashable, Sendable {
    public let id: String
    public let displayName: String

    public init(id: String, displayName: String) {
        self.id = id
        self.displayName = displayName
    }
}

public struct LevelCategory: Identifiable, Hashable, Sendable {
    public let id: String
    public let name: String
    public let levels: [StartLevelOption]

    public init(id: String, name: String, levels: [StartLevelOption]) {
        self.id = id
        self.name = name
        self.levels = levels
    }
}

public struct RelayLobby: Identifiable, Hashable, Sendable {
    public var id: String { roomCode }
    public let roomCode: String
    public let hostIP: String
    public let gamePort: UInt16
    public let playerCount: Int
    public let maxPlayers: Int
    public let gamemode: String
    public let hostLevel: String
    public let hostName: String
    public let hasPassword: Bool
    public let serverName: String
    public let version: Int
    public var joinable: Bool { version == NetworkUtils.protocolVersion }

    public init(roomCode: String, hostIP: String, gamePort: UInt16, playerCount: Int, maxPlayers: Int,
                gamemode: String, hostLevel: String, hostName: String,
                hasPassword: Bool = false, serverName: String = "", version: Int = NetworkUtils.protocolVersion) {
        self.version = version
        self.roomCode = roomCode
        self.hostIP = hostIP
        self.gamePort = gamePort
        self.playerCount = playerCount
        self.maxPlayers = maxPlayers
        self.gamemode = gamemode
        self.hostLevel = hostLevel
        self.hostName = hostName
        self.hasPassword = hasPassword
        self.serverName = serverName.isEmpty ? "\(hostName)'s Lobby" : serverName
    }
}

public struct CoopLaunchConfig: Sendable {
    public var mode: String
    public var hostIP: String
    public var port: UInt16
    public var playerName: String
    public var character: String
    public var gamemode: String
    public var skipIntro: Bool
    public var keepCutscenes: Bool
    public var startLevel: String
    public var relayHost: String
    public var relayPort: UInt16
    public var roomCode: String
    /// From an invite's #FINGERPRINT. With it, the game joins only the host the invite came from.
    public var hostFingerprint = ""
    /// Menu mode only: an invite or braintumbler:// link the game joins once its menu loads
    public var joinInvite = ""
    /// server.ini for a dedicated server, which the game reads over everything else
    public var serverFile = ""
    /// A hosting setup the game starts hosting with. Empty for none
    public var hostFile = ""
    public var serverName: String
    public var lobbyPassword: String
    public var relayOnly = false
    public var publicListing: Bool
    public var playOnline = false // menu mode: Host starts online
    public var unlockAllPowers: Bool
    public var unlockAllItems: Bool
    public var hubWarpPortal: Bool
    public var showStoryIntro: Bool
    public var freeRoamOverride: Bool
    public var coopSaveSlot: String
    public var hideTimeSec: Int
    public var roundTimeSec: Int
    public var caughtJoinSeekers: Bool
    public var initialSeekers: Int
    public var seekerStartMap: String
    public var scoreGoal: Int
    public var playerCollision: Bool
    public var friendlyFire: Bool
    public var enemyDamagePct: Int
    public var enemyHealthPct: Int
    public var enemySpeedPct: Int
    public var gravityPct: Int
    public var playerSpeedPct: Int
    public var playerScalePct: Int
    public var oneHitKo: Bool
    public var regenerateHealth = false
    public var unlimitedLives = false
    public var unlimitedAmmo = false
    public var fixKnownBugs = true
    public var enemiesAttack: Bool
    public var attackPassiveAnimals: Bool
    public var peacefulAggressiveAnimals: Bool
    public var coopRevive: Bool
    public var sharedHealing: Bool
    public var showRadar: Bool
    public var compactHud: Bool
    public var dedicatedHost: Bool
    public var dedicatedServer: Bool

    public init(mode: String = "host", hostIP: String = "127.0.0.1", port: UInt16 = 27777,
                playerName: String = "Raz", character: String = "raz", gamemode: String = "freeroam",
                skipIntro: Bool = true, keepCutscenes: Bool = true, startLevel: String = "CAMA",
                relayHost: String = "", relayPort: UInt16 = 27779, roomCode: String = "",
                serverName: String = "", lobbyPassword: String = "", publicListing: Bool = true,
                unlockAllPowers: Bool = false, unlockAllItems: Bool = false, hubWarpPortal: Bool = true,
                showStoryIntro: Bool = true, freeRoamOverride: Bool = false, coopSaveSlot: String = "",
                hideTimeSec: Int = 20, roundTimeSec: Int = 180, caughtJoinSeekers: Bool = true,
                initialSeekers: Int = 1, seekerStartMap: String = "CAMA",
                scoreGoal: Int = 200, playerCollision: Bool = false, friendlyFire: Bool = false,
                enemyDamagePct: Int = 100, enemyHealthPct: Int = 100, enemySpeedPct: Int = 100,
                gravityPct: Int = 100, playerSpeedPct: Int = 100,
                playerScalePct: Int = 100, oneHitKo: Bool = false, enemiesAttack: Bool = true,
                attackPassiveAnimals: Bool = true, peacefulAggressiveAnimals: Bool = false,
                coopRevive: Bool = true, sharedHealing: Bool = true,
                showRadar: Bool = true, compactHud: Bool = false, dedicatedHost: Bool = false,
                dedicatedServer: Bool = false) {
        self.mode = mode
        self.hostIP = hostIP
        self.port = port
        self.playerName = playerName
        self.character = character
        self.gamemode = gamemode
        self.skipIntro = skipIntro
        self.keepCutscenes = keepCutscenes
        self.startLevel = startLevel
        self.relayHost = relayHost
        self.relayPort = relayPort
        self.roomCode = roomCode
        self.serverName = serverName
        self.lobbyPassword = lobbyPassword
        self.publicListing = publicListing
        self.unlockAllPowers = unlockAllPowers
        self.unlockAllItems = unlockAllItems
        self.hubWarpPortal = hubWarpPortal
        self.showStoryIntro = showStoryIntro
        self.freeRoamOverride = freeRoamOverride
        self.coopSaveSlot = coopSaveSlot
        self.hideTimeSec = hideTimeSec
        self.roundTimeSec = roundTimeSec
        self.caughtJoinSeekers = caughtJoinSeekers
        self.initialSeekers = initialSeekers
        self.seekerStartMap = seekerStartMap
        self.scoreGoal = scoreGoal
        self.playerCollision = playerCollision
        self.friendlyFire = friendlyFire
        self.enemyDamagePct = enemyDamagePct
        self.enemyHealthPct = enemyHealthPct
        self.enemySpeedPct = enemySpeedPct
        self.gravityPct = gravityPct
        self.playerSpeedPct = playerSpeedPct
        self.playerScalePct = playerScalePct
        self.oneHitKo = oneHitKo
        self.enemiesAttack = enemiesAttack
        self.attackPassiveAnimals = attackPassiveAnimals
        self.peacefulAggressiveAnimals = peacefulAggressiveAnimals
        self.coopRevive = coopRevive
        self.sharedHealing = sharedHealing
        self.showRadar = showRadar
        self.compactHud = compactHud
        self.dedicatedHost = dedicatedHost || dedicatedServer
        self.dedicatedServer = dedicatedServer
    }
}

public enum MultiplayerCatalog {
    public static let characters: [CharacterOption] = [
        .init(id: "raz", displayName: "Razputin Aquato"),
        .init(id: "lili", displayName: "Lili Zanotto"),
        .init(id: "dogen", displayName: "Dogen Boole"),
        .init(id: "sasha", displayName: "Sasha Nein"),
        .init(id: "milla", displayName: "Milla Vodello"),
        .init(id: "ford", displayName: "Ford Cruller"),
        .init(id: "oleander", displayName: "Coach Oleander"),
        .init(id: "boyd", displayName: "Boyd Cooper"),
        .init(id: "straitjacket", displayName: "Straitjacket Raz"),
        .init(id: "bobby", displayName: "Bobby Zilch"),
        .init(id: "censor", displayName: "Censor"),
        .init(id: "sheegor", displayName: "Sheegor (Turtle Lady)"),
        .init(id: "loboto", displayName: "Dr. Loboto"),
        .init(id: "gman", displayName: "G-Man"),
        .init(id: "gloria", displayName: "Gloria Von Gouton"),
        .init(id: "fred", displayName: "Fred Bonaparte"),
        .init(id: "chloe", displayName: "Chloe Barge"),
        .init(id: "benny", displayName: "Benny Fideleo"),
        .init(id: "maloof", displayName: "Maloof Canola"),
        .init(id: "mikhail", displayName: "Mikhail Bulgakov"),
        .init(id: "phoebe", displayName: "Phoebe Love"),
        .init(id: "quentin", displayName: "Quentin Hedgemouse"),
        .init(id: "vernon", displayName: "Vernon Tripe"),
        .init(id: "matador", displayName: "El Odio (Matador)"),
        .init(id: "napoleon", displayName: "Napoleon Bonaparte"),
        .init(id: "bvraz", displayName: "Velvetopia Raz"),
        .init(id: "ninjaford", displayName: "Ninja Ford"),
        .init(id: "chefford", displayName: "Chef Ford"),
        .init(id: "kidcoach", displayName: "Young Oleander"),
        .init(id: "cobra", displayName: "El Cobra (Luchador)"),
        .init(id: "butcher", displayName: "The Butcher"),
        .init(id: "fredtshirt", displayName: "Casual Fred"),
        .init(id: "crystal", displayName: "Crystal Flowers"),
        .init(id: "elton", displayName: "Elton Fir"),
        .init(id: "nils", displayName: "Nils Lutefisk"),
        .init(id: "jt", displayName: "J.T. Hoofburger"),
        .init(id: "kitty", displayName: "Kitty Bubai"),
        .init(id: "franke", displayName: "Franke Athens"),
        .init(id: "clem", displayName: "Clem Foote"),
        .init(id: "scoutford", displayName: "Scoutmaster Ford"),
        .init(id: "skipperford", displayName: "Admiral Ford"),
        .init(id: "tiger", displayName: "El Tiger (Luchador)"),
        .init(id: "dragon", displayName: "El Dragon (Luchador)"),
        .init(id: "eagle", displayName: "El Eagle (Luchador)"),
        .init(id: "edgar", displayName: "Edgar Teglee"),
        .init(id: "crispin", displayName: "Crispin Whytehead"),
        .init(id: "becky", displayName: "Becky (Stagehand)"),
        .init(id: "jasper", displayName: "Jasper Rolls (Critic)"),
        .init(id: "phantom", displayName: "The Phantom"),
        .init(id: "denmother", displayName: "Den Mother"),
        .init(id: "squirt", displayName: "Rainbow Squirt"),
        .init(id: "kochamara", displayName: "Kochamara (Ultra Coach)"),
        .init(id: "knifethrower", displayName: "Knife Thrower"),
        .init(id: "augustus", displayName: "Augustus Aquato"),
        .init(id: "demonbunny", displayName: "Meat Circus Bunny"),
        .init(id: "burlycensor", displayName: "Burly Censor"),
        .init(id: "bulldog", displayName: "Bulldog Painter"),
        .init(id: "knight", displayName: "Hearty Knight"),
        .init(id: "milka", displayName: "Milka Phage"),
        .init(id: "chops", displayName: "James Chops"),
        .init(id: "elka", displayName: "Elka Doom"),
        .init(id: "bear", displayName: "Camp Bear"),
        .init(id: "cougar", displayName: "Camp Cougar"),
        .init(id: "elodio", displayName: "El Odio"),
        .init(id: "linda", displayName: "Linda"),
        .init(id: "megacensor", displayName: "Mega Censor"),
        .init(id: "squirrel", displayName: "Camp Squirrel"),
        .init(id: "salamander", displayName: "Camp Salamander"),
        .init(id: "collie", displayName: "Collie Painter"),
        .init(id: "dalmatian", displayName: "Dalmatian Painter"),
        .init(id: "stbernard", displayName: "St. Bernard Painter"),
        .init(id: "lampita", displayName: "Lampita Pasionado"),
        .init(id: "bigcensor", displayName: "Big Censor"),
        .init(id: "bombcensor", displayName: "Bomb Censor"),
        .init(id: "pokeylope", displayName: "Mr. Pokeylope"),
        .init(id: "milkman", displayName: "The Milkman"),
        .init(id: "pigtaildancer", displayName: "Pigtail Dancer"),
        .init(id: "afrodancer", displayName: "Afro Dancer"),
        .init(id: "conedancer", displayName: "Cone Hat Dancer"),
        .init(id: "tophatdancer", displayName: "Top Hat Dancer"),
        .init(id: "zealot", displayName: "Lungfish Zealot"),
        .init(id: "lungfishofficer", displayName: "Lungfish Officer"),
        .init(id: "lungfishlady", displayName: "Lungfish Lady"),
        .init(id: "lungfishgent", displayName: "Lungfish Gentleman"),
        .init(id: "hellhound", displayName: "Hellhound"),
        .init(id: "thistle", displayName: "Thistle"),
        .init(id: "flower", displayName: "Happy Flower"),
        .init(id: "puppy", displayName: "Happy Puppy"),
        .init(id: "harpy", displayName: "Harpy"),
        .init(id: "birdie", displayName: "Happy Bird"),
        .init(id: "snails", displayName: "Bucket of Snails"),
        .init(id: "carpenter", displayName: "Waterloo Carpenter"),
        .init(id: "militia", displayName: "Peasant Militia"),
        .init(id: "soldier", displayName: "Waterloo Soldier"),
        .init(id: "cannon", displayName: "Walking Cannon"),
        .init(id: "nightmare", displayName: "Nightmare"),
        .init(id: "rat", displayName: "Asylum Rat"),
        .init(id: "rabbit", displayName: "Circus Rabbit"),
        .init(id: "seagull", displayName: "Seagull"),
        .init(id: "crow", displayName: "Asylum Crow"),
    ]

    public static let gamemodes: [GameModeOption] = [
        .init(
            id: "freeroam",
            displayName: "Free-Roam Hangout (Open Sandbox)",
            badge: "FREE-ROAM",
            summary: "Chill open sandbox with all 8 PSI powers, key items, Collective Unconscious doors, and 48 maps unlocked! Drop portals (/townportal), emote (B), or take photos (/photo)."
        ),
        .init(
            id: "coop",
            displayName: "Co-op Campaign (Shared World & Progression)",
            badge: "CO-OP CAMPAIGN",
            summary: "Explore Whispering Rock or split across Mental Worlds with shared PSI powers, collectibles, breakables, Option+4 Psychic Rally (+2 health), and team Discovery Feed."
        ),
        .init(
            id: "hide_and_seek",
            displayName: "Hide & Seek (Seeker Freeze, Tags & Scores)",
            badge: "HIDE & SEEK",
            summary: "Seekers freeze while Hiders scatter. Opposing teams stay hidden on Psychic Radar. +100 pts per tag, +250 pts for surviving Hiders. Seekers can look like Censors."
        ),
        .init(
            id: "figment_hunt",
            displayName: "Figment Hunt (Collectible Point Race)",
            badge: "FIGMENT HUNT",
            summary: "Collectible point race: Figments +10, First Find +15 bonus, PSI Cards / Vaults / Baggage +25."
        ),
        .init(
            id: "king_of_the_mind",
            displayName: "King of the Mind (Hold Rotating Psychic Beacon)",
            badge: "KING OF THE MIND",
            summary: "Hold the golden beacon on your own (+10 pts/s), and hit rivals to shove them out. Nobody scores while it's shared, and it moves every 30s."
        ),
        .init(
            id: "mental_race",
            displayName: "Mental Race (5-Checkpoint Circuit Race)",
            badge: "MENTAL RACE",
            summary: "Follow your personal cyan 3D & radar beacons through a 5-checkpoint circuit (+25 pts each, +100 pt finish bonus)."
        ),
        .init(
            id: "boss_rush",
            displayName: "Boss Rush (7-Boss Co-op Speedrun Gauntlet)",
            badge: "BOSS RUSH",
            summary: "Fight all 7 Psychonauts bosses back-to-back with your team (Linda, Brain Tank, Kochamara, Den Mother, Jasper Rolls, El Odio, The Butcher). All PSI Powers, Revive & Shared Healing ON!"
        ),
        .init(
            id: "keep_away",
            displayName: "Psychic Crown (Everyone Chases the Crown)",
            badge: "PSYCHIC CROWN",
            summary: "Hold the golden crown (+5 pts/s). Touch the holder or knock them out to take it, for 25 pts and more the longer they've had it. First to the target score wins!"
        ),
        .init(
            id: "floor_is_lava",
            displayName: "Floor Is Lava (Rising Psychic Lava Survival)",
            badge: "FLOOR IS LAVA",
            summary: "Climb to high ground before each Psychic Lava wave erupts! Survive each wave (+30 pts) as the lava rises higher; last Psychonaut standing wins (+150 pts)!"
        ),
        .init(
            id: "freeze_tag",
            displayName: "Psychic Freeze Tag (Team Stasis & Thaw)",
            badge: "FREEZE TAG",
            summary: "Taggers freeze Runners in psychic stasis (+25 pts)! Unfrozen teammates touch frozen allies to thaw them (+25 pts & 2.5s shield)!"
        ),
        .init(
            id: "hot_potato",
            displayName: "Psychic Hot Potato (Ticking Bomb Survival)",
            badge: "HOT POTATO",
            summary: "Pass the ticking Psychic Bomb before its shrinking fuse detonates (+20 pts/pass)! Detonation eliminates the holder; last standing wins (+150 pts)!"
        ),
        .init(
            id: "battle_royale",
            displayName: "Psychic Battle Royale (Sky-Drop Survival)",
            badge: "BATTLE ROYALE",
            summary: "Float slowly down from the sky into the map (steer with WASD), stay inside the shrinking golden Safe Zone beacon, and battle to be Last Mind Standing (+150 pts)! Red and blue teams, or a set number of hits, are options."
        ),
        .init(
            id: "capture_brain",
            displayName: "Capture the Brain (Red Against Blue)",
            badge: "CAPTURE THE BRAIN",
            summary: "Red against blue. Carry the other team's brain from their jar to yours, and touch a thief to get your own back. The first team to 3 wins."
        ),
        .init(
            id: "scavenger_hunt",
            displayName: "Scavenger Hunt (Race Around Camp)",
            badge: "SCAVENGER HUNT",
            summary: "Everyone gets the same list of 16 items across eight maps around camp and Asylum Grounds. Finding one doesn't take it from anyone else, and the first with all of them wins."
        ),
    ]

    public static let timedModes: Set<String> = [
        "hide_and_seek", "figment_hunt", "king_of_the_mind",
        "mental_race", "keep_away", "floor_is_lava", "freeze_tag",
        "battle_royale", "capture_brain",
    ]
    public static let sharedScoreModes: Set<String> = ["figment_hunt", "king_of_the_mind", "keep_away"]

    // The game clamps these modes' round length and score goal to its own limits.
    static func roundLimits(_ mode: String) -> (Int, Int) {
        switch mode {
        case "battle_royale": return (60, 360)
        case "capture_brain": return (60, 600)
        default: return (30, 600)
        }
    }

    static func scoreLimits(_ mode: String) -> (Int, Int) {
        switch mode {
        case "figment_hunt": return (50, 1000)
        default: return (50, 500)
        }
    }

    public static func modeRulesPreview(_ mode: String, round: Int, score: Int, hiding: Int) -> String {
        var details: [String] = []
        if mode == "hide_and_seek" { details.append("\(min(120, max(5, hiding)))s to hide") }
        if timedModes.contains(mode) {
            let (low, high) = roundLimits(mode)
            let seconds = min(high, max(low, round))
            details.append(mode == "battle_royale" ? "\(seconds)s after the sky-drop" : "\(seconds)s round")
        }
        if sharedScoreModes.contains(mode) {
            let (low, high) = scoreLimits(mode)
            details.append("\(min(high, max(low, score))) pts to win")
        }
        if mode == "hot_potato" { details.append("Starts with a 15s fuse") }
        return details.joined(separator: " · ")
    }

    public static let levelCategories: [LevelCategory] = [
        .init(id: "camp_day", name: "Campgrounds (Day)", levels: [
            .init(id: "CAMA", displayName: "Main Grounds (CAMA)"),
            .init(id: "CAGP", displayName: "GPC & Wilderness (CAGP)"),
            .init(id: "CAKC", displayName: "Kids' Cabins (CAKC)"),
            .init(id: "CABH", displayName: "Boathouse & Beach (CABH)"),
            .init(id: "CARE", displayName: "Reception Area (CARE)"),
            .init(id: "CALI", displayName: "Main Lodge (CALI)"),
            .init(id: "CABU", displayName: "Bunkhouse (CABU)"),
            .init(id: "CAJA", displayName: "Ford's Sanctuary (CAJA)"),
            .init(id: "CASA", displayName: "Sasha's Lab (CASA)"),
            .init(id: "LLLL", displayName: "Lair of the Lungfish (LLLL)"),
        ]),
        .init(id: "camp_night", name: "Campgrounds (Night)", levels: [
            .init(id: "CAMA_NIGHT", displayName: "Main Grounds - Night (CAMA_NIGHT)"),
            .init(id: "CAGP_NIGHT", displayName: "GPC & Wilderness - Night (CAGP_NIGHT)"),
            .init(id: "CAKC_NIGHT", displayName: "Kids' Cabins - Night (CAKC_NIGHT)"),
            .init(id: "CABH_NIGHT", displayName: "Boathouse & Beach - Night (CABH_NIGHT)"),
            .init(id: "CARE_NIGHT", displayName: "Reception Area - Night (CARE_NIGHT)"),
            .init(id: "CALI_NIGHT", displayName: "Main Lodge - Night (CALI_NIGHT)"),
        ]),
        .init(id: "asylum", name: "Thorney Towers Asylum", levels: [
            .init(id: "ASGR", displayName: "Asylum Grounds (ASGR)"),
            .init(id: "ASCO", displayName: "Asylum Lower Floors (ASCO)"),
            .init(id: "ASUP", displayName: "Asylum Upper Floors (ASUP)"),
            .init(id: "ASLB", displayName: "Dr. Loboto's Lab (ASLB)"),
            .init(id: "ASRU", displayName: "Asylum Ruins (ASRU)"),
        ]),
        .init(id: "mental1", name: "Mental Worlds I", levels: [
            .init(id: "BBA1", displayName: "Basic Braining: Course 1 (BBA1)"),
            .init(id: "BBA2", displayName: "Basic Braining: Course 2 (BBA2)"),
            .init(id: "BBLT", displayName: "Basic Braining: Finale (BBLT)"),
            .init(id: "SACU", displayName: "Sasha's Shooting Gallery (SACU)"),
            .init(id: "NIMP", displayName: "Brain Tumbler: Woods (NIMP)"),
            .init(id: "NIBA", displayName: "Brain Tumbler: Brain Tank (NIBA)"),
            .init(id: "MIFL", displayName: "Milla's Dance Party: Lounge (MIFL)"),
            .init(id: "MIMM", displayName: "Milla's Dance Party: Race (MIMM)"),
            .init(id: "MILL", displayName: "Milla's Dance Party: Party (MILL)"),
            .init(id: "LOMA", displayName: "Lungfishopolis (LOMA)"),
            .init(id: "LOCB", displayName: "Lungfishopolis: Kochamara (LOCB)"),
            .init(id: "MMI1", displayName: "Milkman: Neighborhood (MMI1)"),
        ]),
        .init(id: "mental2", name: "Mental Worlds II", levels: [
            .init(id: "MMI2", displayName: "Milkman: Book Depository (MMI2)"),
            .init(id: "MMDM", displayName: "Milkman: Den Mother (MMDM)"),
            .init(id: "THMS", displayName: "Gloria's Theater: Stage (THMS)"),
            .init(id: "THCW", displayName: "Gloria's Theater: Catwalks (THCW)"),
            .init(id: "THFB", displayName: "Gloria's Theater: Boss (THFB)"),
            .init(id: "WWMA", displayName: "Waterloo World (WWMA)"),
            .init(id: "MCTC", displayName: "Meat Circus: Tent City (MCTC)"),
            .init(id: "MCBB", displayName: "Meat Circus: The Big Top (MCBB)"),
        ]),
        .init(id: "velvetopia", name: "Black Velvetopia", levels: [
            .init(id: "BVES", displayName: "Edgar's Sanctuary (BVES)"),
            .init(id: "BVRB", displayName: "Bull Run (BVRB)"),
            .init(id: "BVMA", displayName: "Matador Arena (BVMA)"),
            .init(id: "BVWT", displayName: "Wrestler: El Tiger (BVWT)"),
            .init(id: "BVWE", displayName: "Wrestler: El Eagle (BVWE)"),
            .init(id: "BVWD", displayName: "Wrestler: El Dragon (BVWD)"),
            .init(id: "BVWC", displayName: "Wrestler: El Cobra (BVWC)"),
        ]),
    ]

    public static let startLevels: [StartLevelOption] = levelCategories.flatMap(\.levels)
}

public enum RoomCode {
    public static func encode(ip: String, port: UInt16) -> String? {
        guard port > 0, let octets = parseIPv4(ip) else { return nil }
        return String(format: "PSY-%02X%02X-%02X%02X-%04X", octets[0], octets[1], octets[2], octets[3], port)
    }

    public static func decode(_ input: String) -> (ip: String, port: UInt16)? {
        let trimmed = input.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return nil }

        let upper = trimmed.uppercased()
        if upper.hasPrefix("PSY-") {
            let hex = String(upper.dropFirst(4)).replacingOccurrences(of: "-", with: "").replacingOccurrences(of: " ", with: "")
            guard hex.count == 12 else { return nil }
            let chars = Array(hex)
            func hexByte(_ idx: Int) -> UInt8? {
                UInt8(String(chars[idx..<(idx + 2)]), radix: 16)
            }
            guard let a = hexByte(0), let b = hexByte(2), let c = hexByte(4), let d = hexByte(6),
                  let port = UInt16(String(chars[8..<12]), radix: 16), port > 0 else {
                return nil
            }
            return ("\(a).\(b).\(c).\(d)", port)
        }

        var ipPart = trimmed
        var port: UInt16 = 27777
        if let colon = trimmed.lastIndex(of: ":") {
            ipPart = String(trimmed[..<colon])
            let portStr = String(trimmed[trimmed.index(after: colon)...])
            guard let p = UInt16(portStr), p > 0 else { return nil }
            port = p
        }
        guard parseIPv4(ipPart) != nil else { return nil }
        return (ipPart, port)
    }

    private static func parseIPv4(_ ip: String) -> [UInt8]? {
        let parts = ip.split(separator: ".", omittingEmptySubsequences: false)
        guard parts.count == 4 else { return nil }
        var out: [UInt8] = []
        for p in parts {
            guard !p.isEmpty, p.allSatisfy(\.isNumber), let v = UInt8(p) else { return nil }
            out.append(v)
        }
        return out
    }
}

public enum NetworkUtils {
    public static func detectLanIP() -> String {
        let s = socket(AF_INET, SOCK_DGRAM, 0)
        guard s >= 0 else { return "127.0.0.1" }
        defer { close(s) }

        var dest = sockaddr_in()
        dest.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        dest.sin_family = sa_family_t(AF_INET)
        dest.sin_port = UInt16(80).bigEndian
        inet_pton(AF_INET, "192.0.2.1", &dest.sin_addr)

        let connected = withUnsafePointer(to: &dest) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                connect(s, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        guard connected == 0 else { return "127.0.0.1" }

        var local = sockaddr_in()
        var len = socklen_t(MemoryLayout<sockaddr_in>.size)
        let ok = withUnsafeMutablePointer(to: &local) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                getsockname(s, $0, &len)
            }
        }
        guard ok == 0 else { return "127.0.0.1" }

        var buf = [CChar](repeating: 0, count: Int(INET_ADDRSTRLEN))
        var addr = local.sin_addr
        guard inet_ntop(AF_INET, &addr, &buf, socklen_t(INET_ADDRSTRLEN)) != nil else {
            return "127.0.0.1"
        }
        return String(cString: buf)
    }

    private static func sanitizeBeaconField(_ raw: String, maxLen: Int) -> String {
        let filtered = raw.trimmingCharacters(in: .whitespacesAndNewlines).unicodeScalars.filter {
            $0.value >= 0x20 && $0.value != 0x7F
        }
        return String(String.UnicodeScalarView(filtered).prefix(maxLen))
    }

    public static func parseBeacon(_ payload: String, senderIP: String, now: Date = Date()) -> LanLobby? {
        let parts = payload.trimmingCharacters(in: .whitespacesAndNewlines).components(separatedBy: "|")
        guard parts.count >= 7, parts[0] == "BRAINTUMBLER1",
              let port = UInt16(parts[1]), port > 0,
              let count = Int(parts[2]), count >= 0, count <= 255,
              let maxP = Int(parts[3]), maxP >= 1, maxP <= 255 else {
            return nil
        }
        let hasPw = parts.count >= 8 && parts[7].trimmingCharacters(in: .whitespacesAndNewlines) == "1"
        let sname = parts.count >= 9 ? sanitizeBeaconField(parts[8], maxLen: 48) : ""
        // Versions up to 2.0 don't send it, and use version 1.
        guard let version = parts.count >= 10 ? UInt16(parts[9]) : 1 else { return nil }
        return LanLobby(
            hostIP: sanitizeBeaconField(senderIP, maxLen: 64),
            gamePort: port,
            playerCount: count,
            maxPlayers: maxP,
            gamemode: sanitizeBeaconField(parts[4], maxLen: 32),
            hostLevel: sanitizeBeaconField(parts[5], maxLen: 16),
            hostName: sanitizeBeaconField(parts[6], maxLen: 32),
            lastSeen: now,
            hasPassword: hasPw,
            serverName: sname,
            version: Int(version)
        )
    }
    public struct RelayPingResult: Sendable {
        public let reachable: Bool
        public let latencyMs: Int
        public let publicRooms: Int
        public let totalRooms: Int
        public let message: String
    }

    public struct RelayQueryResult: Sendable {
        public let reachable: Bool
        public let latencyMs: Int
        public let lobbies: [RelayLobby]
        public let message: String
    }

    public enum JoinTargetKind: String, Sendable {
        case empty, inviteCode, directIP, roomCode, invalidInvite, invalid
    }

    public struct JoinTargetInfo: Sendable {
        public let kind: JoinTargetKind
        public let summary: String
        public let ready: Bool
        public let host: String
        public let port: UInt16
        public let roomCode: String
        public var hostFingerprint: String = ""
    }

    private static let roomCodePrefixes = ["CAMP", "MIND", "VELV", "MILK", "PSI", "BRAIN", "ROCK", "LUNG", "CUBE", "VAULT"]

    public static func generateRoomCode() -> String {
        let prefix = roomCodePrefixes.randomElement() ?? "CAMP"
        let num = Int.random(in: 100...999)
        return "\(prefix)-\(num)"
    }

    public static func isValidHost(_ host: String) -> Bool {
        guard !host.isEmpty, host.count <= 253 else { return false }
        if host.allSatisfy(\.isNumber) { return false }
        let allowed = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-")
        guard host.unicodeScalars.allSatisfy({ allowed.contains($0) }) else { return false }
        if host.hasPrefix(".") || host.hasSuffix(".") || host.hasPrefix("-") || host.hasSuffix("-") { return false }
        return !host.contains("..")
    }

    public static func explainRelayError(_ raw: String) -> String {
        let s = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        if s.isEmpty {
            return "Enter a PsyNet relay server address (e.g. relay.example.com:27779)."
        }
        if s.allSatisfy(\.isNumber) {
            return "'\(s)' is a port number, not a server address. Include the hostname or IP (e.g. myserver.com:\(s))."
        }
        return "Invalid relay address. Use hostname:port or IP:port (e.g. relay.example.com:27779)."
    }

    public static func parseHostPort(_ raw: String, defaultPort: UInt16 = 27779) -> (host: String, port: UInt16)? {
        var s = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !s.isEmpty else { return nil }
        if s.lowercased().hasPrefix("udp://") {
            s = String(s.dropFirst(6)).trimmingCharacters(in: .whitespaces)
        }
        if s.contains("://") || s.contains("/") || s.contains(where: \.isWhitespace) {
            return nil
        }
        if let colon = s.lastIndex(of: ":") {
            let h = String(s[..<colon]).trimmingCharacters(in: .whitespaces)
            let pStr = String(s[s.index(after: colon)...]).trimmingCharacters(in: .whitespaces)
            guard isValidHost(h), let p = UInt16(pStr), p > 0 else { return nil }
            return (h, p)
        }
        guard isValidHost(s) else { return nil }
        return (s, defaultPort)
    }

    public static func formatOnlineInvite(roomCode: String, relaySpec: String) -> String {
        let code = roomCode.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty ? "CAMP-101" : roomCode.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let parsed = parseHostPort(relaySpec, defaultPort: 27779) else { return code }
        return "\(code)@\(parsed.host):\(parsed.port)"
    }

    public static func recordRecentRelay(_ existing: [String], relaySpec: String, limit: Int = 6) -> [String] {
        var validExisting: [String] = []
        for item in existing {
            if let p = parseHostPort(item, defaultPort: 27779) {
                validExisting.append("\(p.host):\(p.port)")
            }
        }
        guard let parsed = parseHostPort(relaySpec, defaultPort: 27779) else {
            return Array(validExisting.prefix(limit))
        }
        let norm = "\(parsed.host):\(parsed.port)"
        var out = [norm]
        var seen: Set<String> = [norm.lowercased()]
        for item in validExisting {
            let key = item.lowercased()
            if !seen.contains(key) {
                seen.insert(key)
                out.append(item)
                if out.count >= limit { break }
            }
        }
        return out
    }

    /// Splits "#FINGERPRINT" off an invite. The fingerprint is "" if absent or malformed.
    public static func splitHostFingerprint(_ raw: String) -> (rest: String, fingerprint: String) {
        let s = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let hash = s.lastIndex(of: "#") else { return (s, "") }
        let rest = String(s[..<hash]).trimmingCharacters(in: .whitespaces)
        let fp = String(s[s.index(after: hash)...]).replacingOccurrences(of: "-", with: "")
            .replacingOccurrences(of: " ", with: "").uppercased()
        let alphabet = Set("23456789ABCDEFGHJKLMNPQRSTUVWXYZ")
        guard fp.count == 16, fp.allSatisfy({ alphabet.contains($0) }) else { return (rest, "") }
        return (rest, fp)
    }

    /// Room, server, host fingerprint and a 64-byte password in base64 all fit
    static let maxInvite = 400

    public static func parseOnlineInvite(_ rawInput: String) -> (roomCode: String, host: String, port: UInt16)? {
        let raw = rawInput.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !raw.isEmpty, raw.count <= maxInvite,
              !raw.unicodeScalars.contains(where: { $0.value < 0x20 || $0.value == 0x7F }) else {
            return nil
        }
        // A "#FINGERPRINT" suffix pins the host's key; classifyJoinTarget reads it.
        let s = splitHostFingerprint(raw).rest
        let codeAllowed = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")
        func isValidCode(_ c: String) -> Bool {
            c.count >= 2 && c.count <= 32 && !c.allSatisfy(\.isNumber) && c.unicodeScalars.allSatisfy { codeAllowed.contains($0) }
        }
        if s.lowercased().hasPrefix("braintumbler://") {
            let rest = String(s.dropFirst(15)).trimmingCharacters(in: .whitespaces)
            if let slash = rest.firstIndex(of: "/") {
                let hostPart = String(rest[..<slash])
                let roomPart = String(rest[rest.index(after: slash)...]).trimmingCharacters(in: CharacterSet(charactersIn: "/ "))
                if let parsed = parseHostPort(hostPart, defaultPort: 27779), isValidCode(roomPart) {
                    return (roomPart, parsed.host, parsed.port)
                }
            }
            return nil
        }
        if let at = s.firstIndex(of: "@") {
            let roomPart = String(s[..<at]).trimmingCharacters(in: .whitespaces)
            let hostPart = String(s[s.index(after: at)...]).trimmingCharacters(in: .whitespaces)
            if let parsed = parseHostPort(hostPart, defaultPort: 27779), isValidCode(roomPart) {
                return (roomPart, parsed.host, parsed.port)
            }
        }
        return nil
    }

    public static func classifyJoinTarget(_ rawInput: String, relaySpec: String = "") -> JoinTargetInfo {
        let s = rawInput.trimmingCharacters(in: .whitespacesAndNewlines)
        if s.isEmpty {
            return JoinTargetInfo(
                kind: .empty,
                summary: "Paste an Online Invite (CAMP-482@host:27779), Invite Code (PSY-...), IP:Port, or Room Code.",
                ready: false, host: "", port: 27777, roomCode: ""
            )
        }
        let sharePrefix = "Join my Brain Tumbler room. Paste this in Join Game: "
        let shared = s.hasPrefix(sharePrefix) ? String(s.dropFirst(sharePrefix.count)) : s
        let (invite, fingerprint) = splitHostFingerprint(shared)
        if let bundled = parseOnlineInvite(invite) {
            return JoinTargetInfo(
                kind: .roomCode,
                summary: "Online Invite -> Room '\(bundled.roomCode)' on \(bundled.host):\(bundled.port)" +
                    (fingerprint.isEmpty ? "" : " (host checked)"),
                ready: true, host: bundled.host, port: bundled.port, roomCode: bundled.roomCode,
                hostFingerprint: fingerprint
            )
        }
        if s.uppercased().hasPrefix("PSY-") {
            if let decoded = RoomCode.decode(s) {
                return JoinTargetInfo(
                    kind: .inviteCode,
                    summary: "Direct Invite Code -> \(decoded.ip):\(decoded.port)",
                    ready: true, host: decoded.ip, port: decoded.port, roomCode: ""
                )
            }
            return JoinTargetInfo(
                kind: .invalidInvite,
                summary: "Incomplete Invite Code. Expected PSY-XXXX-XXXX-XXXX (or use a Room Code like CAMP-482).",
                ready: false, host: "", port: 27777, roomCode: ""
            )
        }
        if let decoded = RoomCode.decode(s) {
            return JoinTargetInfo(
                kind: .directIP,
                summary: "Direct IP -> \(decoded.ip):\(decoded.port)",
                ready: true, host: decoded.ip, port: decoded.port, roomCode: ""
            )
        }
        let codeAllowed = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")
        if s.count >= 2 && s.count <= 32 && !s.allSatisfy(\.isNumber) && s.unicodeScalars.allSatisfy({ codeAllowed.contains($0) }) {
            if let parsed = parseHostPort(relaySpec, defaultPort: 27779) {
                return JoinTargetInfo(
                    kind: .roomCode,
                    summary: "Online Room Code '\(s)' via \(parsed.host):\(parsed.port)",
                    ready: true, host: parsed.host, port: parsed.port, roomCode: s
                )
            }
            return JoinTargetInfo(
                kind: .roomCode,
                summary: "Online Room Code '\(s)' - enter a Custom PsyNet Server below to join.",
                ready: false, host: "", port: 27779, roomCode: s
            )
        }
        return JoinTargetInfo(
            kind: .invalid,
            summary: "Enter a valid Invite Code (PSY-...), IP:Port, or Room Code (letters, numbers, - or _).",
            ready: false, host: "", port: 27777, roomCode: ""
        )
    }

    // PsyNet servers list several games. This is ours, with kProtocolVersion from src/net/packet.h.
    public static let psyNetGame = "psychonauts"
    public static let protocolVersion = 4

    public static func pingRelayServer(relayHost: String, relayPort: UInt16 = 27779) -> RelayPingResult {
        guard isValidHost(relayHost), relayPort > 0 else {
            return RelayPingResult(reachable: false, latencyMs: 0, publicRooms: 0, totalRooms: 0, message: explainRelayError(relayHost))
        }
        let s = socket(AF_INET, SOCK_DGRAM, 0)
        guard s >= 0 else {
            return RelayPingResult(reachable: false, latencyMs: 0, publicRooms: 0, totalRooms: 0, message: "Could not open UDP socket.")
        }
        defer { close(s) }

        var tv = timeval(tv_sec: 1, tv_usec: 200_000)
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))

        var hints = addrinfo()
        hints.ai_family = AF_INET
        hints.ai_socktype = SOCK_DGRAM
        var res: UnsafeMutablePointer<addrinfo>?
        guard getaddrinfo(relayHost, String(relayPort), &hints, &res) == 0, let first = res else {
            return RelayPingResult(reachable: false, latencyMs: 0, publicRooms: 0, totalRooms: 0, message: "Could not resolve hostname '\(relayHost)'.")
        }
        defer { freeaddrinfo(res) }

        let start = Date()
        let req = Array("PSYRELAY1|PING|\(psyNetGame)".utf8)
        guard connect(s, first.pointee.ai_addr, first.pointee.ai_addrlen) == 0 else {
            return RelayPingResult(reachable: false, latencyMs: 0, publicRooms: 0, totalRooms: 0, message: "Unable to connect to the relay.")
        }
        _ = send(s, req, req.count, 0)

        var buf = [UInt8](repeating: 0, count: 512)
        let n = recv(s, &buf, buf.count, 0)
        if n > 0, let line = String(bytes: buf[0..<n], encoding: .utf8) {
            let ms = max(1, Int(Date().timeIntervalSince(start) * 1000))
            let parts = line.trimmingCharacters(in: .whitespacesAndNewlines).components(separatedBy: "|")
            if parts.count >= 2, parts[0] == "PSYRELAY1", parts[1] == "UNSUPPORTED_GAME" {
                return RelayPingResult(reachable: false, latencyMs: 0, publicRooms: 0, totalRooms: 0, message: "\(relayHost):\(relayPort) doesn't host Psychonauts rooms.")
            }
            if parts.count >= 2, parts[0] == "PSYRELAY1", parts[1] == "PONG" {
                let pub = parts.count >= 3 ? (Int(parts[2]) ?? 0) : 0
                let tot = parts.count >= 4 ? (Int(parts[3]) ?? pub) : pub
                let label = parts.count >= 5 ? parts[4].trimmingCharacters(in: .whitespaces) : ""
                let motd = parts.count >= 6 ? parts[5].trimmingCharacters(in: .whitespaces) : ""
                let prefix = label.isEmpty ? "" : "\(label) - "
                let suffix = motd.isEmpty ? "" : " | \(motd)"
                let noun = pub == 1 ? "public server" : "public servers"
                return RelayPingResult(reachable: true, latencyMs: ms, publicRooms: pub, totalRooms: tot, message: "\(prefix)Online (\(ms) ms) - \(pub) \(noun)\(suffix)")
            }
        }
        return RelayPingResult(reachable: false, latencyMs: 0, publicRooms: 0, totalRooms: 0, message: "No response from \(relayHost):\(relayPort) (is brain_tumbler_relay running on UDP \(relayPort)?).")
    }

    public static func queryRelayLobbiesEx(relayHost: String, relayPort: UInt16 = 27779) -> RelayQueryResult {
        guard isValidHost(relayHost), relayPort > 0 else {
            return RelayQueryResult(reachable: false, latencyMs: 0, lobbies: [], message: explainRelayError(relayHost))
        }
        let s = socket(AF_INET, SOCK_DGRAM, 0)
        guard s >= 0 else {
            return RelayQueryResult(reachable: false, latencyMs: 0, lobbies: [], message: "Could not open UDP socket.")
        }
        defer { close(s) }

        var tv = timeval(tv_sec: 0, tv_usec: 350_000)
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, socklen_t(MemoryLayout<timeval>.size))

        var hints = addrinfo()
        hints.ai_family = AF_INET
        hints.ai_socktype = SOCK_DGRAM
        var res: UnsafeMutablePointer<addrinfo>?
        guard getaddrinfo(relayHost, String(relayPort), &hints, &res) == 0, let first = res else {
            return RelayQueryResult(reachable: false, latencyMs: 0, lobbies: [], message: "Could not resolve hostname '\(relayHost)'.")
        }
        defer { freeaddrinfo(res) }

        let start = Date()
        let req = Array("PSYRELAY1|LIST3|\(psyNetGame)".utf8)
        guard connect(s, first.pointee.ai_addr, first.pointee.ai_addrlen) == 0 else {
            return RelayQueryResult(reachable: false, latencyMs: 0, lobbies: [], message: "Unable to connect to the relay.")
        }
        _ = send(s, req, req.count, 0)
        var answeredChallenge = false

        var found: [String: RelayLobby] = [:]
        var reachable = false
        var latencyMs = 0
        var buf = [UInt8](repeating: 0, count: 1024)
        let deadline = Date().addingTimeInterval(1.1)
        while Date() < deadline {
            let n = recv(s, &buf, buf.count, 0)
            if n <= 0 {
                if !found.isEmpty { break }
                if errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR {
                    continue
                }
                break
            }
            if latencyMs == 0 {
                latencyMs = max(1, Int(Date().timeIntervalSince(start) * 1000))
            }
            if let line = String(bytes: buf[0..<n], encoding: .utf8) {
                let parts = line.trimmingCharacters(in: .whitespacesAndNewlines).components(separatedBy: "|")
                if !answeredChallenge, parts.count == 3, parts[0] == "PSYRELAY1",
                   parts[1] == "LIST_CHALLENGE",
                   parts[2].range(of: #"^[0-9]{1,20}-[0-9]{1,20}$"#, options: .regularExpression) != nil {
                    let proof = Array("PSYRELAY1|LIST3|\(psyNetGame)|\(parts[2])".utf8)
                    _ = send(s, proof, proof.count, 0)
                    answeredChallenge = true
                    continue
                }
                if parts.count >= 2, parts[0] == "PSYRELAY1", parts[1] == "UNSUPPORTED_GAME" {
                    return RelayQueryResult(reachable: false, latencyMs: 0, lobbies: [], message: "\(relayHost):\(relayPort) doesn't host Psychonauts rooms.")
                }
                if parts.count >= 2, parts[0] == "PSYRELAY1", parts[1] == "LIST_END" {
                    reachable = true
                    break
                }
                if parts.count >= 13, parts[0] == "PSYRELAY1", parts[1] == "LOBBY",
                   let version = Int(parts[12]),
                   let port = UInt16(parts[4]), port > 0,
                   let cnt = Int(parts[5]), cnt >= 0, cnt <= 255,
                   let maxP = Int(parts[6]), maxP >= 1, maxP <= 255 {
                    reachable = true
                    let rc = sanitizeBeaconField(parts[2], maxLen: 32)
                    guard !rc.isEmpty else { continue }
                    let rawName = parts[11]
                    guard CommunityWordFilter.validPublicName(parts[9], limit: 32),
                          CommunityWordFilter.validPublicName(rawName, limit: 48) else { continue }
                    let hn = parts[9].trimmingCharacters(in: .whitespaces)
                    let hasPw = parts[10].trimmingCharacters(in: .whitespaces) == "1"
                    let rawSn = rawName.trimmingCharacters(in: .whitespaces)
                    let sName = rawSn.isEmpty ? "\(hn.isEmpty ? "Host" : hn)'s Lobby" : rawSn
                    found[rc] = RelayLobby(
                        roomCode: rc,
                        hostIP: sanitizeBeaconField(parts[3], maxLen: 64),
                        gamePort: port,
                        playerCount: cnt, maxPlayers: maxP,
                        gamemode: sanitizeBeaconField(parts[7], maxLen: 32),
                        hostLevel: sanitizeBeaconField(parts[8], maxLen: 16),
                        hostName: hn,
                        hasPassword: hasPw, serverName: sName, version: version
                    )
                }
            }
        }
        let sorted = found.values.sorted { ($0.hostName.lowercased(), $0.roomCode) < ($1.hostName.lowercased(), $1.roomCode) }
        if reachable {
            let noun = sorted.count == 1 ? "public server" : "public servers"
            return RelayQueryResult(reachable: true, latencyMs: latencyMs, lobbies: sorted, message: "Online (\(latencyMs) ms) - \(sorted.count) \(noun)")
        }
        return RelayQueryResult(reachable: false, latencyMs: 0, lobbies: [], message: "No response from \(relayHost):\(relayPort). Check the address or start brain_tumbler_relay.")
    }

    public static func queryRelayLobbies(relayHost: String, relayPort: UInt16 = 27779) -> [RelayLobby] {
        queryRelayLobbiesEx(relayHost: relayHost, relayPort: relayPort).lobbies
    }

    public static func subnet24(_ ip: String) -> String {
        let p = ip.split(separator: ".")
        return p.count == 4 ? "\(p[0]).\(p[1]).\(p[2])" : ""
    }
}

public final class LanLobbyScanner {
    private var sock: Int32 = -1
    private var lobbies: [String: LanLobby] = [:]
    private let localSub24: String = NetworkUtils.subnet24(NetworkUtils.detectLanIP())

    public init() {}
    deinit { stop() }

    @discardableResult
    public func start(port: UInt16 = 27778) -> Bool {
        stop()
        let s = socket(AF_INET, SOCK_DGRAM, 0)
        guard s >= 0 else { return false }

        var reuse: Int32 = 1
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, socklen_t(MemoryLayout<Int32>.size))
        setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &reuse, socklen_t(MemoryLayout<Int32>.size))
        let flags = fcntl(s, F_GETFL, 0)
        if flags >= 0 { _ = fcntl(s, F_SETFL, flags | O_NONBLOCK) }

        var addr = sockaddr_in()
        addr.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
        addr.sin_family = sa_family_t(AF_INET)
        addr.sin_addr.s_addr = INADDR_ANY.bigEndian
        addr.sin_port = port.bigEndian

        let bound = withUnsafePointer(to: &addr) {
            $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                bind(s, $0, socklen_t(MemoryLayout<sockaddr_in>.size))
            }
        }
        guard bound == 0 else {
            close(s)
            return false
        }
        sock = s
        return true
    }

    public func stop() {
        if sock >= 0 {
            close(sock)
            sock = -1
        }
    }

    public func poll(timeoutSeconds: TimeInterval = 6.0) -> [LanLobby] {
        let now = Date()
        if sock >= 0 {
            var buf = [UInt8](repeating: 0, count: 512)
            while true {
                var src = sockaddr_in()
                var srcLen = socklen_t(MemoryLayout<sockaddr_in>.size)
                let n = withUnsafeMutablePointer(to: &src) {
                    $0.withMemoryRebound(to: sockaddr.self, capacity: 1) {
                        recvfrom(sock, &buf, buf.count, 0, $0, &srcLen)
                    }
                }
                if n <= 0 { break }
                var ipBuf = [CChar](repeating: 0, count: Int(INET_ADDRSTRLEN))
                var sinAddr = src.sin_addr
                inet_ntop(AF_INET, &sinAddr, &ipBuf, socklen_t(INET_ADDRSTRLEN))
                let senderIP = String(cString: ipBuf)
                if let text = String(bytes: buf[0..<n], encoding: .utf8),
                   let incoming = NetworkUtils.parseBeacon(text, senderIP: senderIP, now: now) {
                    // Deduplicate multi-NIC hosts (e.g. Ethernet + Wi-Fi on same LAN) by hostName + port
                    let dedupKey = "\(incoming.hostName.trimmingCharacters(in: .whitespaces).lowercased()):\(incoming.gamePort)"
                    var chosenIP = incoming.hostIP
                    if let existing = lobbies[dedupKey], existing.hostIP != incoming.hostIP {
                        let exSame = !localSub24.isEmpty && NetworkUtils.subnet24(existing.hostIP) == localSub24
                        let newSame = !localSub24.isEmpty && NetworkUtils.subnet24(incoming.hostIP) == localSub24
                        if exSame && !newSame {
                            chosenIP = existing.hostIP
                        } else if !newSame && now.timeIntervalSince(existing.lastSeen) < 3.0 {
                            chosenIP = existing.hostIP
                        }
                    }
                    lobbies[dedupKey] = LanLobby(
                        hostIP: chosenIP,
                        gamePort: incoming.gamePort,
                        playerCount: incoming.playerCount,
                        maxPlayers: incoming.maxPlayers,
                        gamemode: incoming.gamemode,
                        hostLevel: incoming.hostLevel,
                        hostName: incoming.hostName,
                        lastSeen: now,
                        hasPassword: incoming.hasPassword,
                        serverName: incoming.serverName,
                        version: incoming.version
                    )
                }
            }
        }
        lobbies = lobbies.filter { now.timeIntervalSince($0.value.lastSeen) <= timeoutSeconds }
        return lobbies.values.sorted { ($0.hostName.lowercased(), $0.hostIP) < ($1.hostName.lowercased(), $1.hostIP) }
    }
}

public enum GameLauncher {
    public static func bundledDylibURL() -> URL? {
        if let res = Bundle.main.resourceURL {
            let candidate = res.appendingPathComponent("libbraintumbler.dylib")
            if FileManager.default.fileExists(atPath: candidate.path) {
                return candidate
            }
        }
        return nil
    }

    private static func runTool(_ executable: String, _ arguments: [String]) -> (status: Int32, output: String) {
        let proc = Process()
        proc.executableURL = URL(fileURLWithPath: executable)
        proc.arguments = arguments
        let pipe = Pipe()
        proc.standardError = pipe
        proc.standardOutput = pipe
        do {
            try proc.run()
        } catch {
            return (-1, error.localizedDescription)
        }
        // Drain pipe BEFORE waitUntilExit() so >64 KiB output from codesign/ditto never deadlocks!
        let data = pipe.fileHandleForReading.readDataToEndOfFile()
        proc.waitUntilExit()
        return (proc.terminationStatus, String(data: data, encoding: .utf8) ?? "")
    }

    private static func stageInjectableDylib() throws -> URL? {
        guard let bundled = bundledDylibURL() else { return nil }
        let fm = FileManager.default
        let supportDir = fm.urls(for: .applicationSupportDirectory, in: .userDomainMask).first!
            .appendingPathComponent("BrainTumblerMultiplayer", isDirectory: true)
        try fm.createDirectory(at: supportDir, withIntermediateDirectories: true)
        let staged = supportDir.appendingPathComponent("libbraintumbler.dylib")
        // Stage and sign in a unique temp file, then atomically replace so concurrent launches never race
        let tmp = supportDir.appendingPathComponent(".libbraintumbler.\(UUID().uuidString).dylib")
        try fm.copyItem(at: bundled, to: tmp)
        _ = runTool("/usr/bin/xattr", ["-cr", tmp.path])
        let sign = runTool("/usr/bin/codesign", ["--force", "--sign", "-", tmp.path])
        if sign.status != 0 {
            try? fm.removeItem(at: tmp)
            throw NSError(domain: "BrainTumblerMultiplayer", code: 2, userInfo: [
                NSLocalizedDescriptionKey: "Failed to ad-hoc sign libbraintumbler.dylib: \(sign.output)"
            ])
        }
        _ = try fm.replaceItemAt(staged, withItemAt: tmp)
        return staged
    }

    /// Removes any stray files or folders directly in `<App>.app/` other than `Contents/`
    /// (such as `.DS_Store`, `Icon\r`, or GOG/Steam root files) that cause `codesign --deep`
    /// to fail with "unsealed contents present in the bundle root".
    @discardableResult
    public static func cleanUnsealedBundleRoot(at bundleURL: URL) -> [String] {
        let fm = FileManager.default
        guard let items = try? fm.contentsOfDirectory(
            at: bundleURL,
            includingPropertiesForKeys: nil,
            options: []
        ) else {
            return []
        }
        var removed: [String] = []
        for item in items where item.lastPathComponent != "Contents" {
            do {
                try fm.removeItem(at: item)
                removed.append(item.lastPathComponent)
            } catch {
                // Best effort; fallback binary signing below still handles any remaining unsealed root files.
            }
        }
        return removed
    }

    private static func signExecutableAndNestedLibraries(in bundleURL: URL) -> (status: Int32, output: String) {
        let fm = FileManager.default
        let contentsURL = bundleURL.appendingPathComponent("Contents", isDirectory: true)
        let codeSigURL = contentsURL.appendingPathComponent("_CodeSignature", isDirectory: true)
        try? fm.removeItem(at: codeSigURL)

        if let enumerator = fm.enumerator(
            at: contentsURL,
            includingPropertiesForKeys: [.isRegularFileKey, .isSymbolicLinkKey],
            options: []
        ) {
            for case let fileURL as URL in enumerator {
                let ext = fileURL.pathExtension.lowercased()
                guard ext == "dylib" || ext == "so" else { continue }
                let vals = try? fileURL.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey])
                if vals?.isSymbolicLink == true || vals?.isRegularFile != true { continue }
                _ = runTool("/usr/bin/codesign", ["--force", "--sign", "-", fileURL.path])
            }
        }

        let binURL = contentsURL.appendingPathComponent("MacOS/Psychonauts")
        return runTool("/usr/bin/codesign", ["--force", "--sign", "-", binURL.path])
    }

    /// Returns a launchable .app URL whose binary allows DYLD_INSERT_LIBRARIES and is NOT sandboxed.
    /// GOG's macOS Psychonauts.app ships with Hardened Runtime (flags=0x10000) AND com.apple.security.app-sandbox,
    /// both of which block DYLD_INSERT_LIBRARIES and ~/Library/Logs writes.
    /// Creates/reuses an APFS clone in ~/Library/Application Support/BrainTumblerMultiplayer/Psychonauts.app,
    /// removes unsealed bundle-root detritus, strips quarantine/Finder xattrs, and ad-hoc signs
    /// (with automatic fallback to direct binary + dylib signing if the bundle has non-standard layout).
    private static func prepareInjectableAppURL(from appURL: URL) throws -> URL {
        let fm = FileManager.default
        let origBinPath = appURL.appendingPathComponent("Contents/MacOS/Psychonauts").path
        let check = runTool("/usr/bin/codesign", ["-dv", origBinPath])
        appendLauncherLog("orig codesign: \(check.output.replacingOccurrences(of: "\n", with: " | "))")

        let alreadyAdhocClean = check.status == 0 &&
            check.output.contains("Signature=adhoc") &&
            !check.output.contains("runtime") &&
            !check.output.contains("0x10000")
        if alreadyAdhocClean {
            return appURL
        }

        let supportDir = fm.urls(for: .applicationSupportDirectory, in: .userDomainMask).first!
            .appendingPathComponent("BrainTumblerMultiplayer", isDirectory: true)
        try fm.createDirectory(at: supportDir, withIntermediateDirectories: true)
        let cloneURL = supportDir.appendingPathComponent("Psychonauts.app", isDirectory: true)
        let cloneBinURL = cloneURL.appendingPathComponent("Contents/MacOS/Psychonauts")
        let stampURL = supportDir.appendingPathComponent(".clone-source-stamp")
        let srcAttrs = (try? fm.attributesOfItem(atPath: origBinPath)) ?? [:]
        let srcSize = (srcAttrs[.size] as? NSNumber)?.int64Value ?? 0
        let srcMtime = (srcAttrs[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0
        let expectedStamp = "\(appURL.path)|\(srcSize)|\(Int64(srcMtime))"
        let existingStamp = (try? String(contentsOf: stampURL, encoding: .utf8)) ?? ""

        if existingStamp != expectedStamp || !fm.fileExists(atPath: cloneBinURL.path) {
            try? fm.removeItem(at: cloneURL)
            // Use APFS copy-on-write clone (-cR) when possible, falling back to ditto
            let cp = runTool("/bin/cp", ["-cR", appURL.path, cloneURL.path])
            if cp.status != 0 {
                let ditto = runTool("/usr/bin/ditto", [appURL.path, cloneURL.path])
                if ditto.status != 0 {
                    throw NSError(domain: "BrainTumblerMultiplayer", code: 3, userInfo: [
                        NSLocalizedDescriptionKey: "Failed to clone Psychonauts.app for mod injection: \(ditto.output)"
                    ])
                }
            }
            try? expectedStamp.write(to: stampURL, atomically: true, encoding: .utf8)
        }

        // If the clone binary is already ad-hoc signed without Hardened Runtime, reuse it immediately!
        let cloneCheck = runTool("/usr/bin/codesign", ["-dv", cloneBinURL.path])
        let cloneReady = cloneCheck.status == 0 &&
            cloneCheck.output.contains("Signature=adhoc") &&
            !cloneCheck.output.contains("runtime") &&
            !cloneCheck.output.contains("0x10000")
        if cloneReady {
            appendLauncherLog("clone already clean ad-hoc signed; skipping re-sign")
            return cloneURL
        }

        // Clean any stray files/folders in bundle root (e.g. .DS_Store, Icon, game files) that break codesign --deep
        let removedRoot = cleanUnsealedBundleRoot(at: cloneURL)
        if !removedRoot.isEmpty {
            appendLauncherLog("cleaned unsealed bundle-root items from clone: \(removedRoot.joined(separator: ", "))")
        }

        // Strip Finder/quarantine xattrs before signing so codesign never fails with resource-fork detritus
        _ = runTool("/usr/bin/xattr", ["-cr", cloneURL.path])
        let sign = runTool("/usr/bin/codesign", ["--force", "--deep", "--sign", "-", cloneURL.path])
        if sign.status != 0 {
            appendLauncherLog("WARN codesign --deep failed (\(sign.status)): \(sign.output.replacingOccurrences(of: "\n", with: " | ")); falling back to direct binary signing")
            let fallback = signExecutableAndNestedLibraries(in: cloneURL)
            if fallback.status != 0 {
                appendLauncherLog("ERROR direct binary codesign failed (\(fallback.status)): \(fallback.output)")
                throw NSError(domain: "BrainTumblerMultiplayer", code: 4, userInfo: [
                    NSLocalizedDescriptionKey: "Failed to ad-hoc sign Psychonauts.app clone: \(fallback.output)"
                ])
            }
        }
        let verify = runTool("/usr/bin/codesign", ["-dv", cloneBinURL.path])
        appendLauncherLog("clone codesign: \(verify.output.replacingOccurrences(of: "\n", with: " | "))")
        return cloneURL
    }

    private static func appendLauncherLog(_ line: String) {
        let fm = FileManager.default
        let logsDir = fm.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs", isDirectory: true)
        try? fm.createDirectory(at: logsDir, withIntermediateDirectories: true)
        let logURL = logsDir.appendingPathComponent("brain-tumbler-multiplayer.log")
        let entry = "\(ISO8601DateFormatter().string(from: Date())) \(line)\n"
        if let data = entry.data(using: .utf8) {
            if fm.fileExists(atPath: logURL.path), let handle = try? FileHandle(forWritingTo: logURL) {
                _ = try? handle.seekToEnd()
                try? handle.write(contentsOf: data)
                try? handle.close()
            } else {
                try? data.write(to: logURL)
            }
        }
    }

    @discardableResult
    public static func launch(appURL: URL, config: CoopLaunchConfig) throws -> Process {
        let origBinary = appURL.appendingPathComponent("Contents/MacOS/Psychonauts")
        guard FileManager.default.isExecutableFile(atPath: origBinary.path) else {
            throw NSError(
                domain: "BrainTumblerMultiplayer",
                code: 1,
                userInfo: [NSLocalizedDescriptionKey: "Could not find Psychonauts binary at \(origBinary.path). Install your GOG macOS Psychonauts.app first."]
            )
        }

        appendLauncherLog("Launching mode=\(config.mode) host=\(config.hostIP):\(config.port) start_level=\(config.startLevel) app=\(appURL.path)")
        let targetApp = try prepareInjectableAppURL(from: appURL)
        let binaryURL = targetApp.appendingPathComponent("Contents/MacOS/Psychonauts")
        guard let dylibURL = try stageInjectableDylib() else {
            throw NSError(
                domain: "BrainTumblerMultiplayer",
                code: 5,
                userInfo: [NSLocalizedDescriptionKey: "The multiplayer files are missing. Please reinstall Brain Tumbler."]
            )
        }
        appendLauncherLog("targetApp=\(targetApp.path) dylib=\(dylibURL.path)")

        let fm = FileManager.default
        let plSettings = BrainTumblerBridge.load()
        if plSettings.found {
            BrainTumblerBridge.applyProfileFixes(plSettings)
            appendLauncherLog("Applied Brain Tumbler fixes (hidpi=\(plSettings.macosDisableRetinaHiDPI), noSteamOverlay=\(plSettings.macosDisableSteamOverlay))")
        }

        let logsDir = fm.homeDirectoryForCurrentUser.appendingPathComponent("Library/Logs", isDirectory: true)
        try? fm.createDirectory(at: logsDir, withIntermediateDirectories: true)
        let logRole = (config.mode == "host" || config.mode == "client") ? config.mode : "standby"
        let gameLogURL = logsDir.appendingPathComponent("brain-tumbler-game-\(logRole).log")
        fm.createFile(atPath: gameLogURL.path, contents: nil)
        let gameLogHandle = try? FileHandle(forWritingTo: gameLogURL)
        defer { try? gameLogHandle?.close() }

        let proc = Process()
        proc.executableURL = binaryURL
        // Psychonauts opens its package and WorkResource paths relative to Contents (or Contents/Resources).
        let contentsURL = targetApp.appendingPathComponent("Contents", isDirectory: true)
        let resourcesURL = contentsURL.appendingPathComponent("Resources", isDirectory: true)
        if fm.fileExists(atPath: contentsURL.appendingPathComponent("WorkResource").path) ||
           fm.fileExists(atPath: contentsURL.appendingPathComponent("Psychonautsdata2.pkg").path) {
            proc.currentDirectoryURL = contentsURL
        } else if fm.fileExists(atPath: resourcesURL.appendingPathComponent("WorkResource").path) ||
                  fm.fileExists(atPath: resourcesURL.appendingPathComponent("Psychonautsdata2.pkg").path) {
            proc.currentDirectoryURL = resourcesURL
        } else {
            proc.currentDirectoryURL = contentsURL
        }
        var launchArgs = BrainTumblerBridge.readDisplayArgs()
        if plSettings.found {
            let extra = BrainTumblerBridge.parseExtraArgs(plSettings.extraArgs)
            launchArgs.append(contentsOf: extra)
        }
        if !launchArgs.isEmpty {
            proc.arguments = launchArgs
        }
        if let gameLogHandle {
            proc.standardOutput = gameLogHandle
            proc.standardError = gameLogHandle
        }

        func cleanEnv(_ raw: String, maxLen: Int) -> String {
            let filtered = raw.unicodeScalars.filter { $0.value >= 0x20 && $0.value != 0x7F }
            return String(String.UnicodeScalarView(filtered)).trimmingCharacters(in: .whitespaces).prefix(maxLen).description
        }
        var env = ProcessInfo.processInfo.environment
        if plSettings.found {
            env["BRAIN_TUMBLER_UNINVERT_CAMERA"] = plSettings.uninvertCamera ? "1" : "0"
            env["BRAIN_TUMBLER_DISABLE_SMART_CAMERA"] = plSettings.disableSmartCamera ? "1" : "0"
            if plSettings.macosDisableRetinaHiDPI {
                env["SDL_VIDEO_HIGHDPI_DISABLED"] = "1"
            }
            if plSettings.macosDisableSteamOverlay {
                env["SteamNoOverlayUIDrawing"] = "1"
            }
            if !plSettings.sdlControllerConfig.isEmpty {
                env["SDL_GAMECONTROLLERCONFIG"] = [env["SDL_GAMECONTROLLERCONFIG"] ?? "", plSettings.sdlControllerConfig]
                    .filter { !$0.isEmpty }.joined(separator: "\n")
            }
        }
        // "menu" opens the game's brain menu, with doors to host or join (docs/in-game-menu.md)
        env["BRAIN_TUMBLER_MODE"] = ["host", "client", "menu"].contains(config.mode) ? config.mode : "standby"
        env["BRAIN_TUMBLER_HOST"] = cleanEnv(config.hostIP, maxLen: 64)
        env["BRAIN_TUMBLER_PORT"] = String(config.port)
        let cleanPlayerName = cleanEnv(config.playerName, maxLen: 32)
        env["BRAIN_TUMBLER_NAME"] = cleanPlayerName.isEmpty ? "Raz" : cleanPlayerName
        env["BRAIN_TUMBLER_CHAR"] = cleanEnv(config.character, maxLen: 24)
        env["BRAIN_TUMBLER_GAMEMODE"] = cleanEnv(config.gamemode, maxLen: 24)
        env["BRAIN_TUMBLER_SKIP_INTRO"] = config.skipIntro ? "1" : "0"
        env["BRAIN_TUMBLER_KEEP_CUTSCENES"] = config.keepCutscenes ? "1" : "0"
        env["BRAIN_TUMBLER_START_LEVEL"] = cleanEnv(config.startLevel, maxLen: 16)
        env["BRAIN_TUMBLER_RELAY_HOST"] = cleanEnv(config.relayHost, maxLen: 64)
        env["BRAIN_TUMBLER_RELAY_PORT"] = String(config.relayPort)
        let allowedRoomChars = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")
        let safeRoomCode = String(config.roomCode.unicodeScalars.filter { allowedRoomChars.contains($0) }).prefix(32)
        env["BRAIN_TUMBLER_ROOM_CODE"] = String(safeRoomCode)
        env["BRAIN_TUMBLER_HOST_FINGERPRINT"] = String(config.hostFingerprint.filter { $0.isASCII && ($0.isLetter || $0.isNumber) }.prefix(16))
        env["BRAIN_TUMBLER_JOIN"] = String(config.joinInvite.filter { $0.isASCII && !$0.isNewline && $0 != "\0" }.prefix(NetworkUtils.maxInvite))
        env["BRAIN_TUMBLER_SERVER_NAME"] = cleanEnv(config.serverName, maxLen: 48).replacingOccurrences(of: "|", with: "-")
        env["BRAIN_TUMBLER_PASSWORD"] = cleanEnv(config.lobbyPassword, maxLen: 64)
        if config.relayOnly { env["BRAIN_TUMBLER_RELAY_ONLY"] = "1" }
        env["BRAIN_TUMBLER_PUBLIC"] = config.publicListing ? "1" : "0"
        env["BRAIN_TUMBLER_PLAY_ONLINE"] = config.playOnline ? "1" : "0"
        env["BRAIN_TUMBLER_UNLOCK_ALL_POWERS"] = config.unlockAllPowers ? "1" : "0"
        env["BRAIN_TUMBLER_UNLOCK_ALL_ITEMS"] = config.unlockAllItems ? "1" : "0"
        env["BRAIN_TUMBLER_HUB_PORTAL"] = config.hubWarpPortal ? "1" : "0"
        env["BRAIN_TUMBLER_SHOW_STORY_INTRO"] = config.showStoryIntro ? "1" : "0"
        env["BRAIN_TUMBLER_FREE_ROAM"] = config.freeRoamOverride ? "1" : "0"
        let allowedSlotChars = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyz0123456789_-")
        let safeSaveSlot = String(config.coopSaveSlot.lowercased().unicodeScalars.filter { allowedSlotChars.contains($0) }).prefix(24)
        env["BRAIN_TUMBLER_SAVE_SLOT"] = String(safeSaveSlot)
        env["BRAIN_TUMBLER_HIDE_TIME"] = String(max(5, min(120, config.hideTimeSec)))
        env["BRAIN_TUMBLER_ROUND_TIME"] = String(max(30, min(600, config.roundTimeSec)))
        env["BRAIN_TUMBLER_CAUGHT_SEEKERS"] = config.caughtJoinSeekers ? "1" : "0"
        env["BRAIN_TUMBLER_INITIAL_SEEKERS"] = String(max(1, min(3, config.initialSeekers)))
        env["BRAIN_TUMBLER_SEEKER_MAP"] = cleanEnv(config.seekerStartMap.isEmpty ? "CAMA" : config.seekerStartMap, maxLen: 16)
        env["BRAIN_TUMBLER_SCORE_GOAL"] = String(max(50, min(1000, config.scoreGoal)))
        env["BRAIN_TUMBLER_PLAYER_COLLISION"] = config.playerCollision ? "1" : "0"
        env["BRAIN_TUMBLER_FRIENDLY_FIRE"] = config.friendlyFire ? "1" : "0"
        env["BRAIN_TUMBLER_ENEMY_DAMAGE_PCT"] = String(max(0, min(400, config.enemyDamagePct)))
        env["BRAIN_TUMBLER_ENEMY_HEALTH_PCT"] = String(max(50, min(500, config.enemyHealthPct)))
        env["BRAIN_TUMBLER_ENEMY_SPEED_PCT"] = String(max(50, min(250, config.enemySpeedPct)))
        env["BRAIN_TUMBLER_GRAVITY_PCT"] = String(max(25, min(200, config.gravityPct)))
        env["BRAIN_TUMBLER_PLAYER_SPEED_PCT"] = String(max(50, min(250, config.playerSpeedPct)))
        env["BRAIN_TUMBLER_PLAYER_SCALE_PCT"] = String(max(50, min(175, config.playerScalePct)))
        env["BRAIN_TUMBLER_ONE_HIT_KO"] = config.oneHitKo ? "1" : "0"
        env["BRAIN_TUMBLER_REGENERATE_HEALTH"] = config.regenerateHealth ? "1" : "0"
        env["BRAIN_TUMBLER_UNLIMITED_LIVES"] = config.unlimitedLives ? "1" : "0"
        env["BRAIN_TUMBLER_UNLIMITED_AMMO"] = config.unlimitedAmmo ? "1" : "0"
        env["BRAIN_TUMBLER_FIX_KNOWN_BUGS"] = config.fixKnownBugs ? "1" : "0"
        // The game treats these as the player's choice when they're set, and otherwise uses the mode's
        // defaults (Free-Roam is peaceful). So only pass the ones that differ from normal.
        if !config.enemiesAttack { env["BRAIN_TUMBLER_ENEMIES_ATTACK"] = "0" }
        if !config.attackPassiveAnimals { env["BRAIN_TUMBLER_ATTACK_PASSIVE_ANIMALS"] = "0" }
        if config.peacefulAggressiveAnimals { env["BRAIN_TUMBLER_PEACEFUL_AGGRESSIVE_ANIMALS"] = "1" }
        // Give macOS OpenAL Soft generous voice/source headroom & CoreAudio streaming buffers
        // so streamed character voice lines never starve or cut off mid-sentence
        let supportDir = fm.urls(for: .applicationSupportDirectory, in: .userDomainMask).first!
            .appendingPathComponent("BrainTumblerMultiplayer", isDirectory: true)
        try? fm.createDirectory(at: supportDir, withIntermediateDirectories: true)
        let alsoftURL = supportDir.appendingPathComponent("alsoft.conf")
        let alsoftBody = "[general]\nsources = 1024\nperiods = 4\nperiod_size = 1024\n"
        try? alsoftBody.write(to: alsoftURL, atomically: true, encoding: .utf8)
        env["ALSOFT_CONF"] = alsoftURL.path
        env["BRAIN_TUMBLER_COOP_REVIVE"] = config.coopRevive ? "1" : "0"
        env["BRAIN_TUMBLER_SHARED_HEALING"] = config.sharedHealing ? "1" : "0"
        env["BRAIN_TUMBLER_SHOW_RADAR"] = config.showRadar ? "1" : "0"
        env["BRAIN_TUMBLER_COMPACT_HUD"] = config.compactHud ? "1" : "0"
        env["BRAIN_TUMBLER_DEDICATED_HOST"] = config.dedicatedHost ? "1" : "0"
        env["BRAIN_TUMBLER_DEDICATED_SERVER"] = config.dedicatedServer ? "1" : "0"
        env["BRAIN_TUMBLER_SERVER_FILE"] = config.serverFile
        env["BRAIN_TUMBLER_HOST_FILE"] = config.hostFile
        env["BRAIN_TUMBLER_SERVER_CONSOLE"] = "" // only brain-tumbler-server (Linux) uses a console folder
        if appURL.path.lowercased().contains("steamapps") {
            env["SteamAppId"] = "3830"
            env["SteamGameId"] = "3830"
        }
        if plSettings.found && !plSettings.graphicsEnv.isEmpty, let gfxDylib = plSettings.graphicsDylibPath {
            for (k, v) in plSettings.graphicsEnv {
                env[k] = v
            }
            env["DYLD_INSERT_LIBRARIES"] = "\(dylibURL.path):\(gfxDylib)"
        } else {
            env["DYLD_INSERT_LIBRARIES"] = dylibURL.path
        }
        proc.environment = env
        try proc.run()
        return proc
    }
}

public struct CoopSaveSlotOption: Identifiable, Hashable, Sendable {
    public let id: String
    public let label: String
    public let hasSave: Bool

    public init(id: String, label: String, hasSave: Bool) {
        self.id = id
        self.label = label
        self.hasSave = hasSave
    }
}

public enum CoopSaveBrowser {
    public static var savesDirectory: URL {
        FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Application Support/BrainTumblerMultiplayer/saves", isDirectory: true)
    }

    public static func listSlots(in dir: URL = savesDirectory) -> [CoopSaveSlotOption] {
        var out: [CoopSaveSlotOption] = [
            .init(id: "", label: "New Co-op Adventure (No Save Slot)", hasSave: false)
        ]
        let lvlMap = Dictionary(uniqueKeysWithValues: MultiplayerCatalog.startLevels.map { ($0.id, $0.displayName.components(separatedBy: " (").first ?? $0.id) })
        for idx in 1...3 {
            let sid = "slot\(idx)"
            let url = dir.appendingPathComponent("\(sid).save")
            if let text = try? String(contentsOf: url, encoding: .utf8) {
                let lines = text.split(separator: "\n", omittingEmptySubsequences: false).map(String.init)
                if lines.first?.trimmingCharacters(in: .whitespacesAndNewlines) == "BRAINTUMBLERSAVE1" {
                    var lastLevel = "CAMA"
                    var rank = 0
                    for line in lines.dropFirst().prefix(18) {
                        if line.hasPrefix("C|") || line.hasPrefix("E|") { break }
                        let parts = line.split(separator: "=", maxSplits: 1).map(String.init)
                        guard parts.count == 2 else { continue }
                        if parts[0] == "last_level" && !parts[1].isEmpty { lastLevel = parts[1].trimmingCharacters(in: .whitespacesAndNewlines) }
                        if parts[0] == "psi_rank" { rank = Int(parts[1].trimmingCharacters(in: .whitespacesAndNewlines)) ?? 0 }
                    }
                    let friendly = lvlMap[lastLevel] ?? lastLevel
                    out.append(.init(id: sid, label: "Slot \(idx) - \(friendly) (Rank \(rank))", hasSave: true))
                    continue
                }
            }
            out.append(.init(id: sid, label: "Slot \(idx) - New Save", hasSave: false))
        }
        return out
    }

    public static func deleteSlot(_ slotID: String, in dir: URL = savesDirectory) -> Bool {
        let allowed = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyz0123456789_-")
        let safeID = String(slotID.lowercased().unicodeScalars.filter { allowed.contains($0) }).prefix(24)
        guard !safeID.isEmpty else { return false }
        let url = dir.appendingPathComponent("\(safeID).save")
        guard FileManager.default.fileExists(atPath: url.path) else { return false }
        return (try? FileManager.default.removeItem(at: url)) != nil
    }
}

private let BUNDLED_NAMES = "nigger\nniggers\nnigga\nniggas\nfaggot\nfaggots\nkike\nchink\nspic\ntranny\nretard\nretarded\nwhite power\nwhite supremacy\nheil hitler\nsieg heil\ngas the jews\nkill all jews\nneo nazi\nkill yourself\nkillyourself\ngo die\nkys\ni will kill you\ni will rape you\nrape\nrapist\ndox you\nswat you\nfuck\nfucker\nfucking\nmotherfucker\nshit\nbullshit\nshithead\nasshole\nbitch\ncunt\ndickhead\ncock\npussy\nblowjob\nporn\npornhub\nhentai\nchild porn\nsend nudes\nbrain tumbler staff\nbrain tumbler admin\nofficial brain tumbler\nsteam support\nsend password\nfree steam keys\nnig ger\nn i g g e r\nnigg er\nnigguh\nnig guh\nfag got\nf a g g o t\nfa ggot\nwhite p o w e r\ns i e g heil"
public final class CommunityWordFilter: @unchecked Sendable {
    public static let defaultWordlistURL = URL(
        string: "https://raw.githubusercontent.com/coreydwillis/brain-tumbler/main/moderation/blocked-names.txt"
    )!
    private static let cacheTTL: TimeInterval = 7 * 24 * 3600
    private static let maxBytes = 512 * 1024

    private let lock = NSLock()
    private var singleWords: Set<String> = []
    private var phrases: [String] = []
    private let cacheURL: URL

    public init() {
        let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first!
            .appendingPathComponent("BrainTumblerMultiplayer", isDirectory: true)
        self.cacheURL = support.appendingPathComponent("names_v1.txt")
        loadFromText(BUNDLED_NAMES)
        loadCached()
    }

    public static func validPublicName(_ raw: String, limit: Int) -> Bool {
        guard raw.utf8.count <= limit else { return false }
        return raw.unicodeScalars.allSatisfy { scalar in
            let cp = scalar.value
            return cp >= 0x20 && !(0x7f...0x9f).contains(cp) && cp != 0x7c &&
                cp != 0xad && cp != 0x61c && cp != 0xfeff &&
                !(0x200b...0x200f).contains(cp) && !(0x2028...0x202e).contains(cp) &&
                !(0x2060...0x206f).contains(cp) && !(0xe0000...0xe007f).contains(cp) &&
                !(0xfdd0...0xfdef).contains(cp) && (cp & 0xffff) < 0xfffe
        }
    }

    public static func normalize(_ raw: String) -> String {
        let map: [Character: Character] = [
            "@": "a", "4": "a", "3": "e", "1": "i",
            "0": "o", "$": "s", "5": "s", "7": "t",
        ]
        var out = ""
        var prevSpace = true
        let narrow = String(String.UnicodeScalarView(raw.unicodeScalars.map { scalar in
            (0xff01...0xff5e).contains(scalar.value) ? UnicodeScalar(scalar.value - 0xfee0)! : scalar
        }))
        for ch in narrow.lowercased() {
            let m = map[ch] ?? ch
            if (m >= "a" && m <= "z") || (m >= "0" && m <= "9") {
                out.append(m)
                prevSpace = false
            } else if !prevSpace {
                out.append(" ")
                prevSpace = true
            }
        }
        return out.trimmingCharacters(in: .whitespaces)
    }

    @discardableResult
    public func loadFromText(_ text: String) -> Int {
        var words: Set<String> = []
        var phr: [String] = []
        for rawLine in text.split(whereSeparator: \.isNewline) {
            if words.count + phr.count >= 20_000 { break }
            let trimmed = rawLine.trimmingCharacters(in: .whitespaces)
            if trimmed.isEmpty || trimmed.hasPrefix("#") { continue }
            let norm = Self.normalize(trimmed)
            if norm.count < 2 { continue }
            if norm.contains(" ") { phr.append(norm) } else { words.insert(norm) }
        }
        guard !words.isEmpty || !phr.isEmpty else { return 0 }
        lock.lock()
        singleWords = words
        phrases = phr
        let total = words.count + phr.count
        lock.unlock()
        return total
    }

    public func loadCached() {
        if let text = try? String(contentsOf: cacheURL, encoding: .utf8) {
            _ = loadFromText(text)
        }
    }

    public func refreshInBackground() {
        if let attrs = try? FileManager.default.attributesOfItem(atPath: cacheURL.path),
           let mdate = attrs[.modificationDate] as? Date,
           Date().timeIntervalSince(mdate) < Self.cacheTTL {
            return
        }
        let url = Self.defaultWordlistURL
        guard url.scheme == "https", url.host?.lowercased() == "raw.githubusercontent.com" else { return }
        Task.detached { [weak self] in
            guard let self else { return }
            var req = URLRequest(url: url)
            req.timeoutInterval = 8
            if let (data, resp) = try? await URLSession.shared.data(for: req),
               let http = resp as? HTTPURLResponse, http.statusCode == 200,
               data.count <= Self.maxBytes,
               let text = String(data: data, encoding: .utf8),
               self.loadFromText(text) > 0 {
                try? FileManager.default.createDirectory(at: self.cacheURL.deletingLastPathComponent(), withIntermediateDirectories: true)
                try? data.write(to: self.cacheURL, options: .atomic)
            }
        }
    }

    public func containsBlocked(_ candidate: String) -> Bool {
        let norm = Self.normalize(candidate)
        guard !norm.isEmpty else { return false }
        lock.lock()
        let words = singleWords
        let phr = phrases
        lock.unlock()
        guard !words.isEmpty || !phr.isEmpty else { return false }

        let padded = " \(norm) "
        for p in phr {
            if padded.contains(" \(p) ") { return true }
        }
        for tok in norm.split(separator: " ") {
            if words.contains(String(tok)) { return true }
        }
        let compact = norm.replacingOccurrences(of: " ", with: "")
        if compact.count >= 4 && words.contains(compact) { return true }
        return false
    }
}

/// Reads and applies settings & modernization fixes from Brain Tumbler if installed on macOS.
public struct BrainTumblerSettings: Sendable {
    public let found: Bool
    public let gameDir: String
    public let extraArgs: String
    public let uninvertCamera: Bool
    public let disableSmartCamera: Bool
    public let fixControllerSpin: Bool
    public let macosDisableRetinaHiDPI: Bool
    public let macosDisableSteamOverlay: Bool
    public let graphicsEnv: [String: String]
    public let graphicsDylibPath: String?
    /// SDL button mappings for controllers, with the launcher's A/B and X/Y swap
    public let sdlControllerConfig: String
}

public enum BrainTumblerBridge {
    public static func configURL() -> URL {
        FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Application Support/BrainTumbler/config.json")
    }

    public static func load() -> BrainTumblerSettings {
        let url = configURL()
        guard let data = try? Data(contentsOf: url),
              let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else {
            return BrainTumblerSettings(
                found: false, gameDir: "", extraArgs: "",
                uninvertCamera: true, disableSmartCamera: false, fixControllerSpin: true,
                macosDisableRetinaHiDPI: true, macosDisableSteamOverlay: true,
                graphicsEnv: [:], graphicsDylibPath: nil, sdlControllerConfig: ""
            )
        }
        let fixes = (json["fixes"] as? [String: Any]) ?? [:]
        var gfxEnv = parseEnhancedGraphicsEnv(json["enhanced_graphics"] as? [String: Any])
        if let controls = json["controls"] as? [String: Any], (controls["auto_level_camera_pitch"] as? Bool) != true {
            gfxEnv["PSY_CAM_NO_AUTO_LEVEL"] = "1" // the graphics library holds the camera's pitch too
        }
        let gfxDylib = gfxEnv.isEmpty ? nil : findMacGraphicsDylib()
        return BrainTumblerSettings(
            found: true,
            gameDir: (json["game_dir"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines),
            extraArgs: (json["extra_args"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines),
            uninvertCamera: (fixes["uninvert_camera"] as? Bool) ?? true,
            disableSmartCamera: (fixes["disable_smart_camera"] as? Bool) ?? false,
            fixControllerSpin: (fixes["fix_controller_spin"] as? Bool) ?? true,
            macosDisableRetinaHiDPI: (fixes["macos_disable_retina_hidpi"] as? Bool) ?? true,
            macosDisableSteamOverlay: (fixes["macos_disable_steam_overlay"] as? Bool) ?? true,
            graphicsEnv: gfxEnv,
            graphicsDylibPath: gfxDylib,
            sdlControllerConfig: json["sdl_controller_config"] as? String ?? ""
        )
    }

    public static func findMacGraphicsDylib() -> String? {
        let fm = FileManager.default
        let home = fm.homeDirectoryForCurrentUser
        let candidates = [
            // This app is in Brain Tumbler.app/Contents/Helpers
            Bundle.main.bundleURL.deletingLastPathComponent().deletingLastPathComponent()
                .appendingPathComponent("Resources/libpsygraphics.dylib"),
            home.appendingPathComponent("Library/Application Support/BrainTumbler/libpsygraphics.dylib"),
            URL(fileURLWithPath: "/Applications/Brain Tumbler.app/Contents/Resources/libpsygraphics.dylib"),
            home.appendingPathComponent("Applications/Brain Tumbler.app/Contents/Resources/libpsygraphics.dylib"),
        ]
        for url in candidates {
            if fm.fileExists(atPath: url.path) {
                return url.path
            }
        }
        return nil
    }

    public static func parseEnhancedGraphicsEnv(_ raw: [String: Any]?) -> [String: String] {
        guard let raw else { return [:] }
        let lodRaw = (raw["lod_mode"] as? String ?? "default").lowercased()
        let lod = ["default", "extended", "ultra", "max"].contains(lodRaw) ? lodRaw : "default"
        let fogRaw = (raw["fog_mode"] as? String ?? "default").lowercased()
        let fog = ["default", "far", "minimal", "off"].contains(fogRaw) ? fogRaw : "default"
        let drawDist = min(4.0, max(1.0, (raw["draw_distance_scale"] as? NSNumber)?.doubleValue ?? 1.0))
        let afRaw = (raw["anisotropic_filtering"] as? NSNumber)?.intValue ?? 0
        let af = [0, 2, 4, 8, 16].contains(afRaw) ? afRaw : 0
        let msaaRaw = (raw["msaa_samples"] as? NSNumber)?.intValue ?? 0
        let msaa = [0, 2, 4, 8].contains(msaaRaw) ? msaaRaw : 0
        let mipBias = min(0.0, max(-2.0, (raw["texture_lod_bias"] as? NSNumber)?.doubleValue ?? 0.0))
        let fovRaw = (raw["fov_override"] as? NSNumber)?.intValue ?? 0
        let fov = fovRaw == 0 ? 0 : min(120, max(60, fovRaw))
        let hudScale = min(1.0, max(0.5, (raw["hud_scale"] as? NSNumber)?.doubleValue ?? 1.0))
        let hudAspect = (raw["hud_fix_aspect"] as? Bool) ?? false
        let blurRaw = (raw["blur_quality"] as? NSNumber)?.intValue ?? 1
        let blurQ = [1, 2, 4, 8].contains(blurRaw) ? blurRaw : 1
        let shadowResRaw = (raw["shadow_resolution"] as? NSNumber)?.intValue ?? 1
        let shadowRes = [1, 2, 4, 8].contains(shadowResRaw) ? shadowResRaw : 1
        let shadowDist = min(10.0, max(1.0, (raw["shadow_distance_scale"] as? NSNumber)?.doubleValue ?? 1.0))
        let a2c = (raw["alpha_to_coverage"] as? Bool) ?? false
        let trilinear = (raw["trilinear_filtering"] as? Bool) ?? false
        let noBloom = (raw["disable_bloom"] as? Bool) ?? false
        let noMotionBlur = (raw["disable_motion_blur"] as? Bool) ?? false
        let noVolFog = (raw["disable_volume_fog"] as? Bool) ?? false
        let noDistort = (raw["disable_screen_distortion"] as? Bool) ?? false

        let isDefault = (
            lod == "default" && abs(drawDist - 1.0) < 0.001 && fog == "default" &&
            af == 0 && msaa == 0 && abs(mipBias) < 0.001 && fov == 0 &&
            abs(hudScale - 1.0) < 0.001 && !hudAspect && blurQ == 1 &&
            shadowRes == 1 && abs(shadowDist - 1.0) < 0.001 && !a2c &&
            !trilinear && !noBloom && !noMotionBlur && !noVolFog && !noDistort
        )
        if isDefault { return [:] }
        return [
            "PSY_GFX_LOD": lod,
            "PSY_GFX_DRAW_DIST": String(format: "%.2f", drawDist),
            "PSY_GFX_FOG": fog,
            "PSY_GFX_AF": String(af),
            "PSY_GFX_MSAA": String(msaa),
            "PSY_GFX_MIP_BIAS": String(format: "%.2f", mipBias),
            "PSY_GFX_FOV": String(fov),
            "PSY_GFX_HUD_SCALE": String(format: "%.2f", hudScale),
            "PSY_GFX_HUD_ASPECT": hudAspect ? "1" : "0",
            "PSY_GFX_BLUR_QUALITY": String(blurQ),
            "PSY_GFX_SHADOW_RES": String(shadowRes),
            "PSY_GFX_SHADOW_DIST": String(format: "%.2f", shadowDist),
            "PSY_GFX_ALPHA_TO_COV": a2c ? "1" : "0",
            "PSY_GFX_TRILINEAR": trilinear ? "1" : "0",
            "PSY_GFX_NO_BLOOM": noBloom ? "1" : "0",
            "PSY_GFX_NO_MOTION_BLUR": noMotionBlur ? "1" : "0",
            "PSY_GFX_NO_VOLUME_FOG": noVolFog ? "1" : "0",
            "PSY_GFX_NO_DISTORTION": noDistort ? "1" : "0",
        ]
    }

    public static func parseExtraArgs(_ raw: String) -> [String] {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return [] }
        var args: [String] = []
        var cur = ""
        var inQuote: Character? = nil
        var escaped = false
        for ch in trimmed {
            if escaped {
                cur.append(ch)
                escaped = false
                continue
            }
            if ch == "\\" && inQuote != "'" {
                escaped = true
                continue
            }
            if let q = inQuote {
                if ch == q {
                    inQuote = nil
                } else {
                    cur.append(ch)
                }
            } else if ch == "\"" || ch == "'" {
                inQuote = ch
            } else if ch.isWhitespace {
                if !cur.isEmpty {
                    args.append(cur)
                    cur = ""
                }
            } else {
                cur.append(ch)
            }
        }
        if !cur.isEmpty {
            args.append(cur)
        }
        return args
    }

    public static func readDisplayArgs() -> [String] {
        let iniURL = FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Application Support/Psychonauts/DisplaySettings.ini")
        guard let raw = try? String(contentsOf: iniURL, encoding: .utf8) else {
            return []
        }
        var width: Int? = nil
        var height: Int? = nil
        var fullscreen = false
        for line in raw.components(separatedBy: .newlines) {
            let trimmed = line.trimmingCharacters(in: .whitespaces)
            guard !trimmed.isEmpty, !trimmed.hasPrefix(";"), !trimmed.hasPrefix("#"),
                  let eq = trimmed.firstIndex(of: "=") else { continue }
            let k = trimmed[..<eq].trimmingCharacters(in: .whitespaces).lowercased()
            let v = trimmed[trimmed.index(after: eq)...].trimmingCharacters(in: .whitespaces).lowercased()
            if k == "screenwidth", let n = Int(v), n >= 640 { width = n }
            else if k == "screenheight", let n = Int(v), n >= 480 { height = n }
            else if k == "fullscreen" { fullscreen = (v == "true" || v == "1" || v == "yes") }
        }
        var args: [String] = []
        if let w = width, let h = height {
            args.append(contentsOf: ["-width", String(w), "-height", String(h)])
        }
        if fullscreen {
            args.append("-fullscreen")
        }
        return args
    }

    public static func applyProfileFixes(_ settings: BrainTumblerSettings) {
        guard settings.found else { return }
        let profilesDir = FileManager.default.homeDirectoryForCurrentUser
            .appendingPathComponent("Library/Application Support/Psychonauts/Profiles", isDirectory: true)
        guard let enumerator = FileManager.default.enumerator(at: profilesDir, includingPropertiesForKeys: nil) else {
            return
        }
        for case let fileURL as URL in enumerator where fileURL.pathExtension.lowercased() == "ini" {
            patchProfileINI(at: fileURL, settings: settings)
        }
    }

    private static func patchProfileINI(at url: URL, settings: BrainTumblerSettings) {
        let raw: String
        if let utf8 = try? String(contentsOf: url, encoding: .utf8) {
            raw = utf8
        } else if let latin1 = try? String(contentsOf: url, encoding: .isoLatin1) {
            raw = latin1
        } else {
            return
        }
        var globalUpdates: [String: String] = [:]
        if settings.uninvertCamera {
            // In Psychonauts (2005), true = modern uninverted 3rd-person camera; InvertFPCam=false = normal 1st-person
            globalUpdates["InvertCamVert"] = "true"
            globalUpdates["InvertCamHoriz"] = "true"
            globalUpdates["InvertFPCam"] = "false"
        }
        if settings.disableSmartCamera {
            globalUpdates["SmartCamera"] = "false"
        }
        var inputUpdates: [String: String] = [:]
        if settings.fixControllerSpin {
            inputUpdates["LookUp_Alt"] = "JoyRotY"
            inputUpdates["LookDown_Alt"] = "JoyRotY"
            inputUpdates["LookLeft_Alt"] = "JoyRotX"
            inputUpdates["LookRight_Alt"] = "JoyRotX"
        }
        guard !globalUpdates.isEmpty || !inputUpdates.isEmpty else { return }

        let newline = raw.contains("\r\n") ? "\r\n" : "\n"
        let lines = raw.replacingOccurrences(of: "\r\n", with: "\n")
            .split(separator: "\n", omittingEmptySubsequences: false)
            .map(String.init)
        var out: [String] = []
        var section = ""
        var appliedGlobal: Set<String> = []
        var appliedInput: Set<String> = []

        func flush(_ sec: String) {
            let targets = (sec == "global") ? globalUpdates : (sec == "input" ? inputUpdates : [:])
            guard !targets.isEmpty else { return }
            let done = (sec == "global") ? appliedGlobal : appliedInput
            for (k, v) in targets.sorted(by: { $0.key < $1.key }) where !done.contains(k.lowercased()) {
                out.append("\(k)=\(v)")
                if sec == "global" { appliedGlobal.insert(k.lowercased()) }
                else { appliedInput.insert(k.lowercased()) }
            }
        }

        for line in lines {
            let t = line.trimmingCharacters(in: .whitespaces)
            if t.hasPrefix("[") && t.hasSuffix("]") {
                flush(section)
                section = String(t.dropFirst().dropLast()).trimmingCharacters(in: .whitespaces).lowercased()
                out.append(line)
                continue
            }
            if (section == "global" || section == "input"), let eq = line.firstIndex(of: "="), !t.hasPrefix("#"), !t.hasPrefix(";") {
                let kLow = String(line[..<eq]).trimmingCharacters(in: .whitespaces).lowercased()
                let targets = (section == "global") ? globalUpdates : inputUpdates
                if let match = targets.first(where: { $0.key.lowercased() == kLow }) {
                    out.append("\(match.key)=\(match.value)")
                    if section == "global" { appliedGlobal.insert(kLow) }
                    else { appliedInput.insert(kLow) }
                    continue
                }
            }
            out.append(line)
        }
        flush(section)
        let remGlobal = globalUpdates.filter { !appliedGlobal.contains($0.key.lowercased()) }
        if !remGlobal.isEmpty {
            out.append("[Global]")
            for (k, v) in remGlobal.sorted(by: { $0.key < $1.key }) { out.append("\(k)=\(v)") }
        }
        let remInput = inputUpdates.filter { !appliedInput.contains($0.key.lowercased()) }
        if !remInput.isEmpty {
            out.append("[Input]")
            for (k, v) in remInput.sorted(by: { $0.key < $1.key }) { out.append("\(k)=\(v)") }
        }
        let updated = out.joined(separator: newline)
        if updated != raw {
            try? updated.write(to: url, atomically: true, encoding: .utf8)
        }
    }
}
