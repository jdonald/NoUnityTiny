#!/usr/bin/env bash
# NoUnityTiny convenience wrapper:
#   ./nut build <UnityProjectDir|SampleName> [builder args...]
#   ./nut play  <SampleName> [player args...]
#   ./nut gif   <SampleName> <out.gif> [player args...]
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
SAMPLES="${TINY_SAMPLES:-$ROOT/../ProjectTinySamples}"

cmd="${1:-help}"; shift || true
case "$cmd" in
  build)
    proj="$1"; shift
    [ -d "$proj" ] || proj="$SAMPLES/$proj"
    exec python3 "$ROOT/builder/build.py" "$proj" "$@"
    ;;
  play)
    name="$1"; shift
    exec "$ROOT/runtime/build/nutplayer" --data "$ROOT/out/$name/data" "$@"
    ;;
  gif)
    name="$1"; out="$2"; shift 2
    exec "$ROOT/runtime/build/nutplayer" --data "$ROOT/out/$name/data" \
         --record "$out" --seconds 8 --fps 20 --size 480x270 "$@"
    ;;
  *)
    sed -n '2,5p' "$0"; exit 1
    ;;
esac
