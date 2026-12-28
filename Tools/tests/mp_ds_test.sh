#!/usr/bin/env bash
# GAME slot: dedicated server test for Open Stations (DEV package). The server loads OSMPTest (the world saved at the end
# of mp_listen_test.ps1: every base and piece of the showcase), a GameCopy client joins and logs its replicated view
# every 5 s ("[OSClient]", -OpenStationsClientWatch). Through the HTTPS API the server then dumps its status and runs
# the lights at night with and without power (OpenStations.Dev.Lights), so the client's view shows them turning on and
# off. Covers: loading a save with our pieces (links resolved again), replication to a remote client, lights.
# --world=crane|over|under loads OSMPTest_<world> instead (saved by mp_listen_test.ps1 -Mode <world>: a freight and a fluid
# train at two of those bases each): both trains dock again and the client must see each base's transfer. No lights there.
#
# Usage: mp_ds_test.sh windows|linux [--world=showcase|crane|over|under] [--no-testhelper]
# Mods on server and client must match: GameCopy's mods that the server doesn't have are moved aside for the test and
# put back at the end (also after an error: trap). Everything this test adds is removed again: the mod on both sides,
# the test saves (only files this test added), and the server's and GameCopy's Configs folders are restored.
# TestHelper (Misc Mods, dev/test only; RequiredOnRemote false) goes on the CLIENT only, after the park loop, and the
# client starts with -TestHelperNoActivate so it never takes the user's focus (orchestrator FOCUS-ROLLOUT.md). This
# doubles as TestHelper's join test: a client with it must join a server without it. --no-testhelper skips it (rerun
# if that join is refused).
set -u
TARGET="${1:-windows}"; [ $# -gt 0 ] && shift
USE_TH=1; WORLD=showcase
for a in "$@"; do
  case $a in
    --no-testhelper) USE_TH=0;;
    --world=showcase|--world=crane|--world=over|--world=under) WORLD=${a#--world=};;
    *) echo "!! unknown argument $a"; exit 1;;
  esac
done
TH_ZIP=/m/Satismod/sfmod-fixes/Saved/ArchivedPlugins/TestHelper/TestHelper-0.1.0-dev.7-Windows.zip   # versioned copy: later TestHelper builds don't overwrite it
TH_SHA256=1f60ce7d7efb8ae0d26c16ed2d85e605481ae70ab2b50e1a671a2aa91fc0d657   # 0.1.0-dev.7
DS=/m/Satismod/tools/ds.sh
export DS_DIR="${DS_DIR:-M:/Satismod/PatchCheck/DS-new}"
# The zips under test: the build output by default, or a pinned copy (OS_ZIP_DIR) that no later build overwrites.
ARCHIVE="${OS_ZIP_DIR:-/m/Satismod/sfmod-openstations/Saved/ArchivedPlugins/OpenStations}"
OUT=/m/Satismod/BuildTemp/openstations-tests/mp-ds-$TARGET
TEST_SAVE=OSMPTest; [ $WORLD = showcase ] || TEST_SAVE=OSMPTest_$WORLD
TEST_SESSION=OpenStationsMPHost          # session name inside the save (its autosaves use it)
SAVE_SRC=/m/Satismod/BuildTemp/openstations-tests/mp-listen/$TEST_SAVE.sav
GAMECOPY=/m/Satismod/GameCopy-1.2.5.1
GAMECOPY_WIN="$(cygpath -w "$GAMECOPY")"
CLIENT_USERDIR=M:/Satismod/OpenStationsMPClientUser
CLIENT_LOG=/m/Satismod/OpenStationsMPClientUser/Saved/Logs/FactoryGame.log
PARK=/m/Satismod/BuildTemp/openstations-tests/parked-client-mods
LINUX_DS_DIR=/mnt/m/Satismod/PatchCheck/DS-new-linux
SAVES="$(cygpath "$LOCALAPPDATA")/FactoryGame/Saved/SaveGames"
HERE_WIN="$(cygpath -w "$(dirname "$0")")"
wsl_run() { MSYS_NO_PATHCONV=1 wsl.exe -d EasyDDLinux -u ubuntu -- bash -c "$1" < /dev/null 2>&1 | tr -d '\0'; }
cmd() { echo "> $*"; bash "$DS" cmd "$*"; }
kill_client() {
  powershell.exe -NoProfile -Command "Get-Process FactoryGameSteam*, CrashReportClient*, crashpad_handler -ErrorAction SilentlyContinue | Where-Object { \$_.Path -like '$GAMECOPY_WIN*' } | Stop-Process -Force"
}
# Call repeatedly: the splash window is replaced by the game window, which opens on-screen again.
offscreen() { powershell.exe -NoProfile -ExecutionPolicy Bypass -Command ". '$HERE_WIN\\ostest_common.ps1'; Hide-GameWindows '$GAMECOPY_WIN'" >/dev/null 2>&1; }
# "none", or why a changed server list can be the user's own (Get-RealGameUse in ostest_common.ps1); empty if the check fails.
real_game_use() { powershell.exe -NoProfile -ExecutionPolicy Bypass -Command ". '$HERE_WIN\\ostest_common.ps1'; Get-RealGameUse ([DateTimeOffset]::FromUnixTimeSeconds($SERVERLIST_TAKEN).LocalDateTime)" 2>/dev/null | tr -d '\r'; }
# Defined before the trap: the cleanup uses them even after an early exit (set -u).
SERVER_SAVES="$SAVES/server"
LINUX_SAVES='$HOME/.config/Epic/FactoryGame/Saved/SaveGames/server'
server_log() { :; }
unzip_to() { powershell.exe -NoProfile -Command "Expand-Archive -LiteralPath '$(cygpath -w "$1")' -DestinationPath '$(cygpath -w "$2")'" ; }

