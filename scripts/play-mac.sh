#!/bin/bash
# Main program of the installed Mac app. scripts/ra3.sh fills in the names between @. Your game files are inside the app; saves and logs are in your Library folder.
set -eu
contents="$(cd "$(dirname "$0")/.." && pwd)"; data="${contents}/Resources/GameData"; home="${HOME}/Library/Application Support/@NAME@"; logs="${HOME}/Library/Logs/@NAME@"; mkdir -p "${home}/Saves" "${logs}"
export RA3_SAVE_DIR="${home}/Saves"
case " $* " in *" -window "*) export RA3_SCREEN="window" ;; *) export RA3_SCREEN="${RA3_SCREEN:-full}" ;; esac
cd "${home}"; exec "${contents}/MacOS/RedAlert3" "${data}/Data/@PROGRAM@" "${data}" "${contents}/Resources/d3dx9_35.dll" > "${logs}/log.txt" 2>&1
