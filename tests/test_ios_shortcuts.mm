// Foundation CLI test. Exercise the same JSON and file writer as the iPad guest.
#import <Foundation/Foundation.h>
#include "ios_shortcuts.h"
#include "ios_intent_bridge.h"
#include <cassert>
#include <set>

static int refreshes;
extern "C" void FullDexRefreshShortcuts(void) { ++refreshes; }

int main(int argc, char **argv)
{
    @autoreleasepool {
        assert(argc == 2);
        const std::string root = "/sample/private/roms";
        Launcher::Game one;
        one.rom = root + "/A/Original.nds";
        one.known = true;
        one.code = "IPKE";
        one.customName = "Étoile \"Gold\"";
        auto two = one;
        two.rom = root + "/B/Original.nds";
        two.hack = true;
        auto other = one;
        other.rom = root + "/Silver.nds";
        other.code = "IPGE";
        other.customName = "Silver";
        std::vector<Launcher::Game> games{one, two, other};
        for (int i = 0; i < 7; ++i)
        {
            auto bad = one;
            bad.rom += std::to_string(i);
            if (i == 0) bad.hidden = true;
            if (i == 1) bad.problem = "broken";
            if (i == 2) bad.known = false;
            if (i == 3) bad.comingSoon = true;
            if (i == 4) bad.rom.clear();
            if (i == 5) bad.addRom = true;
            if (i == 6) bad.needsSetup = true;
            games.push_back(bad);
        }
        assert(IosShortcuts::Games({one, one}, root).empty());
        const auto json = IosShortcuts::Dictionary(IosShortcuts::Games(games, root));
        assert(json.find("private") == std::string::npos && json.find(".nds") == std::string::npos);
        NSData *raw = [NSData dataWithBytes:json.data() length:json.size()];
        NSDictionary *dict = [NSJSONSerialization JSONObjectWithData:raw options:0 error:nil];
        assert(dict.count == 3 && dict[@"Silver"]);
        std::set<int> matches;
        for (NSString *title in dict)
        {
            assert([title isEqualToString:@"Silver"] || [title hasPrefix:@"Étoile \"Gold\" · "]);
            NSData *bytes = [[NSData alloc] initWithBase64EncodedString:dict[title] options:0];
            assert(bytes.length == 34);
            std::string link(static_cast<const char*>(bytes.bytes), bytes.length);
            matches.insert(IosGameLink::Resolve(link, games, root));
        }
        assert(matches == std::set<int>({0,1,2}));
        std::reverse(games.begin(), games.end());
        assert(json == IosShortcuts::Dictionary(IosShortcuts::Games(games, root)));
        assert(IosShortcuts::Publish(argv[1], json));
        auto empty = IosShortcuts::Dictionary({});
        assert(empty == "{}" && IosShortcuts::Publish(argv[1], empty));
        NSString *path = [[NSString stringWithUTF8String:argv[1]] stringByAppendingPathComponent:@"FullDex Shortcuts/FullDex-Games.json"];
        assert([[NSString stringWithContentsOfFile:path encoding:NSUTF8StringEncoding error:nil] isEqualToString:@"{}"]);
        assert(IosShortcuts::Publish(argv[1], json));
        assert([[NSData dataWithContentsOfFile:path] isEqualToData:raw]);
        assert(refreshes == 3);
        assert(IosShortcuts::Publish(argv[1], json) && refreshes == 3);
        puts("FullDex catalog writer and exact game link round trip passed");
        const auto exact = IosGameLink::CopyUrl(one, root);
        assert(IosShortcuts::CopyTarget(exact, nullptr, argv[1], nullptr) == exact);
        NSString *host = [NSString stringWithUTF8String:argv[1]];
        NSFileManager *fm = NSFileManager.defaultManager;
        for (NSString *base in @[@"Documents", @"Group/LiveContainer"])
        {
            NSString *dir = [host stringByAppendingPathComponent:base];
            NSString *app = [dir stringByAppendingPathComponent:@"Applications/Game & #1.app"];
            NSString *home = [dir stringByAppendingPathComponent:@"Data/Application/Other + É"];
            for (NSString *folder in @[app, home])
                assert([fm createDirectoryAtPath:folder withIntermediateDirectories:YES attributes:nil error:nil]);
            NSString *metadata = [app stringByAppendingPathComponent:@"LCAppInfo.plist"];
            NSDictionary *info = @{@"LCDataUUID": @"NOT-ACTIVE"};
            assert([info writeToFile:metadata atomically:YES]);
            auto copy = [&](NSString *active) {
                // LCBootstrap sets HOME from newHomePath.UTF8String. File-system
                // representation can decompose Unicode in an otherwise exact ID.
                return IosShortcuts::CopyTarget(exact, argv[1], active.UTF8String, app.UTF8String);
            };
            assert(copy(host).empty());
            auto full = copy(home);
            assert(full.find("livecontainer://livecontainer-launch?") == 0);
            NSURLComponents *parts = [NSURLComponents componentsWithString:[NSString stringWithUTF8String:full.c_str()]];
            NSMutableDictionary *fields = [NSMutableDictionary dictionary];
            for (NSURLQueryItem *item in parts.queryItems) fields[item.name] = item.value;
            assert(parts.queryItems.count == 3);
            assert([fields[@"bundle-name"] isEqual:app.lastPathComponent]);
            assert([fields[@"container-folder-name"] isEqual:home.lastPathComponent]);
            NSData *nested = [[NSData alloc] initWithBase64EncodedString:fields[@"open-url"] options:0];
            assert(nested && std::string(static_cast<const char*>(nested.bytes),nested.length) == exact);
            auto ruby = one;
            ruby.rom = root + "/Omega Ruby.3ds";
            ruby.platform = Launcher::N3DS;
            ruby.code = "ECRA";
            for (const auto& game : {one, ruby})
            for (auto mode : {IosGameLink::Mode::Native, IosGameLink::Mode::Emulator})
            {
                const auto url = IosGameLink::CopyUrl(game, root, mode);
                const auto guest = IosShortcuts::CopyTarget(url, argv[1], home.UTF8String, app.UTF8String);
                parts = [NSURLComponents componentsWithString:[NSString stringWithUTF8String:guest.c_str()]];
                assert(parts.queryItems.count == 3);
                for (NSURLQueryItem *item in parts.queryItems) fields[item.name] = item.value;
                nested = [[NSData alloc] initWithBase64EncodedString:fields[@"open-url"] options:0];
                assert(nested && std::string(static_cast<const char*>(nested.bytes),nested.length) == url);
                assert(IosShortcuts::CopyTarget(url, nullptr, argv[1], nullptr) == url);
            }
            assert([fm removeItemAtPath:metadata error:nil]);
            assert(copy(home).empty());
        }
        assert(!FullDexRequestGame("fulldex://play?game=IPKE"));
        assert(FullDexRequestGame(exact.c_str())); // before launcher startup
        std::string pending;
        {
            IosShortcuts::LauncherSession session;
            assert(!FullDexRequestGame(exact.c_str()));
            session.collect(pending);
            assert(pending == exact);
            pending.clear();
            assert(FullDexRequestGame(exact.c_str()));
            session.collect(pending);
            assert(pending == exact);
            assert(!FullDexRequestGame((exact + "&mode=native&mode=emulator").c_str()));
            for (auto suffix : {"&mode=native", "&mode=emulator"})
            {
                pending.clear();
                assert(FullDexRequestGame((exact + suffix).c_str()));
                session.collect(pending);
                assert(pending == exact + suffix);
            }
            assert(FullDexRequestGame(exact.c_str())); // racing a manual launch
        }
        assert(!FullDexRequestGame(exact.c_str())); // gameplay
        {
            IosShortcuts::LauncherSession session;
            pending.clear();
            session.collect(pending);
            assert(pending.empty());
        }
        puts("Native cold/warm delivery, gameplay guard and both LiveContainer roots passed");
    }
}
