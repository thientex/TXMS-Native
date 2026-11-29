#!/usr/bin/env bash
# Strict stage A demo: arm64-v8a API 26. Optional --smoke runs happy only on API 26+.
# --check-device performs read-only device validation without assembling or installing APKs.
set -euo pipefail

projectRoot=$(cd -- "$(dirname -- "$(readlink -f -- "$0")")/../.." && pwd)
adb=${ADB:-adb}
packageDirectory=
scenario=all
scenarioSpecified=false
smoke=false
checkDevice=false
PrintUsage()
{
    cat <<'USAGE'
Usage: RunDemo.sh --package DIRECTORY [--scenario all|happy|reconnect|manager-missing|rogue-manager]
       RunDemo.sh --package DIRECTORY --smoke [--scenario happy]
       RunDemo.sh [--smoke] --check-device

Default: full stage A scenarios on arm64-v8a API 26.
--smoke: happy scenario only, arm64-v8a API 26 or newer; results in Output/Smoke/.
--check-device: validate the selected ADB device and exit without changing it.
Select an ADB device with ANDROID_SERIAL; ADB may name an alternative adb executable.
USAGE
}
while (($#)); do
    case "$1" in
    --package | --scenario)
        (($# >= 2)) || { echo "Missing value for $1." >&2; exit 2; }
        if [[ "$1" == --package ]]; then
            packageDirectory=$2
        else
            scenario=$2
            scenarioSpecified=true
        fi
        shift 2
        ;;
    --smoke) smoke=true; shift ;;
    --check-device) checkDevice=true; shift ;;
    --help | -h) PrintUsage; exit 0 ;;
    *) echo "Unknown argument: $1" >&2; exit 2 ;;
    esac
done
if [[ "$smoke" == true ]]; then
    if [[ "$scenarioSpecified" == true && "$scenario" != happy ]]; then
        echo '--smoke supports only --scenario happy.' >&2
        exit 2
    fi
    scenario=happy
fi
case "$scenario" in all | happy | reconnect | manager-missing | rogue-manager) ;; *) echo 'Bad --scenario.' >&2; exit 2 ;; esac
if [[ "$checkDevice" != true && ! -f "$packageDirectory/BuildReport.json" ]]; then
    echo 'Missing --package directory.' >&2
    exit 2
fi

Shell() { "$adb" shell "$@" | tr -d '\r'; }
abi=$(Shell getprop ro.product.cpu.abi)
sdk=$(Shell getprop ro.build.version.sdk)
fingerprint=$(Shell getprop ro.build.fingerprint)
echo "abi=$abi sdk=$sdk fingerprint=$fingerprint"
[[ "$abi" == arm64-v8a && "$sdk" =~ ^[1-9][0-9]*$ ]] || {
    echo 'Device must report arm64-v8a and a valid Android API level.' >&2
    exit 2
}
if [[ "$smoke" == true ]]; then
    ((sdk >= 26)) || { echo 'Smoke requires arm64-v8a API 26 or newer.' >&2; exit 2; }
    echo 'SMOKE: happy scenario only; full API 26 acceptance remains separate.'
else
    [[ "$sdk" == 26 ]] || { echo 'Strict demo requires arm64-v8a API 26. Use --smoke for happy on API 26+.' >&2; exit 2; }
fi
if [[ "$checkDevice" == true ]]; then
    echo 'DEVICE CHECK PASS; no APK was assembled or installed.'
    exit 0
fi

readonly gamePackage=TXMS.Fixture.Game managerPackage=TXMS.Fixture.Manager
mode=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["mode"])' "$packageDirectory/BuildReport.json")
buildId=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["buildId"])' "$packageDirectory/BuildReport.json")
deadlineMs=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["bootstrapDeadlineMs"])' "$packageDirectory/BuildReport.json")
[[ "$mode" == debug-online || "$mode" == production ]] || {
    echo 'Online demo requires a debug-online or production package.' >&2
    exit 2
}
resultKind=Demo
[[ "$smoke" != true ]] || resultKind=Smoke
resultDirectory=$projectRoot/Output/$resultKind/$buildId
fixtureDirectory=$projectRoot/Output/Fixture
mkdir -p "$resultDirectory"
summary=$resultDirectory/Summary.txt
: >"$summary"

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
Note "abi=$abi sdk=$sdk fingerprint=$fingerprint"
Note "run=$resultKind scenario=$scenario"
if [[ "$smoke" == true ]]; then
    Note 'SMOKE checks happy only; this does not complete full API 26 acceptance.'
fi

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
