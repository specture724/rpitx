#!/bin/sh

raspistill -w 320 -h 256 -o picture.jpg -t 1
convert picture.jpg -resize 320x256! -flip -quantize YUV -dither FloydSteinberg -colors 4 \
  -interlace partition picture.yuv
if [ -n "${2:-}" ]; then
	sudo ./spectrumpaint picture.Y "$1" 100000 "$2"
else
	sudo ./spectrumpaint picture.Y "$1" 100000
fi

#convert -depth 8 picture.jpg picture.rgb

#sudo ./pisstv picture.rgb 144.5e6
