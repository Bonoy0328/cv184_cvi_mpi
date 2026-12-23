#!/bin/sh
# Build only the English synthesizer, lexicon and one 16 kHz voice.
set -eu
dest=$1
cross=$2
mkdir -p "$dest"
tar -xJf vendor/flite-2.2-kal16.tar.xz -C "$dest"
cd "$dest"
printf 'LEXES = cmulex\nLANGS = usenglish\nVOXES = cmu_us_kal16\n' >config/ky50.lv
unset MAKEFLAGS MFLAGS MAKEOVERRIDES
CC="${cross}gcc" AR="${cross}ar" RANLIB="${cross}ranlib" ./configure \
   --host=arm-linux-musleabihf --target=arm-linux-musleabihf --with-audio=none --disable-shared --with-langvox=ky50
for dir in include src lang; do make -j1 -C "$dir"; done
touch ready
