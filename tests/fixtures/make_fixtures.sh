#!/bin/sh
# Regenerates tests/fixtures/*.wav|*.ogg. Needs MSYS2 MINGW64 gcc + mingw-w64-x86_64-libvorbis.
set -e
export PATH="/c/msys64/mingw64/bin:$PATH"
cd "$(dirname "$0")"
gcc -O2 -o gen_wav.exe gen_wav.c -lm
gcc -O2 -o make_ogg.exe make_ogg.c -lvorbisenc -lvorbis -logg -lm
./gen_wav.exe ramp ramp_48k.wav 48000 20000
./gen_wav.exe ramp ramp_44k.wav 44100 20000
./gen_wav.exe tone tone_44k.wav 44100 88200 440
./make_ogg.exe tone_44k.wav untagged.ogg
./make_ogg.exe tone_44k.wav tagged_start_len.ogg LOOPSTART=22050 LOOPLENGTH=44100
./make_ogg.exe tone_44k.wav tagged_start_end.ogg LOOPSTART=1000 LOOPEND=50000
./make_ogg.exe tone_44k.wav tagged_lowercase.ogg loopstart=500 looplength=1000
./make_ogg.exe tone_44k.wav tagged_bad.ogg LOOPSTART=abc
./make_ogg.exe tone_44k.wav tagged_bad_start_valid_end.ogg LOOPSTART=abc LOOPEND=50000
./make_ogg.exe tone_44k.wav tagged_out_of_range.ogg LOOPSTART=10 LOOPEND=999999999
rm -f gen_wav.exe make_ogg.exe tone_44k.wav
ls -la *.wav *.ogg
