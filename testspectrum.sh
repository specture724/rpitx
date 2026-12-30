#!/bin/sh

convert "$2" -resize 320x256! -flip -quantize YUV -dither FloydSteinberg -colors 16 \
  -interlace partition picture.yuv
if [ -n "${3:-}" ]; then
	sudo ./spectrumpaint picture.Y "$1" 100000 "$3"
else
	sudo ./spectrumpaint picture.Y "$1" 100000
fi
