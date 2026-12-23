#!/bin/bash
# Renders and draws shots: run.sh scene_march.py march   (set CONCEPT_TMP first; CONCEPT_SCALE=50 for a preview)
B="/c/Program Files/Blender Foundation/Blender 5.3"
"$B/blender.exe" -b --python-exit-code 1 --python "$1" -- "$2" 2>&1 | grep -v -i "warn\|saved\|fra:\|^$\|quit\|hash" && "$B/5.3/python/bin/python.exe" draw.py "$2"
