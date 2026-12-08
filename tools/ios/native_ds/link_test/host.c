/* Native DS on iOS, linking test: stands in for FullDex for iPhone. It exports two functions the
 * way FullDex will export the DS host's, loads each test game library from the app's Frameworks
 * and calls it. Prints PASS or FAIL per library; the exit code is the number of failures. */
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <mach-o/dyld.h>
#include <libgen.h>

__attribute__((used, visibility("default"))) int fdx_host_add(int a, int b) { return a + b; }
__attribute__((used, visibility("default"))) void fdx_host_log(const char* s) { printf("  %s\n", s); }

int main(void)
{
    static const char* names[] = { "game_bundle", "game_lookup" };
    char exe[1024]; uint32_t n = sizeof exe;
    _NSGetExecutablePath(exe, &n);
    const char* dir = dirname(exe);
    int failed = 0;
    for (int i = 0; i < 2; i++)
    {
        char path[1200];
        snprintf(path, sizeof path, "%s/Frameworks/%s.framework/%s", dir, names[i], names[i]);
        void* h = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (!h) { printf("FAIL %s: %s\n", names[i], dlerror()); failed++; continue; }
        int (*entry)(void) = (int (*)(void))dlsym(h, "fdx_game_entry");
        int r = entry ? entry() : -1;
        printf("%s %s: returned %d\n", r == 42 ? "PASS" : "FAIL", names[i], r);
        failed += r != 42;
    }
    printf("native-ds-link-test: %d failed\n", failed);
    fflush(stdout);
    return failed;
}
