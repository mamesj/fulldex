"""Hand the actual CMake/SDL link inputs to Xcode for its Swift + App Intents link."""
from pathlib import Path
import shlex
import subprocess
import sys

build = Path(sys.argv[1]).resolve()
commands = subprocess.check_output(['ninja', '-t', 'commands', 'ssrecomp'], cwd=build, text=True)
links = []
for command in commands.splitlines():
    if ' -o ssrecomp.app/ssrecomp ' not in command and ' -o ssrecomp ' not in command:
        continue
    args = shlex.split(command)
    out = args.index('-o')
    if args[out+1] not in ('ssrecomp.app/ssrecomp', 'ssrecomp'):
        continue
    first = next(i for i, word in enumerate(args[:out]) if word.endswith('.o'))
    if not all(x.endswith('.o') for x in args[first:out]):
        raise SystemExit('Unexpected CMake object list')
    rest = args[out+2:]
    links.append(args[first:out] + rest[:rest.index('&&') if '&&' in rest else len(rest)])
if len(links) != 1:
    raise SystemExit(f'Expected one ssrecomp link, got {len(links)}')
inputs = links[0]
for required in ('ios_shortcuts.mm.o', 'pc_launcher.cpp.o', 'main.cpp.o', 'libSDL2.a'):
    if not any(word.endswith('/' + required) for word in inputs):
        raise SystemExit(f'Missing device link input {required}')
with (build / 'FullDex.rsp').open('w') as f:
    for word in inputs:
        if word.endswith("/ios_no_intents.cpp.o"):
            continue  # The app links the real Swift refresh function.
        if not word.startswith('-') and word.endswith(('.o', '.a', '.dylib', '.tbd')):
            word = str((build / word).resolve(strict=True))
        print(shlex.quote(word), file=f)
