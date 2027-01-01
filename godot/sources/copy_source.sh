#!/bin/sh
# Writes the folder source/ of the package: the source of the libraries in bin/, and the help of each class as a file. A person or an agent of a game reads them
# there. Run it after build.sh, from the same commit. Git does not have the folder.
set -eu

cd "$(dirname "$0")/../.."
source=godot/packages/com.wildlifestudios.pitaya/source
commit=$(git rev-parse HEAD)
rm -rf "$source"
mkdir -p "$source/libpitaya"
# The files that Git has, thus no output of a build.
git ls-files godot/sources/extension include src | while IFS= read -r file; do
	case $file in
	godot/*) copy=$source/${file#godot/sources/} ;;
	*) copy=$source/libpitaya/$file ;;
	esac
	mkdir -p "$(dirname "$copy")"
	cp "$file" "$copy"
done
# The editor does not read a folder with this file, and no export takes it.
touch "$source/.gdignore"
cat > "$source/README.md" <<EOF
# The source of the libraries in \`bin/\`

It is from the commit [\`$commit\`](https://github.com/topfreegames/libpitaya/tree/$commit), and it is here only to read. The game does not
compile it, and a change here changes nothing in the game.

| To know | Read |
|---|---|
| what a class, a function, a signal or a constant does | \`extension/doc_classes/*.xml\`, the same text as the help of the editor (F1) |
| how \`PitayaClient\` calls libpitaya, and when a function of the game runs | \`extension/pitaya_client.cpp\` |
| how an error of the server becomes a \`PitayaError\` | \`extension/pitaya_error.cpp\` |
| what libpitaya offers | \`libpitaya/include/pitaya.h\` |
| the requests, the time limits and the reconnection | \`libpitaya/src/pc_pitaya.c\`, \`libpitaya/src/pc_trans.c\` and \`libpitaya/src/tr/uv/\` |
EOF
