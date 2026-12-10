#!/usr/bin/env python3
"""plat_fixes.py -- source fixes for native Platinum builds on phones and iPhones (Put On My Phone, Put On My iPhone).

These apply to clean Platinum builds and ROM hacks alike:
  - patch_intro_buttons: Professor Rowan's introduction asks two things only on the touch screen (do you understand,
    YES / NO, and touch the Poke Ball's button). A layout without the touch screen (a phone's single screen) left a
    new game stuck there. Now A answers YES and B answers NO, and A presses the Poke Ball's button, as FullDex's
    emulated Platinum has done since 1.x (A and B on the introduction's touch-only question). Touching still works.
  - patch_scene_ticks: the screens FullDex's single screen shows otherwise than the top screen alone tell the view
    they are up (g_fdSceneTick[k], every frame their main function runs; tools/native/ntr_scenes.py): the Pokedex,
    the Trainer Card and the PC boxes both screens, naming the question above the keyboard (frontend/scene_gen5.h).
"""
import os
import sys

INTRO = "src/applications/rowan_intro/rowan_intro_app.c"
MARK = "FULLDEX_PLAT_INTRO_BUTTONS"

_YESNO_OLD = """    case RI_STATE_CONTROL_INFO_WAIT_INPUT:
        if (gSystem.pressedKeys) {
            manager->state = RI_STATE_CONTROL_INFO_DIALOGUE_USE_TOUCHSCREEN;
            break;
        }
"""
_YESNO_NEW = """    case RI_STATE_CONTROL_INFO_WAIT_INPUT:
        /* FULLDEX_PLAT_INTRO_BUTTONS: A answers YES and B answers NO, for a layout without the touch screen */
        if ((gSystem.pressedKeys & PAD_BUTTON_A) == PAD_BUTTON_A) {
            manager->state = RI_STATE_CONTROL_INFO_FADE_OUT_START;
            break;
        }
        if ((gSystem.pressedKeys & PAD_BUTTON_B) == PAD_BUTTON_B) {
            manager->state = RI_STATE_CONTROL_INFO_REPEAT;
            break;
        }
        if (gSystem.pressedKeys) {
            manager->state = RI_STATE_CONTROL_INFO_DIALOGUE_USE_TOUCHSCREEN;
            break;
        }
"""
_BALL_OLD = """    case RI_STATE_PKBL_WAIT_INPUT:
        if (RowanIntro_WasPokeballOpened() == TRUE) {
"""
_BALL_NEW = """    case RI_STATE_PKBL_WAIT_INPUT:
        /* FULLDEX_PLAT_INTRO_BUTTONS: A presses the Poke Ball's button too */
        if (RowanIntro_WasPokeballOpened() == TRUE || (gSystem.pressedKeys & PAD_BUTTON_A) == PAD_BUTTON_A) {
"""


def _fail(msg):
    print("error: %s" % msg, flush=True)
    sys.exit(1)


def patch_intro_buttons(tree, fail=_fail):
    """A / B for the introduction's touch-only YES / NO and A for its Poke Ball; True when the file changed"""
    p = os.path.join(tree, INTRO)
    if not os.path.isfile(p):
        fail("plat_fixes: no %s" % INTRO)
    with open(p, encoding="utf-8") as f:
        s = f.read()
    if MARK in s:
        return False
    for old, new in ((_YESNO_OLD, _YESNO_NEW), (_BALL_OLD, _BALL_NEW)):
        if s.count(old) != 1:
            fail("plat_fixes: %s is not the expected Platinum source (%r)" % (INTRO, old.strip().splitlines()[0]))
        s = s.replace(old, new)
    with open(p, "w", encoding="utf-8") as f:
        f.write(s)
    return True


# (file, function, scene: 1 both screens, 2 naming, 3 the touch screen alone, 4 the Pokedex; ntr_scenes.py)
SCENES = (
    ("src/applications/pokedex/pokedex_main.c", "PokedexMain_Main", 4),
    ("src/applications/trainer_case/main.c", "TrainerCaseApp_Main", 1),
    ("src/applications/pc_boxes/box_app_manager.c", "BoxAppMan_Main", 1),
    ("src/applications/naming_screen.c", "NamingScreen_Main", 2),
)
SCENE_MARK = "FULLDEX_SCENES"


def patch_scene_ticks(tree, fail=_fail):
    """g_fdSceneTick[k]++ at the top of each screen's main function; True when a file changed"""
    changed = False
    for rel, fn, k in SCENES:
        p = os.path.join(tree, rel)
        if not os.path.isfile(p):
            fail("plat_fixes: no %s" % rel)
        with open(p, encoding="utf-8") as f:
            lines = f.read().split("\n")
        if any(SCENE_MARK in l and fn in l for l in lines):
            continue
        at = [i for i, l in enumerate(lines) if (fn + "(") in l and not l.rstrip().endswith(";") and i + 1 < len(lines) and lines[i + 1] == "{"]
        if len(at) != 1:
            fail("plat_fixes: %s's %s is not the expected Platinum source" % (rel, fn))
        i = at[0]
        lines.insert(i + 2, "    if (g_fdSceneTick) g_fdSceneTick[%d]++; /* %s: %s */" % (k, SCENE_MARK, fn))
        # (weak: a kit's simulator from before the scenes has none, and the game still links and plays)
        lines.insert(i, "extern int g_fdSceneTick[8] __attribute__((weak)); /* %s */" % SCENE_MARK)
        with open(p, "w", encoding="utf-8") as f:
            f.write("\n".join(lines))
        changed = True
    return changed


def apply_all(tree, fail=_fail):
    """every fix; the build's done mark removed when a file changed, so the game is compiled again"""
    changed = False
    if patch_intro_buttons(tree, fail=fail):
        print("plat fixes: introduction's YES / NO and Poke Ball on A and B", flush=True)
        changed = True
    if patch_scene_ticks(tree, fail=fail):
        print("plat fixes: the screens FullDex's single screen shows otherwise (Pokedex, Trainer Card, PC boxes, naming)", flush=True)
        changed = True
    if changed:
        done = os.path.join(tree, "build_nx", ".done")
        if os.path.exists(done):
            os.remove(done)
    return changed


if __name__ == "__main__":
    if len(sys.argv) != 2:
        _fail("usage: plat_fixes.py TREE")
    apply_all(sys.argv[1])
