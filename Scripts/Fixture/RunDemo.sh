#!/usr/bin/env bash
# Stage A demo on an arm64-v8a API 26 device or emulator. Assembles the fixture game from
# the clean APK and a verified package, installs it with the fixture Manager and checks the
# scenarios from logcat. Results: Output/Demo/<package build-id>/.
# Usage: RunDemo.sh --package Output/<mode>/<build-id> [--scenario all|happy|reconnect|manager-missing|rogue-manager]
set -euo pipefail

projectRoot=$(cd -- "$(dirname -- "$(readlink -f -- "$0")")/../.." && pwd)
adb=${ADB:-adb}
packageDirectory=
scenario=all
while (($#)); do
    case "$1" in
    --package) packageDirectory=$2; shift 2 ;;
    --scenario) scenario=$2; shift 2 ;;
    *) echo "Unknown argument: $1" >&2; exit 2 ;;
    esac
done
[[ -f "$packageDirectory/BuildReport.json" ]] || { echo 'Missing --package directory.' >&2; exit 2; }
case "$scenario" in all | happy | reconnect | manager-missing | rogue-manager) ;; *) echo 'Bad --scenario.' >&2; exit 2 ;; esac

readonly gamePackage=TXMS.Fixture.Game managerPackage=TXMS.Fixture.Manager
mode=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["mode"])' "$packageDirectory/BuildReport.json")
buildId=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["buildId"])' "$packageDirectory/BuildReport.json")
deadlineMs=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["bootstrapDeadlineMs"])' "$packageDirectory/BuildReport.json")
resultDirectory=$projectRoot/Output/Demo/$buildId
fixtureDirectory=$projectRoot/Output/Fixture
mkdir -p "$resultDirectory"
summary=$resultDirectory/Summary.txt
: >"$summary"

Shell() { "$adb" shell "$@" | tr -d '\r'; }
Note() { echo "$*" | tee -a "$summary"; }
GamePid() { Shell pidof "$gamePackage" || true; }
WaitFor()
{
    local description=$1 timeoutSeconds=$2
    shift 2
    local start=$SECONDS
    until "$@"; do
        ((SECONDS - start < timeoutSeconds)) || { Note "TIMEOUT waiting for $description"; return 1; }
        sleep 2
    done
}
LogContains() { "$adb" logcat -d -v threadtime | grep -q -- "$1"; }
GameIsGone() { [[ -z "$(GamePid)" ]]; }
DumpLog() { "$adb" logcat -d -v threadtime -s TXMS:V TXMS.FixtureGame:V TXMS.FixtureManager:V ActivityManager:I >"$1"; }
StartGame()
{
    Shell am force-stop "$gamePackage" >/dev/null
    "$adb" logcat -c
    Shell am start -n "$gamePackage/.MainActivity" >/dev/null
}

Note "== device"
abi=$(Shell getprop ro.product.cpu.abi)
sdk=$(Shell getprop ro.build.version.sdk)
Note "abi=$abi sdk=$sdk fingerprint=$(Shell getprop ro.build.fingerprint)"
[[ "$abi" == arm64-v8a && "$sdk" == 26 ]] || { Note 'Device must be arm64-v8a API 26.'; exit 2; }

Note "== assemble fixture APK from package $buildId ($mode)"
[[ -f "$fixtureDirectory/FixtureGame-Clean.apk" ]] || "$projectRoot/Scripts/Fixture/BuildFixtureApks.sh"
gameApk=$resultDirectory/FixtureGame-$mode.apk
"$projectRoot/Scripts/Fixture/IntegrateApk.sh" --package "$packageDirectory" \
    --input "$fixtureDirectory/FixtureGame-Clean.apk" --output "$gameApk" --keystore "$projectRoot/Fixture/Keys/FixtureGame.p12" \
    --target "L${gamePackage//.//}/FixtureApplication;->onCreate()V" \
    --target "L${gamePackage//.//}/MainActivity;->onCreate(Landroid/os/Bundle;)V" | tee -a "$summary"

