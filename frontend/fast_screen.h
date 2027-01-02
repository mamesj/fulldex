// 120 FPS (Android): two pictures of the world for every DS frame (WideState::Extra), on a screen
// that refreshes 120 times a second. This asks the system for that rate and says whether the
// second picture is worth drawing: not on a screen that stays slower, where presenting twice would
// slow the game down, nor while the phone is hot.
#pragma once
#ifdef __ANDROID__
#include <SDL.h>
#include <SDL_syswm.h>
#include <dlfcn.h>
#include <jni.h>
#include <cstdio>

class FastScreen
{
public:
    // Once a frame; looks every two seconds. True: draw and show two pictures a frame.
    bool Update(SDL_Window* window, bool wanted)
    {
        const uint32_t now = SDL_GetTicks();
        if (wanted != Wanted)
        {
            Wanted = wanted;
            NextLook = now;
            Ask(window, wanted);
        }
        if (!wanted) return On = false;
        if ((int32_t)(now - NextLook) < 0) return On;
        NextLook = now + 2000;
        Look();
        if (Hz < 110) Ask(window, true); // (a new surface, as after coming back to the app, has to be asked for again)
        // (42 degrees is where a phone starts to feel hot in the hands; 40 to come back, so that it does not go to and fro.)
        const bool hot = Status >= 2 || Battery >= (Hot ? 400 : 420);
        const bool on = Hz >= 110 && !hot;
        if (on != On || hot != Hot || !Said)
            fprintf(stderr, "[120fps] %s: screen at %.0f Hz, battery %.1f degrees, thermal status %d\n",
                on ? "on" : hot ? "off while the phone is hot" : "off, the screen is slower", Hz, Battery / 10.0, Status);
        Said = true;
        Hot = hot;
        return On = on;
    }

private:
    static void Ask(SDL_Window* window, bool fast)
    {
        using SetFrameRate = int32_t (*)(void*, float, int8_t);
        static const auto set = reinterpret_cast<SetFrameRate>(dlsym(RTLD_DEFAULT, "ANativeWindow_setFrameRate")); // (Android 11)
        SDL_SysWMinfo info;
        SDL_VERSION(&info.version);
        if (set && window && SDL_GetWindowWMInfo(window, &info) && info.info.android.window)
            set(info.info.android.window, fast ? 120.0f : 0.0f, 0);
    }

    void Look()
    {
        JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
        jobject activity = env ? static_cast<jobject>(SDL_AndroidGetActivity()) : nullptr;
        if (!activity || env->PushLocalFrame(24) != 0) return;
        auto call = [env](jobject on, const char* name, const char* sig, auto... args) -> jobject {
            if (!on || env->ExceptionCheck()) return nullptr;
            const jmethodID m = env->GetMethodID(env->GetObjectClass(on), name, sig);
            return m ? env->CallObjectMethod(on, m, args...) : nullptr;
        };
        jobject display = call(call(activity, "getWindowManager", "()Landroid/view/WindowManager;"),
            "getDefaultDisplay", "()Landroid/view/Display;");
        if (display && !env->ExceptionCheck())
            if (const jmethodID m = env->GetMethodID(env->GetObjectClass(display), "getRefreshRate", "()F"))
                Hz = env->CallFloatMethod(display, m);
        // (The battery's temperature: the last battery broadcast, which Android keeps.)
        if (!env->ExceptionCheck())
        {
            jclass filterClass = env->FindClass("android/content/IntentFilter");
            jobject filter = env->NewObject(filterClass, env->GetMethodID(filterClass, "<init>", "(Ljava/lang/String;)V"),
                env->NewStringUTF("android.intent.action.BATTERY_CHANGED"));
            jobject battery = call(activity, "registerReceiver",
                "(Landroid/content/BroadcastReceiver;Landroid/content/IntentFilter;)Landroid/content/Intent;", (jobject)nullptr, filter);
            if (battery && !env->ExceptionCheck())
                Battery = env->CallIntMethod(battery, env->GetMethodID(env->GetObjectClass(battery), "getIntExtra", "(Ljava/lang/String;I)I"),
                    env->NewStringUTF("temperature"), 0);
        }
        // (Android 10: 2 is "moderate", the first the system calls a reason to do less.)
        if (SDL_GetAndroidSDKVersion() >= 29 && !env->ExceptionCheck())
        {
            jobject power = call(activity, "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;", env->NewStringUTF("power"));
            if (power && !env->ExceptionCheck())
                if (const jmethodID m = env->GetMethodID(env->GetObjectClass(power), "getCurrentThermalStatus", "()I"))
                    Status = env->CallIntMethod(power, m);
        }
        env->ExceptionClear();
        env->PopLocalFrame(nullptr);
        env->DeleteLocalRef(activity);
    }

    bool Wanted = false, On = false, Hot = false, Said = false;
    uint32_t NextLook = 0;
    float Hz = 0;
    int Battery = 0, Status = 0; // (tenths of a degree)
};
#endif
