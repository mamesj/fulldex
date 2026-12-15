#!/usr/bin/env bash
set -euo pipefail

if [[ $# == 1 ]]; then
    app_dir=$1
elif command -v kdialog >/dev/null; then
    app_dir=$(kdialog --title "Choose your FullDex folder" --getexistingdirectory "$HOME")
elif command -v zenity >/dev/null; then
    app_dir=$(zenity --file-selection --directory --title="Choose your FullDex folder")
else
    printf 'Usage: bash %s /path/to/FullDex\n' "$0" >&2
    exit 2
fi

tools="${app_dir%/}/ds/builder/tools-linux"
kit="$tools/switch-kit"
for archive in "$tools"/linux-kit/{plat/lib,hgss/lib/heartgold,hgss/lib/soulsilver}/libsim.a; do
    if [[ -f "$archive" && $(head -c 7 -- "$archive") == '!<thin>' ]]; then
        kit="$tools"
        break
    fi
done
if [[ "$kit" == "$tools" && ! -f "$tools/fulldex-tools.txt" ]] ||
   [[ "$kit" != "$tools" && ( ! -f "$kit/fulldex-switchkit.txt" || ! -f "$kit/switch.ld" ) ]]; then
    printf 'No downloaded FullDex builder kit was found in that folder.\n' >&2
    exit 1
fi

name=${kit##*/}
backup=$(mktemp -d "${kit%/*}/$name-old.XXXXXX")
mv -- "$kit" "$backup/$name"
printf 'Builder cache moved to %s\nReopen FullDex and retry the build.\n' "$backup"
