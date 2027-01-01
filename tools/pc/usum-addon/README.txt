The 3DS program's add-on: single-screen battle buttons and X menus
==================================================================

In the 3DS program's one-screen layout (Settings > Display > Layout: One screen), the add-on draws:

- Ultra Sun and Ultra Moon (Windows): real single-screen battle buttons and a cleaner X menu;
- X and Y (Windows and Linux): the X menu, its options cut out of the grey;
- X Legacy and Y Legacy (Windows and Linux): the X menu as a dock of its badges, the battle buttons (with a
  battle's Bag and Pokemon screens), the party screen and Bag popups, and a steady minimap;

all made live from the game's own bottom screen. In every other game's folder it does nothing.

On Windows it is an SDL2.dll for the 3DS program (Pokemon ORAS.exe and Pokemon ORAS (Vulkan).exe) that goes
in front of the program's own SDL2.dll, renamed SDL2_real.dll; every SDL call goes on to the real one. On
Linux it is usumfix.so, which FullDex loads in front of the program's libraries (LD_PRELOAD) when it starts
a game (pokemon-oras, and pokemon-oras-vulkan, which pokemon-oras starts for Vulkan). It points the
program's own imports of dlsym, SDL_PollEvent and, for X Legacy and Y Legacy, SDL_GetKeyboardState and the game
controller's button and axis reads at its own (in the program's global offset table, as the Windows build
does in its import table), and exports nothing: no other library's calls reach it, so other LD_PRELOAD
hooks, such as Steam's overlay, work as they always do.

Battle
------
The battle's bottom screen used to be a box in the corner, or pieces cut out of it. With the add-on the
battle gets buttons of its own: clean panels in a thin frame with a soft shadow, each filled with its
button's own picture (FIGHT's flames, POKEMON's and BAG's swirls, RUN's footprints) refitted to the panel
and taken live from the game, with the game's own lettering cut out cleanly and centred on it.

- Commands: FIGHT across the top, BAG / RUN / POKEMON under it, lined up with FIGHT's edges (in the Battle
  Tree, which has no BAG, RUN and POKEMON take half the row each). The quick ball (Y) sits left of the row
  in wild battles; in a double battle's second turn the back button takes RUN's place.
- Weather: a small panel in the top left corner with the game's weather picture; click it for the field.
- Info column: every Pokemon on the field at the right edge above the commands (foes red, yours blue),
  clickable for stat changes and abilities; it scrolls with the mouse wheel in double and multi battles.
- Moves: the game's four move panels stacked at the bottom right; the one under the game's cursor glows
  gold. Z-Power and Mega Evolution sit in a column beside them (Mega in its rainbow colours), Z-Moves take
  the last move's place, and a move's details (its "i") show the game's wavy panel on its own.
- Targets: the four target plates in a 2x2 grid, the chosen one glowing gold. Yes/No questions show the
  game's own bars. While a turn plays out nothing is drawn; the party, bag and summaries keep the
  program's own layouts.
- Back buttons are clean squares with the B badge on a corner. Panels light up under the mouse pointer.

Clicks and taps on the new buttons press the same spot on the game's bottom screen; the keyboard and
controllers work as before.

X menu
------
With Settings > Display > Menus: Laid out, the program shows the X menu at the right of the screen in
pieces of the bottom screen. The add-on draws it anew in the same places:

- The six options stand on their own: each pill and icon is cut out along its own dark outline (no yellow
  background), with its label white on a dark edge and a soft shadow. The cursor arrow and the green "!"
  badges stay on the pills.
- The page dots between L and R (which of the two pages is shown) are left out: L and R sit together,
  centred over the six options, drawn like the program's own keys. When the other page has something new,
  the game's green "!" sits on the key that goes there (R on the first page, L on the second).
- Back and SAVE are clean panels with their B and Y badges. The option under the pointer gets a white rim.