if powershell.exe -NoProfile -Command "Get-Process FactoryGameSteam*, FactoryServer*, UnrealEditor* -ErrorAction SilentlyContinue" | grep -q .; then echo "!! a game, server or editor is running; not starting"; exit 1; fi
# Two processes: only with spare memory (free RAM / commit, GB), and stopped when either stays low (as mp_listen_test.ps1).
free_gb() { powershell.exe -NoProfile -Command "\$o = Get-CimInstance Win32_OperatingSystem; '{0} {1}' -f [int](\$o.FreePhysicalMemory / 1MB), [int](\$o.FreeVirtualMemory / 1MB)" | tr -d '\r'; }
read -r RAM COMMIT <<< "$(free_gb)"
echo "free memory at the start: RAM ${RAM:-0} GB, commit ${COMMIT:-0} GB (want ${OS_START_RAM_GB:-10} / ${OS_START_COMMIT_GB:-14})"
if [ "${RAM:-0}" -lt "${OS_START_RAM_GB:-10}" ] || [ "${COMMIT:-0}" -lt "${OS_START_COMMIT_GB:-14}" ]; then echo "not enough spare memory; not starting"; exit 4; fi
[ -f "$SAVE_SRC" ] || { echo "!! $SAVE_SRC missing: run mp_listen_test.ps1 -Mode $WORLD first"; exit 1; }
echo "world: $WORLD ($TEST_SAVE.sav, $(stat -c '%s B, saved %y' "$SAVE_SRC" | cut -c1-40))"
mkdir -p "$OUT"
if [ "$TARGET" = linux ]; then
  SERVER_ROOT=/m/Satismod/PatchCheck/DS-new-linux; SERVER_ZIP=$ARCHIVE/OpenStations-LinuxServer.zip
  if wsl_run "pgrep -f 'FactoryServer-Linu[x]'" | grep -q .; then echo "!! a Linux server is already running"; exit 1; fi
else
  SERVER_ROOT=/m/Satismod/PatchCheck/DS-new; SERVER_ZIP=$ARCHIVE/OpenStations-WindowsServer.zip
