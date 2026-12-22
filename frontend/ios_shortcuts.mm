#import <Foundation/Foundation.h>
#include "ios_shortcuts.h"

extern "C" void FullDexRefreshShortcuts(void);

namespace IosShortcuts
{
// Keep the picker catalog deterministic and disambiguate duplicate display names.
std::string Dictionary(const Entries& games)
{
    @autoreleasepool {
        NSMutableDictionary *result = [NSMutableDictionary dictionary];
        NSCharacterSet *space = [NSCharacterSet whitespaceAndNewlineCharacterSet];
        auto label = ^NSString *(const std::string& title) {
            NSString *name = [[NSString stringWithUTF8String:title.c_str()] precomposedStringWithCanonicalMapping];
            name = [name stringByTrimmingCharactersInSet:space];
            return name.length ? name : @"Game";
        };
        NSCountedSet *names = [NSCountedSet set];
        for (const auto& entry : games) [names addObject:label(entry.first)];
        for (const auto& entry : games)
        {
            NSString *name = label(entry.first);
            NSString *key = name;
            if ([names countForObject:name] > 1 || result[key])
            {
                NSString *suffix = [NSString stringWithUTF8String:entry.second.substr(entry.second.size() - 6).c_str()];
                key = [NSString stringWithFormat:@"%@ · %@", name, suffix];
                for (unsigned i = 2; result[key]; ++i)
                    key = [NSString stringWithFormat:@"%@ · %@ (%u)", name, suffix, i];
            }
            NSData *link = [NSData dataWithBytes:entry.second.data() length:entry.second.size()];
            result[key] = [link base64EncodedStringWithOptions:0];
        }
        NSData *data = [NSJSONSerialization dataWithJSONObject:result options:NSJSONWritingSortedKeys error:nil];
        if (!data) return {};
        return std::string(static_cast<const char*>(data.bytes), data.length);
    }
}

bool Publish(const std::string& documents, const std::string& json)
{
    @autoreleasepool {
        if (documents.empty() || json.empty()) return false;
        NSString *base = [NSString stringWithUTF8String:documents.c_str()];
        if (!base) return false;
        NSString *folder = [base stringByAppendingPathComponent:@"FullDex Shortcuts"];
        NSFileManager *manager = NSFileManager.defaultManager;
        NSDictionary *dir = [manager attributesOfItemAtPath:folder error:nil];
        if (dir ? ![dir.fileType isEqualToString:NSFileTypeDirectory] :
            ![manager createDirectoryAtPath:folder withIntermediateDirectories:NO attributes:nil error:nil]) return false;
        NSString *path = [folder stringByAppendingPathComponent:@"FullDex-Games.json"];
        NSData *data = [NSData dataWithBytes:json.data() length:json.size()];
        // Avoid refreshing Shortcuts when a rescan yields the same library.
        NSDictionary *attrs = [manager attributesOfItemAtPath:path error:nil];
        if (attrs && ![attrs.fileType isEqualToString:NSFileTypeRegular]) return false;
        if (attrs && attrs.fileSize == data.length && [data isEqualToData:[NSData dataWithContentsOfFile:path]]) return true;
        if (![data writeToFile:path options:NSDataWritingAtomic error:nil]) return false;
        if (!getenv("LC_HOME_PATH")) FullDexRefreshShortcuts();
        return true;
    }
}
}

#include "ios_intent_bridge.h"
#include <mutex>

namespace
{
struct RequestSlot
{
    std::mutex lock;
    bool accepting = true;
    std::string url;
};
RequestSlot& slot() { static RequestSlot requests; return requests; }

bool component(NSString *value)
{
    return [value isKindOfClass:NSString.class] && value.length &&
        ![value isEqualToString:@"."] && ![value isEqualToString:@".."] &&
        ![value containsString:@"/"] && ![value containsString:@"\\"] &&
        [value rangeOfCharacterFromSet:NSCharacterSet.controlCharacterSet].location == NSNotFound;
}

bool sameFolder(NSString *a, NSString *b)
{
    return [a.stringByResolvingSymlinksInPath isEqualToString:b.stringByResolvingSymlinksInPath];
}

// LiveContainer/LCBootstrap.m assigns HOME to the active container *before*
// entering the guest. LCDataUUID only names the default, which can differ.
NSString *activeFolder(NSString *home, NSString *root, NSDictionary *info)
{
    NSString *parent = [root stringByAppendingPathComponent:@"Data/Application"];
    if (sameFolder(home.stringByDeletingLastPathComponent, parent))
        return home.lastPathComponent;

    // Custom storage can have a different display name and filesystem leaf.
    // Match this guest's own bookmark paths without prompting or mounting.
    NSArray *containers = info[@"LCContainers"];
    if (![containers isKindOfClass:NSArray.class]) return nil;
    NSString *match = nil;
    for (NSDictionary *entry in containers)
    {
        if (![entry isKindOfClass:NSDictionary.class]) continue;
        NSData *data = entry[@"bookmarkData"];
        if (![data isKindOfClass:NSData.class]) continue;
        BOOL stale = NO;
        NSURLBookmarkResolutionOptions options = NSURLBookmarkResolutionWithoutUI | NSURLBookmarkResolutionWithoutMounting;
        if (@available(iOS 14.2, macOS 11.2, *)) options |= NSURLBookmarkResolutionWithoutImplicitStartAccessing;
        NSURL *folder = [NSURL URLByResolvingBookmarkData:data options:options relativeToURL:nil
                                     bookmarkDataIsStale:&stale error:nil];
        if (!folder.isFileURL || stale || !sameFolder(folder.path, home)) continue;
        if (match || !component(entry[@"folderName"])) return nil;
        match = entry[@"folderName"];
    }
    return match;
}
}

