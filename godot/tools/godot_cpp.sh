#!/bin/sh
# Puts godot-cpp at the pinned commit into godot/godot-cpp (git-ignored). The SConstruct builds it from there.
set -eu

url=https://github.com/godotengine/godot-cpp.git
commit=8f5fd84de8d5f533c5f72bb438e9e5cb8b029137
dir=$(cd "$(dirname "$0")/.." && pwd)/godot-cpp

if [ "$(git -C "$dir" rev-parse HEAD 2>/dev/null)" = "$commit" ]; then
	exit 0
fi
rm -rf "$dir"
git init -q "$dir"
git -C "$dir" fetch -q --depth 1 "$url" "$commit"
git -C "$dir" -c advice.detachedHead=false checkout -q FETCH_HEAD