fi
for z in "$SERVER_ZIP" "$ARCHIVE/OpenStations-Windows.zip"; do [ -f "$z" ] || { echo "!! zip missing: $z"; exit 1; }; done
echo "zips from $ARCHIVE: $(basename "$SERVER_ZIP") $(sha256sum "$SERVER_ZIP" | cut -c1-16)..., OpenStations-Windows.zip $(sha256sum "$ARCHIVE/OpenStations-Windows.zip" | cut -c1-16)..."
SERVER_MOD=$SERVER_ROOT/FactoryGame/Mods/OpenStations
CLIENT_MOD=$GAMECOPY/FactoryGame/Mods/OpenStations
CLIENT_TH=$GAMECOPY/FactoryGame/Mods/TestHelper
for d in "$SERVER_MOD" "$CLIENT_MOD" "$CLIENT_TH" "$SERVER_ROOT/FactoryGame/Mods/TestHelper"; do [ -e "$d" ] && { echo "!! $d already exists (left over?); not starting"; exit 1; }; done
if [ "$USE_TH" = 1 ]; then
  [ -f "$TH_ZIP" ] || { echo "!! TestHelper zip missing: $TH_ZIP"; exit 1; }
  [ "$(sha256sum "$TH_ZIP" | cut -d' ' -f1)" = "$TH_SHA256" ] || { echo "!! TestHelper zip hash differs from the pinned $TH_SHA256; not starting"; exit 1; }
fi
CLIENT_MODS_BEFORE="$(ls "$GAMECOPY/FactoryGame/Mods" | tr '\n' ' ')"
[ -e "$PARK" ] && { echo "!! $PARK exists: mods parked by an earlier run were not put back; restore them first"; exit 1; }

