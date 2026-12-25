// FullDex on the PS Vita: what the console wants of a program, then the GBA player's own game list (gba/frontend/embed.h).
// Everything is in ux0:data/fulldex: roms, saves, states, settings.ini and game.log.
#include <cstdio>
#include <cstring>
#include <string>

#include "embed.h"

#ifdef __vita__
#include <psp2/appmgr.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

extern "C"
{
// The C library's memory, set aside as the program starts (32 MB unless told). The rest of what the Vita gives (about
// 365 MB, CMakeLists.txt) is for mGBA's ROM blocks and SDL's textures, which are not taken from it.
unsigned int _newlib_heap_size_user = 192 * 1024 * 1024;
// The stacks: the main thread's, and those of std::thread.
unsigned int sceUserMainThreadStackSize = 2 * 1024 * 1024;
unsigned int _pthread_stack_default_user = 1024 * 1024;
}
#endif

int main(int argc, char** argv)
{
    std::string data, program = "ux0:app/FULLDEX01";
#ifdef __vita__
    (void)argc;
    (void)argv;
    // (The highest speeds a program can ask for without a plugin; games start at 333 MHz.)
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    // The log: what the other platforms print goes nowhere on a Vita.
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/fulldex", 0777);
    if (freopen("ux0:data/fulldex/game.log", "w", stderr)) setvbuf(stderr, nullptr, _IOLBF, 1024);
#else
    data = "fulldex-vita-data";
    for (int i = 1; i + 1 < argc; i++)
    {
        if (!strcmp(argv[i], "--data")) data = argv[++i];
        else if (!strcmp(argv[i], "--program")) program = argv[++i]; // (an unpacked package, to try an update on)
    }
#endif
    for (;;)
    {
        const int rc = GbaWide::RunList(data, program);
        if (rc != GbaWide::PlayDs && rc != GbaWide::Restart) return rc;
        // The DS games' program in this one's place (it starts this one again), or this one's new version.
        const char* const next = rc == GbaWide::PlayDs ? "app0:dsvita.self" : "app0:eboot.bin";
        fprintf(stderr, "starting %s\n", next);
        fflush(stderr);
#ifdef __vita__
        const int error = sceAppMgrLoadExec(next, nullptr, nullptr);
        if (error >= 0) sceKernelDelayThread(10 * 1000 * 1000); // (this program ends meanwhile)
        fprintf(stderr, "can't start %s: 0x%08x\n", next, error);
#else
        return 0;
#endif
    }
}
