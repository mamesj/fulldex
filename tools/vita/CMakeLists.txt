# FullDex for the PS Vita: tools/vita/build.sh.
#
# The game list and the GBA games, with the player in gba/ built in as in the all-games programs (GBAW_EMBEDDED: the
# pause menu, FullDex Nav, the Companion, cheats and the menus' languages). The DS games are played by a second program
# in the same package, DSVita (build-ds.sh), given here as FULLDEX_DSVITA: melonDS has no JIT for 32-bit ARM.
#
# Not here yet: the 3DS games, a separate program on the other platforms too (frontend/n3ds.h), with none for the Vita.
#
# Without VitaSDK's toolchain file it builds the same program for the PC, in a 960x544 window: its menus and
# buttons as on the Vita, for trying them (ninja fulldex-vita; --data DIR).
cmake_minimum_required(VERSION 3.16)
project(fulldex_vita LANGUAGES C CXX ASM)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()
get_filename_component(FULLDEX "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)

# The version, as for the other programs: CHANGELOG.md's newest numbered release. (The Vita wants NN.NN.)
file(STRINGS "${FULLDEX}/frontend/version.h" _version REGEX "define FULLDEX_VERSION \"[0-9]+\\.[0-9]+")
string(REGEX REPLACE ".*\"([0-9]+)\\.([0-9]+).*" "\\1;\\2" _version "${_version}")
list(GET _version 0 _major)
list(GET _version 1 _minor)
if(_major LESS 10)
    set(_major "0${_major}")
endif()
if(_minor LESS 10)
    set(_minor "0${_minor}")
endif()
set(VITA_VERSION "${_major}.${_minor}")

find_package(SDL2 REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# The GBA player with the menus' languages, as in the root's CMakeLists.txt.
add_definitions(-DGBAW_VITA)
set(GBAW_EMBEDDED ON CACHE BOOL "" FORCE)
set(_gba "${CMAKE_CURRENT_BINARY_DIR}/gba-localised")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${FULLDEX}/tools/localisation/prepare_gba.py" "${FULLDEX}/gba" "${_gba}"
    RESULT_VARIABLE _prepared)
if(NOT _prepared EQUAL 0)
    message(FATAL_ERROR "Could not prepare the localised GBA interface")
endif()
file(GLOB _gba_sources CONFIGURE_DEPENDS "${FULLDEX}/gba/frontend/*" "${FULLDEX}/gba/frontend/pokedaisy/*")
list(FILTER _gba_sources EXCLUDE REGEX "/(pokedaisy|third_party)$")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_gba_sources} "${FULLDEX}/gba/CMakeLists.txt"
    "${FULLDEX}/frontend/touchlayout.h" "${FULLDEX}/tools/localisation/prepare_gba.py")
add_subdirectory("${_gba}" gbaw EXCLUDE_FROM_ALL)
target_include_directories(gbawide PRIVATE "${FULLDEX}/frontend")

# (Apart from the program: frontend/ and the player's own folder both have a ui.h.)
add_library(glass STATIC glass.cpp "${FULLDEX}/frontend/launcher_cjk.cpp" "${FULLDEX}/frontend/romhacks_lzma.c" "${FULLDEX}/frontend/thirdparty/lzma/LzmaDec.c"
    "${FULLDEX}/frontend/thirdparty/lzma/Lzma2Dec.c")
target_include_directories(glass PRIVATE "${FULLDEX}/frontend" "${FULLDEX}/frontend/thirdparty/lzma")
target_link_libraries(glass PRIVATE SDL2::SDL2)

# New versions: frontend/updater.cpp, as on a PC and the Switch.
find_package(ZLIB REQUIRED)
string(TIMESTAMP SSR_BUILT_AT "%s" UTC)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/fulldex-build-id.txt" "${SSR_BUILT_AT}\n")
add_library(updater STATIC "${FULLDEX}/frontend/updater.cpp" "${FULLDEX}/frontend/achievements_http.cpp")
target_compile_definitions(updater PRIVATE SSR_BUILT_AT=${SSR_BUILT_AT})
target_link_libraries(updater PRIVATE ZLIB::ZLIB)
if(VITA)
    target_link_libraries(updater PRIVATE curl zstd ssl crypto z SceNet_stub SceNetCtl_stub SceSysmodule_stub SceAppMgr_stub)
else()
    target_link_libraries(updater PRIVATE SDL2::SDL2 ${CMAKE_DL_LIBS})
endif()

add_executable(fulldex-vita main.cpp)
target_link_libraries(fulldex-vita PRIVATE gbawide glass updater SDL2::SDL2)
if(NOT VITA)
    return()
endif()

include("${VITASDK}/share/vita.cmake" REQUIRED)
target_link_libraries(fulldex-vita PRIVATE SceAppMgr_stub SceAppUtil_stub ScePower_stub SceRtc_stub SceVshBridge_stub)
# (All of pthread: the C++ library only refers to it weakly, and without it its mutexes would do nothing.)
target_link_options(fulldex-vita PRIVATE -Wl,--whole-archive -lpthread -Wl,--no-whole-archive)
# (Room after the code for what vita-elf-create adds there: without it the build fails at some sizes of the code.)
target_link_options(fulldex-vita PRIVATE -Wl,--defsym=__sce_headroom=0x10000)
# (ATTRIBUTE2=12: the most memory a program can have. The bigger ROMs are 32 MB, held twice while a patch is applied.)
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")
# (UNSAFE: an update writes in the program's own folder, and the DS games' program needs it too.)
vita_create_self(fulldex.self fulldex-vita UNSAFE)
set(FULLDEX_DSVITA "" CACHE FILEPATH "The DS games' program (tools/vita/build-ds.sh); empty: a package without the DS games")
set(_ds)
if(FULLDEX_DSVITA)
    set(_ds FILE "${FULLDEX_DSVITA}" dsvita.self)
endif()
set(_cacert "${CMAKE_CURRENT_BINARY_DIR}/cacert.pem")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/make_cacert.py" "${_cacert}" RESULT_VARIABLE _made)
if(NOT _made EQUAL 0)
    message(FATAL_ERROR "Could not make the list of certificate authorities")
endif()
vita_create_vpk(fulldex.vpk FULLDEX01 fulldex.self
    VERSION "${VITA_VERSION}"
    NAME "FullDex"
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/icon0.png" sce_sys/icon0.png
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/bg.png" sce_sys/livearea/contents/bg.png
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/startup.png" sce_sys/livearea/contents/startup.png
    FILE "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents/template.xml" sce_sys/livearea/contents/template.xml
    ${_ds}
    FILE "${_cacert}" cacert.pem
    FILE "${FULLDEX}/LICENSE" LICENSE.txt
    FILE "${FULLDEX}/NOTICE" NOTICE.txt
    FILE "${GBAW_MGBA}/LICENSE" LICENSE-mGBA.txt)
