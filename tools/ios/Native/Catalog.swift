import Foundation

struct FullDexShortcutGame: Sendable {
    let id: String
    let title: String
    let link: String
}

enum FullDexShortcutError: LocalizedError {
    case invalidCatalog
    case missingGame
    case launcherBusy

    var errorDescription: String? {
        switch self {
        case .invalidCatalog:
            return "FullDex could not read its game list. Open FullDex so it can refresh the library."
        case .missingGame:
            return "This game is no longer in the FullDex library. Open FullDex to refresh the list, then choose the game again."
        case .launcherBusy:
            return "Return to the FullDex game list and try the shortcut again."
        }
    }
}

struct FullDexShortcutCatalog {
    private static let linkPrefix = "fulldex://play?id="
    private static let byteLimit = 2 * 1024 * 1024
    let games: [FullDexShortcutGame]

    static var currentFile: URL {
        // The launcher publishes the catalog under the same HOME it uses for ROMs and saves.
        let home = getenv("HOME").map { String(cString: $0) } ?? NSHomeDirectory()
        return URL(fileURLWithPath: home, isDirectory: true)
            .appendingPathComponent("Documents", isDirectory: true)
            .appendingPathComponent("FullDex Shortcuts", isDirectory: true)
            .appendingPathComponent("FullDex-Games.json", isDirectory: false)
    }

    static func load(from file: URL = currentFile) throws -> Self {
        do {
            // A launcher rescan atomically replaces the file. Each read sees one catalog.
            let handle = try FileHandle(forReadingFrom: file)
            defer { try? handle.close() }
            let data = try handle.read(upToCount: byteLimit + 1) ?? Data()
            return try parse(data)
        } catch let error as CocoaError where error.code == .fileReadNoSuchFile || error.code == .fileNoSuchFile {
            // No catalog exists until the launcher has scanned the library for the first time.
            return Self(games: [])
        } catch {
            throw FullDexShortcutError.invalidCatalog
        }
    }

    static func parse(_ data: Data) throws -> Self {
        guard data.count <= byteLimit,
              let entries = try? JSONDecoder().decode([String: String].self, from: data)
        else { throw FullDexShortcutError.invalidCatalog }

        let encodedLinkLength = ((linkPrefix.utf8.count + 16 + 2) / 3) * 4
        var seen = Set<String>()
        let games = try entries.map { title, encodedLink in
            guard !title.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty,
                  encodedLink.utf8.count == encodedLinkLength,
                  let bytes = Data(base64Encoded: encodedLink),
                  bytes.base64EncodedString() == encodedLink,
                  let link = String(data: bytes, encoding: .utf8),
                  link.hasPrefix(linkPrefix)
            else { throw FullDexShortcutError.invalidCatalog }

            let id = String(link.dropFirst(linkPrefix.count))
            guard id.utf8.count == 16,
                  id.utf8.allSatisfy({ (48...57).contains($0) || (97...102).contains($0) }),
                  seen.insert(id).inserted
            else { throw FullDexShortcutError.invalidCatalog }

            return FullDexShortcutGame(id: id, title: title, link: link)
        }.sorted {
            let order = $0.title.localizedStandardCompare($1.title)
            return order == .orderedSame ? $0.id < $1.id : order == .orderedAscending
        }
        return Self(games: games)
    }

    func requireGame(withID id: String) throws -> FullDexShortcutGame {
        guard let game = games.first(where: { $0.id == id }) else {
            throw FullDexShortcutError.missingGame
        }
        return game
    }
}