Clicks on the menu reach the game exactly as before (everything is where the program's pieces are).

X and Y's X menu
----------------
With Menus: Laid out, the program shows X and Y's X menu (up to six options, two a row on the bottom
screen) as a column at the right of the screen, each option a rectangle of the bottom screen with the
menu's grey around the pill. The add-on draws each option anew in its place: the pill, its icon and its
name cut out along the pill's dark blue outline (a flood from the rectangle's edges through the grey,
stopped by the outline and by the game's red cursor), so only the pill and the cursor show over the
scenery, with a soft shadow; the option under the pointer gets a white rim. The cursor moves with the
game's, and clicks reach the game as before. Nothing else of X and Y changes (their battles keep the
program's own layouts).

X Legacy and Y Legacy: the X menu
---------------------------------
The two ROM hacks have X and Y's X menu, and get a layout of their own for one screen; X and Y themselves keep
the X menu above. (The add-on tells them apart by the game's title id, which names the game's folder.) With
Menus: Laid out, the add-on holds the program's pieces back and draws a dock along the foot of the picture
instead, made of the game's own art: each option's icon on a round badge with its name under it, the salmon
stripe from the game's footer along its top, and the game's close button at the right. The selected badge rises
out of the dock wearing the game's red corners, taken live, so they beat as they do there.

- Left and right (D-pad, left stick or arrow keys) move along the dock, going round from one end to the
  other; up and down do nothing. A opens the selected option (controller or keyboard, following A/B layout).
  The program has a cursor of its own over its pieces, which moves the game's in other ways, so while the
  dock is up these presses are kept from the program, and A is carried out as a touch on the option.
- A click or tap on a badge or its name opens it, and one on the X closes the menu. The badge under the
  pointer lifts a little.
- The menu opens where you left it, unless the game has moved its cursor since.
- With D-pad set to Touch cursor, the arrows and A stay the program's.

Now and then the program draws the top screen straight from the game, with the game's blue bar along its
bottom edge, so the bar blinked while the menu was up. The add-on crops those frames like the rest. It
draws the dock only while the game's menu is on the bottom screen, so nothing else of that screen (the
PSS's tan) shows in its place as the menu opens or closes, and holds back the frames where the program
flashes the whole touch screen over it. After a choice it holds the old menu back too, while the next screen
loads, so the tan menu does not show over the Bag or the save report on their way in. On the way to Save or
the Bag the bottom screen is black for a moment; nothing of it is drawn then, so no black box shows over the
field.

X Legacy and Y Legacy: battles
------------------------------
The add-on draws FullDex's corner battle buttons (the ones the program draws for X and Y with Battle buttons on)
at the bottom right, with the game's own pictures and lettering on them, so an HD texture pack shows on them.
It draws them with the pack on or off.

- Commands: a wide FIGHT with the whole of the Pokemon's picture in it, over BAG, RUN and POKEMON. BAG is
  greyed where items cannot be used. For a second or third Pokemon the back arrow takes RUN's place, as in the
  game.
- Moves: four cards, two a row, and the game's round buttons to their left, their feet on the cards'. Mega
  Evolution (its rainbow ring and loops, glowing pink once it is switched on) stands next to the cards when the
  game has it. A Triple Battle's SHIFT, a Rotation Battle's two turns and back come left of it, or next to the
  cards when there is no Mega Evolution.
- Targets (Double, Triple, Multi and Horde Battles): the game's own target screen, on the picture. Each Pokemon
  stands on its platform (red a foe's, green your side's) with its picture, its gender and its name plate, laid
  out as in the game. Those the move can reach have the game's pale green ring; the rest are dimmed. The chosen
  one has the game's arrow and a gold glow. The round back button is beside the bottom row.
- Only the button the game's arrow is on lights up, so the keyboard and controllers show where they are, and a
  button under the mouse pointer brightens. Clicks and taps press the same spot of the game's bottom screen.

The screens behind the commands are drawn the same way:

- Bag: the last used item over the four pockets; a pocket's page of items on six cards with their pictures;
  an item's screen with how many there are, what it does and USE. On the pockets and an item's screen the D-pad
  and left stick go from button to button as they are laid out here (Up from the top pockets reaches the last
  used item), and A presses the one they are on; B stays the game's. In a pocket's list they move the game's
  cursor, and Left and Right at its sides turn the page. With D-pad set to Touch cursor they stay the program's.
- A question (a nickname for the Pokemon just caught?): YES and NO on their own, with nothing behind them.
- Pokemon: the team as six cards; a Pokemon's card with SWITCH, SUMMARY, MOVES and RESTORE; its summary, its
  moves, a move's details and Restore. From a Pokemon's card on, the D-pad and left stick go from button to
  button and A presses the one they are on (B stays the game's).

The pictures of items and Pokemon are read from the player's own ROM as it runs. None of the game's art is in
the add-on.

While a turn plays out nothing is drawn. On any other battle screen (such as the keyboard) the program's own
box shows. This needs Battle buttons set to "Whole screen", which the add-on sets for X Legacy and Y Legacy as
for Ultra Sun and Ultra Moon. While the program's own menu (Esc) is up the buttons step aside. Battle button
size scales them, from the bottom right corner.

Switching Mega Evolution on or off sends a burst of light across the bottom screen; the buttons stay as they were
till it has passed.

X Legacy and Y Legacy: the map and party box
--------------------------------------------
The program draws the minimap and the party box only on some frames (not on the ones it makes up between
the game's own), so they flickered, and now and then showed over the X menu or a fade to black. When a
corner of the screen loses some of them with nothing new drawn there, the add-on draws them again as they
were, for up to 0.75 s. It holds back one that has only just appeared in a corner until it has been there
for a moment, and keeps the map and party box off the X menu, the pause menu and the screens on the way
between. This works on OpenGL ES and on Vulkan.

X Legacy and Y Legacy: the party screen and Bag
-----------------------------------------------
With Menus: Laid out, the program shows the party screen in pieces of the bottom screen, and what is not in a
piece cannot be seen. The add-on puts that right:

- The six slots are cut to their own outlines on a green backdrop, and the choices (SUMMARY, ITEM and the
  rest, and the narrower ones of the ITEM sub-menu and of a Pokemon without field moves) to theirs, so nothing
  of what is behind shows round them.
- Behind the choices the party shows washed pale, as on the console. The program paints a plain green there,
  so the slots are drawn from the party screen as it last stood still.
- USE A MOVE's list of field moves (Fly, Dig, Teleport...) is drawn beside the choices. A click on a move
  takes the game's cursor to it and presses A, as no piece of the bottom screen lies under the list.
- "You can't use that here." and "Move to where?" are drawn whole, not cut in two by the pieces.
- The Bag opened from a Pokémon (RESTORE, or ITEM then USE/GIVE) is drawn as the whole bottom screen on a
  dark surround, as are the Bag's item menu, "how many?" and YES/NO questions from the field. Clicks there
  are carried out with the keys (X and Z for A and B, swapped when A/B layout is Xbox, and the arrows): on
  a pocket tab, an item or a button; on "how many?", + and - change the number, a click on the number takes
  it and the arrow goes back; anywhere on a message moves it on. With D-pad set to Touch cursor the arrows
  move that cursor instead, so a click that needs them does nothing.
- Dragging the list of the Bag opened from a Pokémon, or the mouse wheel, moves the game's cursor down or
  up it, a row at a time (as with the D-pad, it goes round from one end to the other). Its sort and history
  buttons cannot be clicked there, and the game has no keys for them. Its rows are known in the game's own
  colours and in X Legacy's texture pack's.
- The empty rows of ITEM's choices are not drawn as blank buttons.
- The clock is not drawn while the choices are up: it lay over the question under them.
- While the program's own menu (Esc) is up, here, over the X menu and in battles, the add-on draws nothing and
  leaves the mouse to the menu (the menu is told by a UI mesh over the whole window).
- With the processor busy the program now and then shows the raw party layout for a few frames: the choices
  are drawn over it in the program's own style, so they do not flash.

- Under the field Bag's own popups (a question with buttons at the right end, as when a level teaches a fifth
  move) the list is drawn full width.
- The list of moves to forget, when a level or a TM teaches a fifth move, is drawn as it comes after an
  evolution: the whole top screen, with the moves in a box in the corner (the Bag's layout cut it into
  stripes). Clicks in the box reach it.

The rest of the field Bag's list is still the program's layout.

A Pokemon evolving is drawn without the grey of the blank bottom screen over it; the questions that come with
it (FORGET or KEEP OLD MOVES!) are drawn whole.

X Legacy and Y Legacy: Options
------------------------------
The program widens Options by stretching one column of the 3DS picture, which cuts through the left arrows
(long bars) and parts the sentence in "Would you like to make these changes?". The add-on draws the screen
again, widened where nothing is crossed, and without the clock, which lay over the description at the foot.

Settings it works with
----------------------
Both Graphics APIs (Vulkan and OpenGL ES), every Resolution,
every Aspect ratio and any window size. When the picture has bars (4:3, Integer scale, or 16:9 on an
ultrawide or 16:10 screen) the battle buttons stay on the picture. Battle button size scales the new
buttons. Each time Ultra Sun, Ultra Moon, X Legacy or Y Legacy starts, the add-on sets Battle buttons to
"Whole screen" (it works from the whole bottom screen); nothing else in the settings changes. A tall
(portrait) window makes the program stack the screens, and the add-on leaves that layout alone, as it does
every layout but One screen.

X Legacy and Y Legacy also run with no frames left undrawn. The game paints a Pokemon's textures once, as
its screen loads, and when the program skipped that frame's drawing to catch up, the model stayed flat red,
yellow, green and blue. A machine that cannot keep up now slows for a moment instead. A frame_skip of 1 or 2
in data/settings.toml, or a ZAKURO_FRAMESKIP already set, is left as it is.

With frame interpolation on, X Legacy and Y Legacy showed broken letters while a line of text typed out, in
the pictures the program makes between the game's own. In those pictures the add-on now takes from the game's
next one whatever stands still in the lower part of the screen, so the words of any box come whole, and the
talk box, signs and the battle's messages even while the picture moves behind them. Walking and camera moves
are left to the in-between pictures, so they stay smooth. Boxes of other colours, such as a friend's green one,
are kept whole too, wherever they are on the screen.

In FullDex's download
---------------------
tools/pc/build_all.sh builds the add-on when it packs the 3DS program: for Windows (SSR_3DS_WIN_DIR),
3ds\program gets SDL2.dll (the add-on) and SDL2_real.dll (the program's own); for Linux (SSR_3DS_LINUX_KIT),
3ds/program gets usumfix.so. A game's folder is a copy of 3ds/program. A folder made before the add-on was
there gets it the next time FullDex starts that game (frontend/n3ds.h, MakeFolder): on Windows when its
SDL2.dll is still the program's own, on Linux as a file it lacks. A folder with an older add-on gets the
kit's (every build holds the name usumfix_off.txt, which tells it from other files); one whose SDL2.dll is
anything else keeps it. On Linux, FullDex starts the game with LD_PRELOAD set to the folder's usumfix.so,
in front of any others already there (./usumfix.so when the folder's path has a space or a colon, which
LD_PRELOAD cannot hold).

To turn it off for a game, put an empty file named  usumfix_off.txt  in the game's folder
(3ds\00040000001B5000 is Ultra Sun, 3ds\00040000001B5100 Ultra Moon, 3ds\0004000000055D00 X,
3ds\0004000000055E00 Y, 3ds\000400000E4C3100 X Legacy and 3ds\000400000E4C3200 Y Legacy): the program's own
box and X menu come back within a second, even mid-battle. While the file is there the add-on does not touch
Battle buttons; it had set it to "Whole screen", so switch it in the settings if you want the program's own
buttons back. Delete the file to turn it on again.

The program makes little pictures all the time as it plays (in a menu, dozens a second); the add-on keeps
track of the large ones only, so it goes on working however long the game runs.

If something looks wrong, an empty file named  usumfix_debug.txt  in the game's folder makes the add-on
write usumfix.log there, with what it saw on the bottom screen.

Notes
-----
- Tested in the Battle Tree (single, double and multi battles, Z-Moves, Mega Evolution) and in a wild
  battle, and the X menu on both its pages, with Vulkan and OpenGL; at Resolution Original (240p), 720p
  and 1080p; with Aspect ratio 16:9, 4:3, Integer scale and Fill screen; in windows from 800x480 to
  2560x1440, including 1920x1200 and 2560x1080.
- The battle lettering is matched against the English version's screens; in another language the commands
  fall back by themselves to cut-out pieces of the bottom screen.
- X and Y's X menu: tested with X Legacy (four options) before the hack had a layout of its own, in the
  bedroom, the cursor on each option, the pointer over them and a click on BAG; with OpenGL and Vulkan
  (lavapipe) on Linux, including Vulkan started by pokemon-oras as its child and with another LD_PRELOAD hook
  beside it. The Windows build compiles; it was not run on Windows.
- X Legacy and Y Legacy: tried with X Legacy, on Linux with OpenGL ES (no GPU): the X menu (four and six
  options; the mouse, the keyboard and a virtual game controller, in both A/B layouts), wild, Double, Triple,
  Multi, Rotation and Horde battles, the map and party box, and the party screen and Bag popups. With Vulkan
  (lavapipe): the party screen and its choices, Options, the Bag's popups, a wild battle and a conversation.
  The target screen has not been seen in a Multi Battle since it was redrawn. Not tried: Y Legacy, Windows
  (the build compiles), a real controller and a Steam Deck.
- While X Legacy's X menu dock is up it covers the 3DS program's on-screen clock.
- Linux: Ultra Sun and Ultra Moon are left alone there for now (settings and all), until their battle
  buttons and X menu have been tried with the Linux program.

Building
--------
    tools/pc/usum-addon/build.sh OUT_DIR            (Windows: OUT_DIR/SDL2.dll)
    tools/pc/usum-addon/build.sh OUT_DIR linux      (Linux: OUT_DIR/usumfix.so)

with glslangValidator (glslang-tools), the Vulkan headers (libvulkan-dev, or VULKAN_INC) and Python 3, and
MinGW-w64's C compiler for Windows or the usual C compiler for Linux. The files:

  usumfix.c      the whole add-on: SDL pass-through on Windows (usumfix.def forwards every export to
                 SDL2_real.dll), the hooks on the program's imports, the OpenGL and Vulkan hooks, the
                 read-back of the bottom screen, the layouts and the shader (OpenGL's GLSL; mkglsl.py makes
                 Vulkan's from it, spv2h.py embeds the SPIR-V).
  usum_masks.h   the battle buttons' lettering and symbols as one-bit coverage, with points to recognise
                 them, traced from pictures of the English game's bottom screen.
  usum_labels.h  the words and arrows on X Legacy and Y Legacy's corner battle buttons, as distance fields in
                 Roboto Condensed Bold; made by gen_labels.py (needs numpy, OpenCV and Pillow):
                     python3 tools/pc/usum-addon/gen_labels.py > tools/pc/usum-addon/usum_labels.h
  usum_glyphs.h  the letters L and R for the X menu's keys, as distance fields; made by gen_glyphs.py from
                 FullDex's Inter Bold (frontend/fonts/ttf/inter-bold.ttf):
                     python3 tools/pc/usum-addon/gen_glyphs.py > tools/pc/usum-addon/usum_glyphs.h