# Restore everything on any exit.
MEMWATCH=""
cleanup() {
  set +e
  [ -n "$MEMWATCH" ] && kill "$MEMWATCH" 2>/dev/null
  echo "== stopping"
  bash "$DS" stop >/dev/null 2>&1
  [ "$TARGET" = linux ] && wsl_run "pkill -f 'FactoryServer-Linu[x]'" >/dev/null
  kill_client
  sleep 20
  if [ -n "$SERVERLIST_ASIDE" ]; then
    if powershell.exe -NoProfile -Command "Get-Process FactoryGameSteam*, CrashReportClient* -ErrorAction SilentlyContinue | Where-Object { \$_.Path -like '$GAMECOPY_WIN*' }" | grep -q .; then
      echo "!! the client is still running: server list NOT checked; compare $SERVERLIST with $SERVERLIST_ASIDE"
    elif cmp -s "$SERVERLIST_ASIDE" "$SERVERLIST"; then
      rm -f "$SERVERLIST_ASIDE"; echo "server list unchanged"
    elif REAL=$(real_game_use); [ "$REAL" != none ]; then
      echo "!! SERVER LIST LEFT ALONE: it changed, but ${REAL:-the check for the real game failed}, so the change may be the user's own (copy from before the test: $SERVERLIST_ASIDE)"
    elif cp "$SERVERLIST_ASIDE" "$SERVERLIST" && cmp -s "$SERVERLIST_ASIDE" "$SERVERLIST"; then
      echo "SERVER LIST RESTORED: the client changed it; put back byte-identical (copy kept: $SERVERLIST_ASIDE)"
    else
      echo "!! SERVER LIST COULD NOT BE RESTORED: copy it back by hand from $SERVERLIST_ASIDE"
    fi
  fi
  echo "== server save folder: removing only files this test added"
  touch "$OUT/saves_before.txt"
  if [ "$TARGET" = linux ]; then
    wsl_run "ls -1 $LINUX_SAVES" > "$OUT/saves_after.txt"
    comm -13 <(sort "$OUT/saves_before.txt") <(sort "$OUT/saves_after.txt") | while read -r f; do
      case "$f" in "$TEST_SAVE.sav"|"$TEST_SESSION"*) wsl_run "rm -f \"$LINUX_SAVES/$f\""; echo "removed $f";; *) echo "NEW FILE left in place: $f";; esac
    done
  else
    ls -1 "$SERVER_SAVES" > "$OUT/saves_after.txt"
    comm -13 <(sort "$OUT/saves_before.txt") <(sort "$OUT/saves_after.txt") | while read -r f; do
      case "$f" in "$TEST_SAVE.sav"|"$TEST_SESSION"*) rm -f "$SERVER_SAVES/$f"; echo "removed $f";; *) echo "NEW FILE left in place: $f";; esac
    done
  fi
  rm -rf "$SERVER_MOD" "$CLIENT_MOD" && echo "removed the mod from the server and from GameCopy"
  [ -e "$CLIENT_TH" ] && rm -rf "$CLIENT_TH" && echo "removed TestHelper from GameCopy"   # absent at the start (checked)
  for root in "$SERVER_ROOT" "$GAMECOPY"; do
    if [ -d "$OUT/configs-$(basename "$root")" ]; then
      rm -rf "$root/FactoryGame/Configs" && cp -r "$OUT/configs-$(basename "$root")" "$root/FactoryGame/Configs" && echo "restored $(basename "$root") Configs"
    fi
  done
  # The Linux server rewrites its Engine.ini on shutdown (Culture, the mod's content path): put it back byte for byte.
  if [ "$TARGET" = linux ] && [ -f "$OUT/Engine.ini.linux.bak" ]; then
    cp -p "$OUT/Engine.ini.linux.bak" "$LINUX_ENGINE_INI" && cmp -s "$OUT/Engine.ini.linux.bak" "$LINUX_ENGINE_INI" &&
      echo "restored the Linux server's Engine.ini (byte-identical)" || echo "!! the Linux server's Engine.ini could NOT be restored"
  fi
  if [ -d "$PARK" ]; then
    for m in "$PARK"/*; do [ -e "$m" ] && mv "$m" "$GAMECOPY/FactoryGame/Mods/" && echo "put back GameCopy mod $(basename "$m")"; done
    rmdir "$PARK"
  fi
  cp "$CLIENT_LOG" "$OUT/FactoryGame-client.log" 2>/dev/null
  server_log > "$OUT/FactoryGame-server.log" 2>/dev/null
  CLIENT_MODS_AFTER="$(ls "$GAMECOPY/FactoryGame/Mods" | tr '\n' ' ')"
  echo "== GameCopy mods now: $CLIENT_MODS_AFTER$([ "$CLIENT_MODS_AFTER" = "$CLIENT_MODS_BEFORE" ] && echo '(same as before)' || echo "(DIFFERS! before: $CLIENT_MODS_BEFORE)")"
}
# The REAL server list (every GameCopy shares the user's save folder; see Save-ServerList in ostest_common.ps1): copied
# aside here, put back byte for byte by the cleanup once the client has exited.
SERVERLIST="$(cygpath -u "$LOCALAPPDATA")/FactoryGame/Saved/SaveGames/ServerManager_V2.sav"
[ -f "$SERVERLIST" ] || SERVERLIST="$(find "$(dirname "$SERVERLIST")" -name ServerManager_V2.sav -print -quit 2>/dev/null)"
SERVERLIST_ASIDE=""; SERVERLIST_TAKEN=$(date +%s)
if [ -n "$SERVERLIST" ] && [ -f "$SERVERLIST" ]; then
  SERVERLIST_ASIDE="/m/Satismod/BuildTemp/openstations-tests/serverlist-aside/ServerManager_V2.sav.$(date +%Y%m%d-%H%M%S)"
  { mkdir -p "$(dirname "$SERVERLIST_ASIDE")" && cp -p "$SERVERLIST" "$SERVERLIST_ASIDE" && cmp -s "$SERVERLIST" "$SERVERLIST_ASIDE"; } ||
    { echo "!! could not copy the server list aside; not starting"; exit 1; }
  echo "server list copied aside ($(stat -c %s "$SERVERLIST") B)"
else
  echo "server list: none found, nothing to guard"
fi
LINUX_ENGINE_INI=/m/Satismod/PatchCheck/DS-new-linux/FactoryGame/Saved/Config/LinuxServer/Engine.ini
rm -f "$OUT/Engine.ini.linux.bak"
trap cleanup EXIT
trap 'echo "!! MEMORY LOW: stopping the client and the server"; exit 5' USR1
( low=0; while sleep 15; do read -r ram commit <<< "$(free_gb)"; [ -n "${commit:-}" ] || continue
    if [ "$ram" -lt 1 ] || [ "$commit" -lt 2 ]; then low=$((low+1)); else low=0; fi
    [ $low -ge 3 ] && { kill -USR1 $$; break; }; done ) &
MEMWATCH=$!

if [ "$TARGET" = linux ] && [ -f "$LINUX_ENGINE_INI" ]; then cp -p "$LINUX_ENGINE_INI" "$OUT/Engine.ini.linux.bak"; fi
# Configs: SML rewrites them on load.
for root in "$SERVER_ROOT" "$GAMECOPY"; do
  rm -rf "$OUT/configs-$(basename "$root")"
  [ -d "$root/FactoryGame/Configs" ] && cp -r "$root/FactoryGame/Configs" "$OUT/configs-$(basename "$root")"
done
# Client mods must match the server's: park GameCopy's extras.
mkdir -p "$PARK"
for m in "$GAMECOPY/FactoryGame/Mods"/*; do
  name=$(basename "$m")
  if [ ! -e "$SERVER_ROOT/FactoryGame/Mods/$name" ]; then mv "$m" "$PARK/" && echo "parked GameCopy mod $name (not on the server)"; fi
done
echo "== server mods: $(ls "$SERVER_ROOT/FactoryGame/Mods" | tr '\n' ' ')+ OpenStations; client mods: $(ls "$GAMECOPY/FactoryGame/Mods" | tr '\n' ' ')+ OpenStations"
unzip_to "$SERVER_ZIP" "$SERVER_MOD"; unzip_to "$ARCHIVE/OpenStations-Windows.zip" "$CLIENT_MOD"
[ -f "$SERVER_MOD/OpenStations.uplugin" ] && [ -f "$CLIENT_MOD/OpenStations.uplugin" ] || { echo "!! unexpected zip layout"; exit 1; }
echo "installed $(basename "$SERVER_ZIP") ($(sha256sum "$SERVER_ZIP" | cut -c1-16)...) and OpenStations-Windows.zip"
# After the park loop (it would move TestHelper aside: the server doesn't have it). Client only.
TH_ARG=""
if [ "$USE_TH" = 1 ]; then
  unzip_to "$TH_ZIP" "$CLIENT_TH"
  [ -f "$CLIENT_TH/TestHelper.uplugin" ] || { echo "!! unexpected TestHelper zip layout"; exit 1; }
  TH_ARG="'-TestHelperNoActivate',"
  echo "installed TestHelper on the client only ($TH_SHA256)"
else
  echo "TestHelper skipped (--no-testhelper)"
fi

if [ "$TARGET" = linux ]; then
  export DS_HOST=$(MSYS_NO_PATHCONV=1 wsl.exe -d EasyDDLinux -- hostname -I < /dev/null | tr -d '\0\r' | awk '{print $1}') DS_PORT=7787 DS_STATE_DIR=/m/Satismod/DedicatedServerLinuxUser
  CONNECT="$DS_HOST:7787"
  wsl_run "mkdir -p $LINUX_SAVES; ls -1 $LINUX_SAVES" > "$OUT/saves_before.txt"
  wsl_run "cp '/mnt/m/Satismod/BuildTemp/openstations-tests/mp-listen/$TEST_SAVE.sav' $LINUX_SAVES/$TEST_SAVE.sav"
  wsl_run "cd $LINUX_DS_DIR && (setsid nohup ./FactoryServer.sh -log -unattended -Port=7787 -multihome=0.0.0.0 > \$HOME/server-stdout.txt 2>&1 < /dev/null &); sleep 8; pgrep -af 'FactoryServer-Linu[x]' | head -1"
  server_log() { MSYS_NO_PATHCONV=1 wsl.exe -d EasyDDLinux -u ubuntu --exec bash -c "f=\$(ls -t $LINUX_DS_DIR/FactoryGame/Saved/Logs/FactoryGame.log \$HOME/.config/Epic/FactoryGame/Saved/Logs/FactoryGame.log 2>/dev/null | head -1); cat \"\$f\"" < /dev/null 2>&1 | tr -d '\0'; }
else
  CONNECT="127.0.0.1:7777"
  mkdir -p "$SERVER_SAVES"; ls -1 "$SERVER_SAVES" > "$OUT/saves_before.txt"
  cp "$SAVE_SRC" "$SERVER_SAVES/$TEST_SAVE.sav"
  rm -f /m/Satismod/DedicatedServerUser/Saved/Logs/FactoryGame.log
  bash "$DS" start
  server_log() { cat /m/Satismod/DedicatedServerUser/Saved/Logs/FactoryGame.log 2>/dev/null; }
fi

bash "$DS" wait-api >/dev/null || { echo "!! API did not come up"; exit 2; }
if ! bash "$DS" QueryServerState | grep -q serverGameState; then echo "stored token rejected; claiming"; bash "$DS" claim; fi
bash "$DS" LoadGame "{\"SaveName\":\"$TEST_SAVE\",\"EnableAdvancedGameSettings\":false}"; echo
bash "$DS" wait-game >/dev/null || { echo "!! game did not start"; exit 2; }
cmd "net.AllowEncryption 1"

rm -f "$CLIENT_LOG"
echo "== launching the GameCopy client to $CONNECT"
powershell.exe -NoProfile -Command "Start-Process '$GAMECOPY_WIN/FactoryGameSteam.exe' -ArgumentList '-userdir=$CLIENT_USERDIR','-windowed','-ResX=1280','-ResY=720','-nosplash',$TH_ARG'-OpenStationsClientWatch','-ExecCmds=\"open $CONNECT\"'"
JOINED=0
for i in $(seq 1 120); do
  offscreen
  if bash "$DS" QueryServerState | grep -q '"numConnectedPlayers":[1-9]'; then echo "player connected after ~$((i*5)) s"; JOINED=1; break; fi
  if [ "$i" -gt 6 ] && grep -aq "PendingConnectionFailure\|NMT_Failure" "$CLIENT_LOG" 2>/dev/null; then
    echo "!! client was refused:"; grep -a "NMT_Failure\|PendingConnectionFailure" "$CLIENT_LOG" | head -2 | cut -c1-300; break
  fi
  sleep 5
done
[ "$JOINED" = 1 ] || { echo "!! no player joined"; exit 3; }
for k in $(seq 1 6); do offscreen; sleep 10; done   # the pawn spawns and the world streams in around it

echo "== server status after load"
cmd "OpenStations.Dev.Status" > /dev/null
if [ $WORLD = showcase ]; then   # lights are compared on the showcase's gantries and spans only
cmd "OpenStations.Dev.Lights 1 1"                    # night, powered (no-power cheat): every gantry and span lit
for k in 1 2; do offscreen; sleep 10; done
cmd "OpenStations.Dev.Lights 1 0"                    # night, unpowered (the save has no power): all off
for k in 1 2; do offscreen; sleep 10; done
cmd "OpenStations.Dev.Lights 0 0"                    # noon, cheat off again
for k in 1 2; do offscreen; sleep 10; done
fi
# The save's trains dock again, one after the other, on the server: the client logs every loader and transfer it sees ([OSClient] SLIDE/TRANSFER).
cmd "OpenStations.Dev.Train"
for k in $(seq 1 60); do offscreen; sleep 4; server_log | grep -aq 'TRAIN AGAIN \(DONE\|FAIL\)' && break; done
sleep 6                                              # the client's own end of the transfer
cmd "OpenStations.Dev.Dismantle"                     # the dismantle hook on the server (Linux's interface slot runs a clone of the body)

echo "== server: links after load, LIGHTS, errors"
server_log | grep -a 'LIGHTS server\|Station lights:\|nothing to attach to\|LogOpenStations: \(Error\|Warning\)\|Fatal error\|Assertion failed\|Unhandled Exception' | sed 's/^\[[^]]*\]\[[^]]*\]//' | cut -c1-400 | head -60
echo "== server: DISMANTLE (uncapped: one line per platform, plus the hook's resolve and proof lines)"
server_log | grep -a 'DISMANTLE\|Dismantle hook\|GetChildDismantleActors_Implementation\. This adjustment' | sed 's/^\[[^]]*\]\[[^]]*\]//' | cut -c1-400
echo "== server: the train"
server_log | grep -a '\[Dev\] \(TRAIN\|DOCK\) ' | sed 's/^\[[^]]*\]\[[^]]*\]//' | cut -c1-260 | awk '!s[$0]++' | head -40
echo "== client: join and every [OSClient] view change"
grep -a '\[OSClient\]\|Welcomed by server\|NMT_Failure\|Runtime slice: \|Fatal error\|Assertion failed\|Unhandled Exception\|LogOpenStations: \(Error\|Warning\)' "$CLIENT_LOG" | sed 's/^\[[^]]*\]\[[^]]*\]//' | cut -c1-400 | tail -80
echo "== TestHelper join test (client has it: $USE_TH): focus lines, then any missing-mod / failure-message lines (both logs)"
grep -a 'TESTHELPER focus' "$CLIENT_LOG" | sed 's/^\[[^]]*\]\[[^]]*\]//' | cut -c1-300 | head -10
{ grep -a -i 'missing mod\|CloseWithFailureMessage' "$CLIENT_LOG"; server_log | grep -a -i 'missing mod\|CloseWithFailureMessage'; } | sed 's/^\[[^]]*\]\[[^]]*\]//' | cut -c1-300 | head -10
# The verdict: the train ran on the server, the client saw its transfers, nobody crashed.
BAD=0
server_log | grep -aq 'TRAIN AGAIN DONE' || { echo "RESULT FAIL: the train never finished on the server"; BAD=1; }
server_log | grep -a '\[Dev\] TRAIN .* FAIL' && BAD=1
grep -aq '\[OSClient\] TRANSFER .* starts' "$CLIENT_LOG" || { echo "RESULT FAIL: the client saw no transfer"; BAD=1; }
# Every transfer the client saw start must have ended there, after one whole loader cycle (the crane has none) that ended where
# the server's did. The film worlds: both trains, two bases each, all with that world's loader.
STARTS=$(grep -ac '\[OSClient\] TRANSFER .* starts' "$CLIENT_LOG"); ENDS=$(grep -ac '\[OSClient\] TRANSFER .* ends (' "$CLIENT_LOG")
[ "$STARTS" = "$ENDS" ] || { echo "RESULT FAIL: the client saw $STARTS transfers start and $ENDS end"; BAD=1; }
ODD=$(grep -a '\[OSClient\] TRANSFER .* ends (' "$CLIENT_LOG" | grep -avE 'ends \((side|over|under)\) \| loader: 1 cycle\(s\),.* end mismatches 0, cut short 0|ends \(crane\) \| loader: 0 cycle\(s\),.* end mismatches 0, cut short 0')
[ -z "$ODD" ] || { echo "RESULT FAIL: transfers that went wrong on the client:"; echo "$ODD" | cut -c1-300; BAD=1; }
if [ $WORLD != showcase ]; then
  SEEN=$(grep -ac "\[OSClient\] TRANSFER .* ends ($WORLD)" "$CLIENT_LOG")
  [ "$SEEN" = 4 ] || { echo "RESULT FAIL: the client saw $SEEN of 4 $WORLD transfers"; BAD=1; }
fi
echo "client transfers: $STARTS started, $ENDS ended"
if [ $WORLD = showcase ]; then   # the film worlds have few or no pieces
  echo "== the pieces as the server and the client show them"
  server_log > "$OUT/server-pieces.log"
  python "$(dirname "$0")/compare_pieceviews.py" "$(cygpath -m "$OUT/server-pieces.log")" "$(cygpath -m "$CLIENT_LOG")" || BAD=1
fi
{ server_log; cat "$CLIENT_LOG"; } | grep -aq 'Fatal error\|Assertion failed\|Unhandled Exception' && { echo "RESULT FAIL: a crash (see the logs)"; BAD=1; }
[ $BAD = 0 ] && echo "RESULT PASS"
echo "== done"
exit $((BAD * 6))
