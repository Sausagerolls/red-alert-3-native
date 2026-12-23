import Foundation

enum Target: String, CaseIterable, Identifiable {
    case ios, android, mac
    var id: String { rawValue }
    var label: String {
        switch self {
        case .ios: "iPhone or iPad"
        case .android: "Android"
        case .mac: "This Mac"
        }
    }
}

/// What the player wants to install.
enum Title: String, CaseIterable, Identifiable {
    case redAlert3 = "redalert3", uprising, both
    var id: String { rawValue }
    var label: String {
        switch self {
        case .redAlert3: "Red Alert 3"
        case .uprising: "Uprising"
        case .both: "Both"
        }
    }
    var games: [Game] { self == .both ? Game.allCases : [self == .uprising ? .uprising : .redAlert3] }
}

enum Game: String, CaseIterable {
    case redAlert3 = "redalert3", uprising
    /// The name of the installed app
    var name: String { self == .uprising ? "Red Alert 3 Uprising" : "Red Alert 3" }
    var program: String { self == .uprising ? "Data/ra3ep1_1.0.game" : "Data/ra3_1.12.game" }
    var steamFolder: String { self == .uprising ? "Command and Conquer Red Alert 3 Uprising" : "Command and Conquer Red Alert 3" }
    var bundle: String { "io.github.sausagerolls.redalert3" + (self == .uprising ? ".uprising" : "") }
    /// Each game is an app of its own, so it needs its own app ID.
    func appID(from base: String) -> String { base.isEmpty || self == .redAlert3 ? base : base + ".uprising" }
}

/// One line of `ra3.sh doctor` or `ra3.sh files`.
struct Requirement: Identifiable, Equatable {
    let id: String
    let name: String
    let detail: String
    let isInstalled: Bool
    /// "auto", "settings", a web address, or nothing
    let fix: String
    /// Set when the list covers both games
    var game: Game? = nil
    var fixID: String { game == nil ? id : String(id.dropFirst(game!.rawValue.count + 1)) }

    func belonging(to game: Game) -> Requirement {
        Requirement(id: game.rawValue + "." + id, name: name.hasPrefix(Game.redAlert3.name) ? name : "\(name) (\(Title(rawValue: game.rawValue)!.label))", detail: detail, isInstalled: isInstalled, fix: fix, game: game)
    }

    var link: URL? { isInstalled ? nil : URL(string: fix).flatMap { $0.scheme == "https" ? $0 : nil } }

    static func parse(_ output: String) -> [Requirement] {
        output.split(separator: "\n").compactMap { line in
            let f = line.split(separator: "|", omittingEmptySubsequences: false).map(String.init)
            guard f.count == 5, f[0] == "OK" || f[0] == "MISSING" else { return nil }
            return Requirement(id: f[1], name: f[2], detail: f[3], isInstalled: f[0] == "OK", fix: f[4])
        }
    }
}

/// An `id|name` line of `ra3.sh devices` or `ra3.sh teams`.
struct Choice: Identifiable, Hashable {
    let id: String
    let name: String

    static func parse(_ output: String) -> [Choice] {
        output.split(separator: "\n").compactMap { line in
            let f = line.split(separator: "|", maxSplits: 1).map(String.init)
            return f.count == 2 ? Choice(id: f[0], name: f[1]) : nil
        }
    }
}

enum GameFolder {
    /// The folder of a game: the chosen one, or one up to four levels below it, such as a Steam library or a whole drive.
    static func find(_ game: Game, in root: URL) -> URL? {
        let manager = FileManager.default
        var level = [root]
        if root.lastPathComponent.lowercased() == "data" { level.append(root.deletingLastPathComponent()) }
        for _ in 0...4 {
            for folder in level where manager.fileExists(atPath: folder.appendingPathComponent(game.program).path) { return folder }
            level = level.flatMap { folder in
                ((try? manager.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey], options: [.skipsHiddenFiles, .skipsPackageDescendants])) ?? [])
                    .filter { (try? $0.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true }
            }.sorted { $0.path < $1.path }
        }
        return nil
    }

    /// Where Steam puts a game on a Mac: in a CrossOver bottle, or in a library on another drive.
    static func usual(_ game: Game) -> URL? {
        let manager = FileManager.default
        let name = "steamapps/common/" + game.steamFolder
        func inside(_ path: String) -> [String] { ((try? manager.contentsOfDirectory(atPath: path)) ?? []).map { path + "/" + $0 } }
        let bottles = inside(NSHomeDirectory() + "/Library/Application Support/CrossOver/Bottles").map { $0 + "/drive_c/Program Files (x86)/Steam" }
        let drives = inside("/Volumes").flatMap { [$0 + "/SteamLibrary", $0 + "/Steam"] }
        return (bottles + drives).map { URL(fileURLWithPath: $0 + "/" + name) }.first { manager.fileExists(atPath: $0.appendingPathComponent(game.program).path) }
    }
}
