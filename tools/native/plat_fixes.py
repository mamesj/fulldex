#!/usr/bin/env python3
"""plat_fixes.py -- source fixes for native Platinum builds on phones and iPhones (Put On My Phone, Put On My iPhone).

These apply to clean Platinum builds and ROM hacks alike:
  - patch_intro_buttons: Professor Rowan's introduction asks two things only on the touch screen (do you understand,
    YES / NO, and touch the Poke Ball's button). A layout without the touch screen (a phone's single screen) left a
    new game stuck there. Now A answers YES and B answers NO, and A presses the Poke Ball's button, as FullDex's
    emulated Platinum has done since 1.x (A and B on the introduction's touch-only question). Touching still works.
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


def apply_all(tree, fail=_fail):
    """every fix; the build's done mark removed when a file changed, so the game is compiled again"""
    changed = patch_intro_buttons(tree, fail=fail)
    if changed:
        print("plat fixes: introduction's YES / NO and Poke Ball on A and B", flush=True)
        done = os.path.join(tree, "build_nx", ".done")
        if os.path.exists(done):
            os.remove(done)
    return changed


if __name__ == "__main__":
    if len(sys.argv) != 2:
        _fail("usage: plat_fixes.py TREE")
    apply_all(sys.argv[1])
