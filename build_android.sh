#!/bin/bash
# uso: build_android.sh <ABI> <compilador-base>   (necesita ANDROID_NDK_HOME o CXX/CC)
set -e
ROOT="$PWD"
T="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin"
CXX=${CXX:-$T/$2-clang++}; CC=${CC:-$T/$2-clang}
if [ ! -d fceux ]; then
  git clone https://github.com/TASEmulators/fceux
  git -C fceux checkout -q 1b130ac
  ( cd fceux && find src -type f \( -name "*.cpp" -o -name "*.h" -o -name "*.c" -o -name "*.inc" \) -exec sed -i 's/\r$//' {} + && git apply --whitespace=nowarn "$ROOT/android.patch" )
fi
cd fceux/src; OUT="$ROOT/out/$1"; mkdir -p "$OUT/obj"; n=0
for f in $(ls *.cpp | grep -v lua-engine) boards/*.cpp input/*.cpp utils/*.cpp boards/*.c utils/*.c "$ROOT/m666_libretro.cpp"; do
  n=$((n+1)); o="$OUT/obj/$n.o"
  case $f in
    *.c) $CC -O2 -fPIC -fsigned-char -w -I. -c "$f" -o "$o" ;;
    *) $CXX -O2 -fPIC -fsigned-char -w -std=c++17 -Wno-c++11-narrowing -DPSS_STYLE=1 -DHAVE_ASPRINTF -I. -Idrivers -I"$ROOT" -include "$ROOT/compat.h" -c "$f" -o "$o" ;;
  esac
done
$CXX -shared -static-libstdc++ -Wl,--no-undefined -Wl,-z,max-page-size=16384 -o "$OUT/fceux_m666_libretro_android.so" "$OUT"/obj/*.o -lz
