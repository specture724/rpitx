#!/bin/sh

set -eu
test "$#" -eq 2
mkdir -p .phase2
picture=$(mktemp .phase2/martin.XXXXXXXX)
trap 'rm -f -- "$picture"' EXIT
convert "$2" -resize '320x256!' -depth 8 "rgb:$picture"
sudo ./pisstv "$picture" "$1"
