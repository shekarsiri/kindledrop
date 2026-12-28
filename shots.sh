#!/bin/sh
# Renders every sample screen into the folder given (no Kindle needed), all at once.
out=${1:?usage: shots.sh FOLDER}; mkdir -p "$out"
for w in library series sending dest sent list locked loading sort empty confirm working twice outside ask-move one-move ask-clean cleaning choose read read-choose series-list marked marked-list marked-light marked-none ask-folder new-folder ask-delete gone gone-light wrong repairing gaps readme-library readme-light readme-series readme-move drop unplugged nokindle light; do
    "$(dirname "$0")/build/preview" $w --headless-render "$out/$w.png" --frames 3 >"$out/$w.log" 2>&1 || echo "$w failed" &
done
wait
