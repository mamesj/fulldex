#include "game_music.h"
#include <cassert>

int main()
{
    GameMusic music;
    const unsigned field = 9, battle = 7;
    const unsigned fieldBit = 1u << field, battleBit = 1u << battle;
    music.MusicSequence(0x02, field, true, false); // preparation alone is silent
    assert(music.musicOn == 0 && music.musicEvent == 0);
    music.MusicSequence(0x03, field, false, false);
    assert(music.musicOn == fieldBit && music.musicEvent == 1);
    music.MusicSequence(0x04, field, false, true);
    music.MusicSequence(0x00, battle, true, false);
    assert(music.musicOn == battleBit && music.musicEvent == 3);
    music.MusicSequence(0x04, field, false, false); // resume, not START_SEQ
    assert(music.musicOn == (fieldBit | battleBit) && music.musicEvent == 4);
    music.MusicSequence(0x01, battle, false, false);
    assert(music.musicOn == fieldBit && music.musicEvent == 5);
    music.MusicSequence(0x04, field, false, false); // duplicate resume
    music.MusicSequence(0x02, battle, false, false); // an effect is not BGM
    music.MusicSequence(0x03, battle, false, false);
    assert(music.musicOn == fieldBit && music.musicEvent == 5);
    music.MusicSequence(0x04, field, false, true);
    music.MusicSequence(0x01, field, false, false);
    music.MusicSequence(0x04, field, false, false); // can't resume a stopped sequence
    assert(music.musicOn == 0 && music.musicEvent == 6);
    music.MusicSequence(0x00, field, true, false);
    music.MusicSequence(0x00, field, true, false); // a new track reusing the same slot
    assert(music.musicOn == fieldBit && music.musicEvent == 8);
}
