#!/bin/bash
# Build one plugin and install it for this user (macOS): scripts/install.sh beat-rearranger
# If the plugin has been renamed, list its former names in plugins/<plugin>/old-names.txt, one per
# line, and the copies installed under those names are removed.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ -d .venv/bin ]]; then PATH="$PWD/.venv/bin:$PATH"; fi

slug="${1:-}"
if [[ -z "$slug" || ! -f "plugins/$slug/CMakeLists.txt" ]]; then
    echo "usage: $0 <plugin>   where <plugin> is one of:" $(ls plugins) >&2
    exit 1
fi

cmake -S . -B build -G Ninja > /dev/null
ninja -C build "plugins/$slug/all"

installed=0
while IFS= read -r bundle; do
    case "$bundle" in
        *.component) dest=~/Library/Audio/Plug-Ins/Components ;;
        *.vst3)      dest=~/Library/Audio/Plug-Ins/VST3 ;;
    esac
    mkdir -p "$dest"
    rsync -a --delete "$bundle" "$dest/"
    echo "Installed $dest/$(basename "$bundle")"
    installed=1
done < <(find "build/plugins/$slug" -path '*_artefacts/Release/*' \( -name '*.component' -o -name '*.vst3' \) -prune)

if [[ $installed = 0 ]]; then
    echo "No plugin was built. Is JUCE in third_party/JUCE? See README.md." >&2
    exit 1
fi

# Clear out copies installed under a former name.
if [[ -f "plugins/$slug/old-names.txt" ]]; then
    while IFS= read -r old || [[ -n "$old" ]]; do
        [[ "$old" =~ ^[A-Za-z0-9][A-Za-z0-9\ ]*$ ]] || continue
        for bundle in ~/Library/Audio/Plug-Ins/Components/"$old.component" ~/Library/Audio/Plug-Ins/VST3/"$old.vst3"; do
            if [[ -d "$bundle" ]]; then
                rm -rf "$bundle"
                echo "Removed $bundle"
            fi
        done
    done < "plugins/$slug/old-names.txt"
fi

# Make macOS notice a new or changed Audio Unit.
killall -9 AudioComponentRegistrar 2> /dev/null || true
echo "Rescan plugins in your host, or restart it, to load the new version."
