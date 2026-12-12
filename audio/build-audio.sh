#!/bin/sh
# Build PAL playback tools with the SM8650 ABI and install them into
# skyward-pack tools/ so they land on the recovery ramdisk at /system/bin.
set -e
DIR=$(cd "$(dirname "$0")" && pwd)
SKYWARD=$(cd "$DIR/../skyward" && pwd)
CC=/home/snowwolf725/android-ndk-r30/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android30-clang
cd "$DIR"
"$CC" -O2 -Wall -o agmplay agmplay.c -ldl
"$CC" -O2 -Wall -o palplay palplay.c -ldl
cp agmplay "$SKYWARD/tools/agmplay"
cp palplay "$SKYWARD/tools/palplay"
echo "built and installed agmplay + palplay into $SKYWARD/tools/"
