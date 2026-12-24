#!/bin/bash
# Start a new plugin from a template: scripts/new-plugin.sh "Grain Thing" effect
set -euo pipefail
cd "$(dirname "$0")/.."

name="${1:-}"
kind="${2:-effect}"
if [[ ! "$name" =~ ^[A-Za-z][A-Za-z0-9]*(\ [A-Za-z0-9]+)*$ ]] || [[ "$kind" != effect && "$kind" != instrument ]]; then
    echo "usage: $0 \"Plugin Name\" [effect|instrument]   (letters, digits and single spaces)" >&2
    exit 1
fi

slug=$(tr 'A-Z ' 'a-z-' <<< "$name")
target=$(awk '{ for (i = 1; i <= NF; i++) printf "%s%s", toupper(substr($i, 1, 1)), substr($i, 2) }' <<< "$name")
dir="plugins/$slug"
if [[ -e "$dir" ]]; then
    echo "$dir already exists" >&2
    exit 1
fi

# Hosts tell plugins apart by a four-character code: a capital, then lower-case letters.
n=$(cksum <<< "$slug" | cut -d' ' -f1)
letters=abcdefghijklmnopqrstuvwxyz
while :; do
    code=$(tr a-z A-Z <<< "${letters:n % 26:1}")${letters:n / 26 % 26:1}${letters:n / 676 % 26:1}${letters:n / 17576 % 26:1}
    grep -rqw --include=CMakeLists.txt "PLUGIN_CODE $code" plugins || break
    n=$((n + 1))
done

cp -R "templates/$kind" "$dir"
for file in "$dir"/*; do
    sed -e "s/__NAME__/$name/g" -e "s/__TARGET__/$target/g" -e "s/__SLUG__/$slug/g" -e "s/__CODE__/$code/g" \
        "$file" > "$file.tmp"
    mv "$file.tmp" "$file"
done

echo "Created $dir. Build and install it with: scripts/install.sh $slug"
