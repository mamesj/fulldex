// Compile with Catalog.swift and pass the file written by tests/test_ios_shortcuts.mm.
import Foundation

@main
enum VerifyFullDexCatalog {
    static func main() throws {
        precondition(CommandLine.arguments.count == 2, "Expected the guest catalog fixture path.")
        let fixture = URL(fileURLWithPath: CommandLine.arguments[1])
        let absent = fixture.deletingLastPathComponent().appendingPathComponent(UUID().uuidString)
        let beforeFirstScan = try FullDexShortcutCatalog.load(from: absent)
        precondition(beforeFirstScan.games.isEmpty)
        let catalog = try FullDexShortcutCatalog.load(from: fixture)
        precondition(catalog.games.count == 3)
        precondition(catalog.games.filter { $0.title.hasPrefix("Étoile \"Gold\" · ") }.count == 2)
        precondition(catalog.games.contains { $0.title == "Silver" })
        precondition(Set(catalog.games.map(\.id)).count == 3)

        let entries = try JSONDecoder().decode([String: String].self, from: Data(contentsOf: fixture))
        for game in catalog.games {
            // The producer checks these same links through FullDex's launcher resolver.
            precondition(Data(game.link.utf8).base64EncodedString() == entries[game.title])
        }

        let picked = catalog.games.first { $0.title == "Silver" }!
        let renamed = try JSONEncoder().encode(["My silver": entries[picked.title]!])
        let afterRename = try FullDexShortcutCatalog.parse(renamed).requireGame(withID: picked.id)
        precondition(afterRename.title == "My silver" && afterRename.link == picked.link)

        let afterRemoval = try FullDexShortcutCatalog.parse(Data("{}".utf8))
        precondition(afterRemoval.games.isEmpty)
        do {
            _ = try afterRemoval.requireGame(withID: picked.id)
            preconditionFailure("A removed game must not resolve.")
        } catch FullDexShortcutError.missingGame {
        }

        let malformed = try JSONEncoder().encode(["Bad": Data("file:///roms/test.nds".utf8).base64EncodedString()])
        precondition((try? FullDexShortcutCatalog.parse(malformed)) == nil)
        print("FullDex native Shortcuts catalog preserves exact links and rejects stale selections.")
    }
}
