set -eu
test "$#" -eq 2
mkdir -p .phase2
dir=$(mktemp -d .phase2/audio.XXXXXXXX)
trap 'rm -f -- "$dir/audio.wav" "$dir/samples"; rmdir "$dir"' EXIT
sox "$2" -r 48000 -c 1 "$dir/audio.wav"
case "${0##*/}" in
    testam.sh)  ./piam -e "$dir/audio.wav" "$dir/samples"; mode=RFA ;;
    testnfm.sh) ./pifm -n "$dir/audio.wav" "$dir/samples"; mode=RF ;;
    testssb.sh) ./pissb -S "$dir/audio.wav" > "$dir/samples"; mode=IQFLOAT ;;
    *) exit 1 ;;
esac
if [ "$1" = "-S" ]; then
    cat "$dir/samples"
else
    sudo ./rpitx -l -i "$dir/samples" -m "$mode" -s 48000 -f "$1"
fi
