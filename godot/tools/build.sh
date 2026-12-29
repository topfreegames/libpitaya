#!/bin/sh
# tools/build.sh linux|android|macos|ios: builds the library of the addon for one platform into addons/pitaya/bin.
#
# Needs: git, scons, CMake 3.7 or newer, for Android the NDK 29.0.14206865 (ANDROID_HOME), for macOS and iOS a Mac with Xcode.
# OPENSSL  a folder in the form of deps/openssl (default: this one)
# CMAKE    the command of CMake (default: cmake)
# JOBS     parallel jobs (default: one for each core)
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
libpitaya=$(cd "$root/.." && pwd)
openssl=$(cd "${OPENSSL:-$libpitaya/deps/openssl}" && pwd)
jobs=${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || nproc)}
ndk=29.0.14206865
cd "$root"

# library <folder below build/> <folder with libssl.a> <options of scons> -- [options of CMake]
library() {
	built="$root/build/$1" ssl="$openssl/$2" options=$3
	shift 4
	# CMake 4 needs the policy version for the CMakeLists.txt of libuv. Only the static libraries, not the tests.
	# shellcheck disable=SC2086
	${CMAKE:-cmake} -S "$libpitaya" -B "$built" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DPITAYA_OPENSSL_DIR="$openssl" \
		-DCMAKE_POLICY_VERSION_MINIMUM=3.5 "$@"
	targets="pitaya uv_a"
	[ ! -d "$built/deps/zlib" ] || targets="$targets zlibstatic"
	# shellcheck disable=SC2086
	${CMAKE:-cmake} --build "$built" --parallel "$jobs" --target $targets
	# shellcheck disable=SC2086
	scons -j"$jobs" target=template_release $options LIBPITAYA_BUILD="$built" OPENSSL="$ssl"
}

android() {
	library "android-$1" "android/lib/$2" "platform=android arch=$1 ndk_version=$ndk" -- -DANDROID_ABI="$2" -DANDROID_PLATFORM=android-24 \
		-DCMAKE_TOOLCHAIN_FILE="$ANDROID_HOME/ndk/$ndk/build/cmake/android.toolchain.cmake"
}

sh tools/godot_cpp.sh
case "${1:-}" in
linux)
	library linux-x86_64 linux/lib "platform=linux arch=x86_64" --
	;;
android)
	android arm64 arm64-v8a
	android arm32 armeabi-v7a
	;;
macos)
	library macos mac-universal/lib "platform=macos arch=universal" --
	;;
ios)
	toolchain="$(xcode-select -p)/Toolchains/XcodeDefault.xctoolchain"
	library ios-arm64 ios/lib "platform=ios arch=arm64 IOS_TOOLCHAIN_PATH=$toolchain" -- -DPLATFORM=OS64 -DDEPLOYMENT_TARGET=15.0 \
		-DCMAKE_TOOLCHAIN_FILE="$libpitaya/cmake/ios.toolchain.cmake"
	# One static library with all but OpenSSL: an app can have its own one, and links it itself.
	libtool -static -o build/ios/libpitaya_godot.a build/ios/libpitaya_godot.arm64.a godot-cpp/bin/libgodot-cpp.ios.template_release.arm64.a \
		build/ios-arm64/libpitaya-ios.a build/ios-arm64/deps/libuv-1.44.2/libuv_a.a
	rm -rf addons/pitaya/bin/ios/libpitaya_godot.ios.xcframework
	mkdir -p addons/pitaya/bin/ios
	xcodebuild -create-xcframework -library build/ios/libpitaya_godot.a -output addons/pitaya/bin/ios/libpitaya_godot.ios.xcframework
	;;
*)
	echo "usage: $0 linux|android|macos|ios" >&2
	exit 2
	;;
esac
