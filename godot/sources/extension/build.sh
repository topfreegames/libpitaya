#!/bin/sh
# Builds the GDExtension into the bin/ of the package, for each system in the arguments: `build.sh macos ios`. libpitaya, libuv, zlib and OpenSSL are inside, from
# the sources in this repository. All of them need SCons, CMake, Perl and Make, and:
#   macos, ios      a Mac with Xcode
#   android         ANDROID_HOME: the Android SDK, with the NDK below
#   linux, windows  Linux for x86_64, with the compilers aarch64-linux-gnu-g++ and x86_64-w64-mingw32-g++ (the one with POSIX threads)
#   web             Emscripten
# JOBS: the number of parallel jobs (default: one for each core).
set -eu

GODOT_CPP_COMMIT=7d69bf214ce5f4bd2a75ce9047f606bdd536e679
NDK=29.0.14206865   # The one of Godot 4.8.
MIN_ANDROID=24
MIN_IOS=15.0
MIN_MACOS=11.0
OPENSSL_VERSION=1.1.1q
cd "$(dirname "$0")"
root=$(cd ../../.. && pwd)
package=$(cd ../../packages/com.wildlifestudios.pitaya && pwd)
bin=$package/bin
jobs=${JOBS:-$(getconf _NPROCESSORS_ONLN)}
export GODOT_CPP="$PWD/build/godot-cpp"

if [ "$(git -C "$GODOT_CPP" rev-parse HEAD 2>/dev/null)" != "$GODOT_CPP_COMMIT" ]; then
	rm -rf "$GODOT_CPP"
	git init -q "$GODOT_CPP"
	git -C "$GODOT_CPP" fetch -q --depth 1 https://github.com/godotengine/godot-cpp.git "$GODOT_CPP_COMMIT"
	git -C "$GODOT_CPP" checkout -q FETCH_HEAD
fi

# The headers of libpitaya, with the version of this package: each handshake tells it to the server.
mkdir -p build/include
cp "$root"/include/*.h build/include/
sed -n 's/^  "version": "\([0-9]*\)\.\([0-9]*\)\.\([0-9]*\)-*\(.*\)",$/#define PC_VERSION_MAJOR \1\
#define PC_VERSION_MINOR \2\
#define PC_VERSION_REVISION \3\
#define PC_VERSION_SUFFIX "\4"/p' "$package/package.json" > build/include/pitaya_version.h

# <name> <target of OpenSSL> [<options of OpenSSL> ...]: build/openssl/<name>/libssl.a and libcrypto.a. The compiler is in CC, and its tools in AR and RANLIB.
build_openssl() {
	folder=build/openssl/$1
	shift
	if [ ! -f "$folder/done" ]; then
		rm -rf "$folder"
		mkdir -p "$folder"
		tar -xzf "$root/deps/openssl-$OPENSSL_VERSION.tar.gz" -C "$folder" --strip-components=1
		(cd "$folder" && perl Configure "$@" no-shared no-tests no-engine no-dso no-async no-ui-console >/dev/null &&
			make -s build_generated >/dev/null && make -s -j"$jobs" libssl.a libcrypto.a >/dev/null)
		touch "$folder/done"
	fi
}

# <name> <name of the OpenSSL> [<options of CMake> ...]: build/c/<name>/libpitaya.a and libuv/libuv_a.a.
build_c() {
	name=$1 openssl=$PWD/build/openssl/$2
	shift 2
	# CMake 4 needs the policy version for the CMakeLists.txt of libuv.
	cmake -S . -B "build/c/$name" -DCMAKE_BUILD_TYPE=MinSizeRel -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DPITAYA_INCLUDE="$PWD/build/include" -DOPENSSL_INCLUDE="$openssl/include" "$@" >/dev/null
	cmake --build "build/c/$name" --parallel "$jobs"
}

# <system> <architecture> <the file in bin/> <options of godot-cpp ...>
build() {
	system=$1 arch=$2 file=$3
	shift 3
	mkdir -p "build/$system.$arch" "$bin/$system"
	C_LIBRARIES="$PWD/build/c/$system.$arch" OPENSSL="$PWD/build/openssl/$system.$arch" OUT="$PWD/build/$system.$arch/$file" \
		scons -j"$jobs" platform="$system" arch="$arch" target=template_release optimize=size build_profile="$PWD/build_profile.json" "$@"
	cp "build/$system.$arch/$file" "$bin/$system/"
}

build_macos() {
	for arch in arm64 x86_64; do
		CC="clang -arch $arch -mmacosx-version-min=$MIN_MACOS" build_openssl "macos.$arch" "darwin64-$arch-cc"
	done
	mkdir -p build/openssl/macos.universal
	cp -R build/openssl/macos.arm64/include build/openssl/macos.universal/
	for library in libssl.a libcrypto.a; do
		lipo -create "build/openssl/macos.arm64/$library" "build/openssl/macos.x86_64/$library" -output "build/openssl/macos.universal/$library"
	done
	build_c macos.universal macos.universal "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=$MIN_MACOS
	build macos universal libpitaya.dylib macos_deployment_target=$MIN_MACOS
}

# <architecture of godot-cpp> <ABI of Android> <name of the compiler> <target of OpenSSL>
build_android() {
	tools=$(echo "$ANDROID_HOME/ndk/$NDK/toolchains/llvm/prebuilt"/*/bin)
	CC="$tools/$3$MIN_ANDROID-clang" AR="$tools/llvm-ar" RANLIB="$tools/llvm-ranlib" build_openssl "android.$1" "$4"
	build_c "android.$1" "android.$1" -DCMAKE_TOOLCHAIN_FILE="$ANDROID_HOME/ndk/$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI="$2" \
		-DANDROID_PLATFORM=android-$MIN_ANDROID
	build android "$1" "libpitaya.$1.so" ndk_version="$NDK"
}