Note "== install"
"$adb" uninstall "$gamePackage" >/dev/null 2>&1 || true
"$adb" uninstall "$managerPackage" >/dev/null 2>&1 || true
"$adb" install "$fixtureDirectory/FixtureManager.apk" >/dev/null
"$adb" install "$gameApk" >/dev/null
Shell dumpsys package "$gamePackage" >"$resultDirectory/PackageDump.txt"
identity=$(python3 -c '
import json, re, sys
text = open(sys.argv[2]).read()
print(json.dumps({"package": sys.argv[1],
                  "versionName": re.search(r"versionName=(\S+)", text)[1],
                  "versionCode": int(re.search(r"versionCode=(\d+)", text)[1])}))
' "$gamePackage" "$resultDirectory/PackageDump.txt")
Note "PackageManager identity: $identity"

failures=0
Check()
{
    local name=$1
    shift
    if python3 "$projectRoot/Scripts/Fixture/CheckDemoLog.py" --mode "$mode" --identity "$identity" \
        --log "$resultDirectory/$name.log" --scenario "$name" "$@" | tee -a "$summary"; then
        Note "SCENARIO $name: PASS"
    else
        Note "SCENARIO $name: FAIL"
        failures=$((failures + 1))
    fi
}

gamePid=
if [[ "$scenario" == all || "$scenario" == happy || "$scenario" == reconnect ]]; then
    Note "== scenario happy: init twice, one bootstrap, identity, Binder handshake"
    StartGame
    WaitFor 'Manager callback' 180 LogContains 'callback delivered callerPid='
    sleep 3
    gamePid=$(GamePid)
    DumpLog "$resultDirectory/happy.log"
    Note "game pid after handshake: ${gamePid:-gone}"
    Check happy
    [[ -n "$gamePid" ]] || { Note 'FAIL game process is not alive'; failures=$((failures + 1)); }
fi

if [[ ("$scenario" == all || "$scenario" == reconnect) && -n "$gamePid" ]]; then
    Note "== scenario reconnect: kill the Manager process, expect re-verification and a new handshake"
    managerPid=$(Shell pidof "$managerPackage")
    "$adb" logcat -c
    Shell su 0 kill -9 "$managerPid"
    WaitFor 'Manager restart handshake' 180 LogContains "callback delivered callerPid=$gamePid"
    sleep 3
    DumpLog "$resultDirectory/reconnect.log"
    Check reconnect --game-pid "$gamePid"
    [[ "$(GamePid)" == "$gamePid" ]] || { Note 'FAIL game process changed'; failures=$((failures + 1)); }
fi

if [[ "$scenario" == all || "$scenario" == manager-missing ]]; then
    Note "== scenario manager-missing: bootstrap deadline ends the process"
    "$adb" uninstall "$managerPackage" >/dev/null
    StartGame
    WaitFor 'game start' 120 LogContains 'application created pid='
    started=$SECONDS
    WaitFor 'game termination' $((deadlineMs / 1000 + 60)) GameIsGone
    Note "game ended ${SECONDS}s-${started}s after start (deadline ${deadlineMs}ms)"
    sleep 2
    DumpLog "$resultDirectory/manager-missing.log"
    Check manager-missing
fi

if [[ "$scenario" == all || "$scenario" == rogue-manager ]]; then
    Note "== scenario rogue-manager: same package, foreign signing key"
    "$adb" uninstall "$managerPackage" >/dev/null 2>&1 || true
    "$adb" install "$fixtureDirectory/FixtureManager-Rogue.apk" >/dev/null
    StartGame
    WaitFor 'game start' 120 LogContains 'application created pid='
    WaitFor 'game termination' $((deadlineMs / 1000 + 60)) GameIsGone
    sleep 2
    DumpLog "$resultDirectory/rogue-manager.log"
    Check rogue-manager
    "$adb" uninstall "$managerPackage" >/dev/null
    "$adb" install "$fixtureDirectory/FixtureManager.apk" >/dev/null
fi

Note "== result: $failures failing scenario(s); details in $resultDirectory"
((failures == 0))
