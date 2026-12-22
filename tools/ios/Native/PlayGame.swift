import AppIntents
import Foundation

@available(iOS 16.0, *)
struct FullDexGameEntity: AppEntity {
    static let typeDisplayRepresentation: TypeDisplayRepresentation = "FullDex Game"
    static let defaultQuery = FullDexGameQuery()

    let id: String
    let title: String

    init(_ game: FullDexShortcutGame) {
        id = game.id
        title = game.title
    }

    var displayRepresentation: DisplayRepresentation { DisplayRepresentation(title: "\(title)") }
}

@available(iOS 16.0, *)
struct FullDexGameQuery: EntityStringQuery {
    func suggestedEntities() async throws -> [FullDexGameEntity] {
        try FullDexShortcutCatalog.load().games.map(FullDexGameEntity.init)
    }

    func entities(matching string: String) async throws -> [FullDexGameEntity] {
        let games = try await suggestedEntities()
        return string.isEmpty ? games : games.filter { $0.title.localizedStandardContains(string) }
    }

    func entities(for identifiers: [String]) async throws -> [FullDexGameEntity] {
        let games = try await suggestedEntities()
        let byID = Dictionary(uniqueKeysWithValues: games.map { ($0.id, $0) })
        return identifiers.compactMap { byID[$0] }
    }
}

@available(iOS 16.0, *)
enum FullDexLaunchMode: String, AppEnum {
    case native
    case emulator

    static let typeDisplayRepresentation: TypeDisplayRepresentation = "Launch Mode"
    static let caseDisplayRepresentations: [Self: DisplayRepresentation] = [
        .native: "Native",
        .emulator: "Emulator",
    ]
}

@available(iOS 16.0, *)
struct PlayGameIntent: AppIntent {
    static let title: LocalizedStringResource = "Play Game"
    static let description = IntentDescription("Open a game from your FullDex library.")
    static let openAppWhenRun = true

    @Parameter(title: "Game")
    var game: FullDexGameEntity

    @Parameter(title: "Mode")
    var mode: FullDexLaunchMode?

    static var parameterSummary: some ParameterSummary {
        Summary("Play \(\.$game) using \(\.$mode)")
    }

    func perform() async throws -> some IntentResult {
        // A saved selection can outlive an import, rename, or library rescan.
        let selected = try FullDexShortcutCatalog.load().requireGame(withID: game.id)
        var link = selected.link
        if let mode { link += "&mode=\(mode.rawValue)" }
        guard link.withCString({ FullDexRequestGame($0) }) else {
            throw FullDexShortcutError.launcherBusy
        }
        return .result()
    }
}

@available(iOS 16.0, *)
struct FullDexAppShortcuts: AppShortcutsProvider {
    static var appShortcuts: [AppShortcut] {
        AppShortcut(
            intent: PlayGameIntent(),
            phrases: ["Play a game in \(.applicationName)"],
            shortTitle: "Play Game",
            systemImageName: "gamecontroller"
        )
    }
}

// Called after the standalone launcher publishes a changed catalog.
@_cdecl("FullDexRefreshShortcuts")
func refreshFullDexShortcuts() {
    if #available(iOS 16.0, *) {
        Task {
            FullDexAppShortcuts.updateAppShortcutParameters()
        }
    }
}