# <iphoneos or iphonesimulator> <the end of the target> <the end of the name in godot-cpp> <options of godot-cpp ...>
build_ios() {
	sdk=$1 target=arm64-apple-ios$MIN_IOS$2 suffix=$3
	shift 3
	# -fno-common: OpenSSL has a variable with no value, and the link below cannot hide the name of such a one.
	CC="$(xcrun --sdk "$sdk" -f clang) -target $target -isysroot $(xcrun --sdk "$sdk" --show-sdk-path) -fno-common" build_openssl "$sdk" darwin64-arm64-cc
	build_c "$sdk" "$sdk" -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="$sdk" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=$MIN_IOS
	folder=$PWD/build/$sdk
	mkdir -p "$folder"
	# godot-cpp takes /Applications/Xcode.app without this.
	OUT="$folder/libparts.a" scons -j"$jobs" platform=ios arch=arm64 target=template_release optimize=size build_profile="$PWD/build_profile.json" \
		ios_min_version=$MIN_IOS IOS_TOOLCHAIN_PATH="$(xcode-select -p)/Toolchains/XcodeDefault.xctoolchain" "$@"
	# Each static GDExtension brings its own godot-cpp, and an app can have a second OpenSSL. In such an app, the link gives no error, and all parts use the copy
	# that is first in the link. Thus this makes one object of all that we bring, with only one name that the app can see.
	xcrun --sdk "$sdk" clang++ -target "$target" -r -nostdlib -Wl,-exported_symbol,_pitaya_init -Wl,-force_load,"$folder/libparts.a" \
		"$GODOT_CPP/bin/libgodot-cpp.ios.template_release.arm64$suffix.a" "build/c/$sdk/libpitaya.a" "build/c/$sdk/libuv/libuv_a.a" \
		"build/openssl/$sdk/libssl.a" "build/openssl/$sdk/libcrypto.a" -o "$folder/pitaya.o"
	rm -f "$folder/libpitaya_godot.a"
	xcrun --sdk "$sdk" ar -crs "$folder/libpitaya_godot.a" "$folder/pitaya.o"
	names=$(xcrun nm -gUj "$folder/libpitaya_godot.a" | grep '^_')
	[ "$names" = _pitaya_init ] || { echo "$sdk: the library has more names than its entry:"; echo "$names" | head; exit 1; }
}

# The computer of a game team does not have the libraries of the compiler, and its Linux can be older than this one.
check_libraries() {
	case $1 in
	linux)
		names=$(readelf --wide --dyn-syms "$bin"/linux/*.so | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -1)
		[ "$(printf '%s\nGLIBC_2.34\n' "$names" | sort -V | tail -1)" = GLIBC_2.34 ] ;;   # The one that the editor needs.
	windows)
		names=$(x86_64-w64-mingw32-objdump -p "$bin"/windows/*.dll | sed -n 's/.*DLL Name: //p' | sort -u)
		! echo "$names" | grep -vixE '(kernel32|msvcrt|ws2_32|crypt32|iphlpapi|userenv|psapi|advapi32|user32|api-ms-win-crt-.*)\.dll' ;;
	esac || { echo "$1: the library needs $names"; exit 1; }
}

for system in "$@"; do
	case $system in
	macos)
		build_macos ;;
	ios)
		build_ios iphoneos "" ""
		build_ios iphonesimulator -simulator .simulator ios_simulator=yes
		rm -rf "$bin/ios"
		xcodebuild -create-xcframework -library build/iphoneos/libpitaya_godot.a -library build/iphonesimulator/libpitaya_godot.a -output "$bin/ios/pitaya.xcframework" ;;
	android)
		build_android arm64 arm64-v8a aarch64-linux-android linux-aarch64
		build_android arm32 armeabi-v7a armv7a-linux-androideabi linux-armv4
		build_android x86_64 x86_64 x86_64-linux-android linux-x86_64
		build_android x86_32 x86 i686-linux-android linux-x86 ;;
	linux)
		build_openssl linux.x86_64 linux-x86_64
		build_c linux.x86_64 linux.x86_64
		build linux x86_64 libpitaya.x86_64.so
		build_openssl linux.arm64 linux-aarch64 --cross-compile-prefix=aarch64-linux-gnu-
		build_c linux.arm64 linux.arm64 -DCMAKE_SYSTEM_NAME=Linux -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc
		# godot-cpp has no option for a different compiler on Linux: it takes the first `g++` of PATH.
		mkdir -p build/arm64
		for tool in gcc g++ gcc-ar gcc-ranlib; do ln -sf "$(command -v "aarch64-linux-gnu-$tool")" "build/arm64/$tool"; done
		(PATH="$PWD/build/arm64:$PATH" && build linux arm64 libpitaya.arm64.so)
		check_libraries linux ;;
	windows)
		build_openssl windows.x86_64 mingw64 --cross-compile-prefix=x86_64-w64-mingw32-
		build_c windows.x86_64 windows.x86_64 -DCMAKE_SYSTEM_NAME=Windows -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc
		build windows x86_64 libpitaya.x86_64.dll use_mingw=yes
		check_libraries windows ;;
	web)
		build web wasm32 libpitaya.wasm ;;
	*)
		echo "$system: not a system of this library"; exit 1 ;;
	esac
done
