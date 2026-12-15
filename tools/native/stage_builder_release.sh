#!/usr/bin/env bash
# Add cache refresh helpers and checksums to a Native Builder release staging directory.
set -euo pipefail

if [[ $# != 2 || ! $2 =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
    echo "Usage: bash $0 STAGING_DIRECTORY VERSION" >&2
    exit 2
fi

tools=$(cd -- "$(dirname -- "$0")" && pwd)
stage=$(cd -- "$1" && pwd)
version=$2

cd -- "$stage"
for required in "FullDex-Native-Builder-$version.zip" "FullDex-Native-Builder-$version-linux.tar.xz" \
                "FullDex-Native-WinKit-$version.zip" "FullDex-Native-SwitchKit-$version-linux.tar.xz"; do
    if [[ ! -f "$required" ]]; then
        printf 'Missing builder release package: %s\n' "$required" >&2
        exit 1
    fi
done
packages=(FullDex-Native-*-"$version"*.zip FullDex-Native-*-"$version"*.tar.xz)
python3 "$tools/check_native_kit_archives.py" "${packages[@]}"

cp -- "$tools/refresh/Refresh-Native-Builder.sh" .
awk '{ sub(/\r$/, ""); printf "%s\r\n", $0 }' \
    "$tools/refresh/Refresh-Native-Builder-Windows.cmd" > Refresh-Native-Builder-Windows.cmd

sha256sum -- "${packages[@]}" \
    Refresh-Native-Builder.sh Refresh-Native-Builder-Windows.cmd > SHA256SUMS.txt.tmp
mv -- SHA256SUMS.txt.tmp SHA256SUMS.txt
