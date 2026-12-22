// Plain CMake builds have no Swift runtime. tools/ios/link_inputs.py excludes
// this object when Xcode supplies PlayGame.swift for the installed app.
extern "C" void FullDexRefreshShortcuts(void) {}
