#!/bin/sh
# Copyright 2026 the IVX authors. GPL-3.0-or-later.
# The stand-in's clips, made by us from ffmpeg's own test pattern (testsrc2): 30 s at 30 frames a second, H.264 baseline,
# Annex B, no sound. Committed because each is under 2 MB; this remakes them.
set -eu
cd "$(dirname "$0")"
make() { ffmpeg -hide_banner -loglevel error -y -f lavfi -i "testsrc2=size=$1:rate=30:duration=30" -c:v libx264 \
  -profile:v baseline -level 3.1 -pix_fmt yuv420p -preset veryslow -crf "$2" -g 60 -bsf:v h264_mp4toannexb -f h264 "clip-$1.h264"; }
make 800x480 38
make 1280x720 40
ls -l clip-*.h264