bool FullDexRequestGame(const char *url)
{
    if (!url) return false;
    std::string_view link(url);
    IosGameLink::TakeMode(link);
    constexpr std::string_view prefix = "fulldex://play?id=";
    if (link.size() != prefix.size() + 16 || link.compare(0, prefix.size(), prefix) ||
        link.find_first_not_of("0123456789abcdef", prefix.size()) != std::string::npos) return false;
    auto& request = slot();
    std::lock_guard<std::mutex> guard(request.lock);
    if (!request.accepting || !request.url.empty()) return false;
    request.url = url; // Keep the validated mode for the launcher.
    return true;
}

namespace IosShortcuts
{
LauncherSession::LauncherSession()
{
    auto& request = slot();
    std::lock_guard<std::mutex> guard(request.lock);
    request.accepting = true;
}
LauncherSession::~LauncherSession()
{
    auto& request = slot();
    std::lock_guard<std::mutex> guard(request.lock);
    request.accepting = false;
    request.url.clear();
}
void LauncherSession::collect(std::string& pending)
{
    auto& request = slot();
    std::lock_guard<std::mutex> guard(request.lock);
    if (pending.empty()) pending.swap(request.url);
    else request.url.clear(); // UIKit delivery already owns this turn.
}

std::string CopyTarget(const std::string& link, const char *host, const char *home, const char *bundle)
{
    if (!host || !*host) return link;
    if (!home || !bundle) return {};
    @autoreleasepool {
        NSString *path = [NSString stringWithUTF8String:bundle];
        NSString *guestHome = [NSString stringWithUTF8String:home];
        NSString *apps = path.stringByDeletingLastPathComponent;
        NSString *root = apps.stringByDeletingLastPathComponent;
        NSString *hostHome = [NSString stringWithUTF8String:host];
        if (!path.isAbsolutePath || !guestHome.isAbsolutePath || !hostHome.isAbsolutePath ||
            ![apps.lastPathComponent isEqualToString:@"Applications"] ||
            ![path.pathExtension isEqualToString:@"app"] || !component(path.lastPathComponent)) return {};
        if (![root.lastPathComponent isEqualToString:@"LiveContainer"] &&
            !sameFolder(root, [hostHome stringByAppendingPathComponent:@"Documents"])) return {};
        NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:[path stringByAppendingPathComponent:@"LCAppInfo.plist"]];
        if (!info) return {};
        NSString *container = activeFolder(guestHome, root, info);
        if (!component(container)) return {};
        NSCharacterSet *safe = [NSCharacterSet characterSetWithCharactersInString:
            @"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~"];
        NSData *raw = [NSData dataWithBytes:link.data() length:link.size()];
        NSString *encoded = [raw base64EncodedStringWithOptions:0];
        NSString *url = [NSString stringWithFormat:
            @"livecontainer://livecontainer-launch?bundle-name=%@&container-folder-name=%@&open-url=%@",
            [path.lastPathComponent stringByAddingPercentEncodingWithAllowedCharacters:safe],
            [container stringByAddingPercentEncodingWithAllowedCharacters:safe],
            [encoded stringByAddingPercentEncodingWithAllowedCharacters:safe]];
        return url.UTF8String;
    }
}

std::string CopyTarget(const std::string& link)
{
    return CopyTarget(link, getenv("LC_HOME_PATH"), getenv("HOME"), NSBundle.mainBundle.bundlePath.UTF8String);
}
}
