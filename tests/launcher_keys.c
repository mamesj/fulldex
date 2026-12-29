// Key presses for the real launcher (test_launcher_dialogs_without_a_game.py), as its window would get them:
// SSR_TEST_KEYS, names as SDL_GetKeyFromName has them, one every 0.4 s once the list is up.
#define _GNU_SOURCE
#include <SDL2/SDL.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
int SDL_WaitEventTimeout(SDL_Event* event, int timeout)
{
    static int (*real_wait)(SDL_Event*, int);
    static char* keys;
    static Uint32 next;
    if (!real_wait)
    {
        real_wait = dlsym(RTLD_NEXT, "SDL_WaitEventTimeout");
        keys = getenv("SSR_TEST_KEYS") ? strdup(getenv("SSR_TEST_KEYS")) : NULL;
        next = SDL_GetTicks() + 1000;
    }
    if (keys && *keys && SDL_TICKS_PASSED(SDL_GetTicks(), next))
    {
        char* name = strsep(&keys, ",");
        SDL_Event press;
        SDL_zero(press);
        press.type = SDL_KEYDOWN;
        press.key.state = SDL_PRESSED;
        press.key.keysym.sym = SDL_GetKeyFromName(name);
        press.key.keysym.scancode = SDL_GetScancodeFromKey(press.key.keysym.sym);
        if (press.key.keysym.sym == SDLK_UNKNOWN) abort();
        SDL_PushEvent(&press);
        next = SDL_GetTicks() + 400;
    }
    return real_wait(event, timeout);
}
