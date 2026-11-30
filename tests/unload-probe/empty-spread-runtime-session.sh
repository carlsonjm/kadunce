#!/usr/bin/env bash
# CARD-LIFECYCLE.md § Spread: with nothing open Spread still opens, empty, and
# ends as any Spread does or with a press off the panels; the last card closed
# from Spread leaves it open and empty; a window opened there becomes Active.
#
# Needs the tablet fixture. Every check is reported.
set -uo pipefail
[[ ${XDG_RUNTIME_DIR:-} == /tmp/kadunce-unload-*/runtime ]] || exit 1
probe() { qdbus6 org.kde.KWin /UnloadProbe "$@"; }
client() { qdbus6 co.goodinput.UnloadClient /Client "$@"; }
kad() { qdbus6 org.kde.KWin /Kadunce "$@"; }
stage() { kad workspaceContext | jq -r ".cardStage.$1"; }
failures=0
check() {
    local name=$1; shift
    if "$@" >/dev/null 2>&1; then echo "ok: $name"; else echo "FAIL: empty spread: $name" >&2; failures=$((failures + 1)); fi
}
is() { test "$1" = "$2"; }
escape() { probe key 1 0; }
tap() { probe down 91 "$1" "$2"; sleep .05; probe up 91; }
for attempt in {1..40}; do
    if qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.loadEffect kadunce_unload_probe; then break; fi
    sleep .1
done
probe pointer 600 400
"${KADUNCE_UNLOAD_PROBE_BUILD}/bin/unload-client" &
client_pid=$!
trap 'kill "$client_pid" 2>/dev/null || true' EXIT
sleep 1
# The client's own window goes, so nothing is open; it stays to open others.
client hideMain
sleep .3
qdbus6 org.kde.KWin /Effects org.kde.kwin.Effects.loadEffect kwin4_effect_kadunce
sleep .8

for way in showActive escape tap; do
    kad showCardLine
    sleep .6
    check "$way: Spread opens with nothing open" is "$(stage presentation)" cardLine
    check "$way: it says it is empty" is "$(stage spreadEmpty)" true
    case $way in
        showActive) kad showActive ;;
        escape) escape ;;
        tap) tap 600 400 ;;
    esac
    sleep .6
    check "$way: the empty Spread ends" test "$(stage presentation)" != cardLine
done

kad showCardLine
sleep .6
client colouredCompanion 'Arrival' 2980b9 500 360
sleep 1.6
check "a window opened in an empty Spread becomes Active" is "$(stage presentation)" active
check "Spread is no longer empty" is "$(stage spreadEmpty)" false

kad showCardLine
sleep .6
client closeCompanion 'Arrival'
sleep .8
check "the last card closed from Spread leaves Spread open" is "$(stage presentation)" cardLine
check "and empty" is "$(stage spreadEmpty)" true
kad showActive
sleep .6

(( failures == 0 )) || exit "$failures"
echo 'PASS: Spread opens and closes with nothing open, and its last card leaves it open and empty'
