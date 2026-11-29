#!/usr/bin/env bash
# Termux client: sends source and mode to the VPS, downloads the package, verifies every
# checksum and only then publishes it under Output/<mode>/<build-id>/.
set -euo pipefail

readonly exitUsage=2 exitConnect=10 exitUpload=20 exitRemoteBuild=30 exitDownload=40 exitVerify=50

projectRoot=$(cd -- "$(dirname -- "$(readlink -f -- "$0")")/.." && pwd)

PrintUsage()
{
    cat <<'USAGE'
Usage: ./Scripts/Build.sh [--mode debug-online|debug-local|production]
Default mode: debug-online. Remote settings: Scripts/Remote.conf or $TXMS_REMOTE_CONFIG.
USAGE
}

mode=debug-online
while (($#)); do
    case "$1" in
    --mode)
        (($# >= 2)) || { echo 'Missing value for --mode.' >&2; exit $exitUsage; }
        mode=$2
        shift 2
        ;;
    --help | -h)
        PrintUsage
        exit 0
        ;;
    *)
        echo "Unknown argument: $1" >&2
        PrintUsage >&2
        exit $exitUsage
        ;;
    esac
done
case "$mode" in
debug-online | debug-local | production) ;;
*)
    # Rejected before any connection: a wrong mode never reaches the VPS.
    echo "Invalid mode '$mode'." >&2
    exit $exitUsage
    ;;
esac

configFile=${TXMS_REMOTE_CONFIG:-$projectRoot/Scripts/Remote.conf}
[[ -f "$configFile" ]] || { echo "Missing $configFile (copy Scripts/Remote.conf.example)." >&2; exit $exitUsage; }
# shellcheck disable=SC1090
source "$configFile"
SSH_PORT=${SSH_PORT:-22}
SSH_KEY=${SSH_KEY:-}
[[ "${VPS_HOST:-}" =~ ^[A-Za-z0-9][A-Za-z0-9.-]*$ ]] || { echo 'Invalid VPS_HOST.' >&2; exit $exitUsage; }
[[ "${VPS_USER:-}" =~ ^[a-z_][a-z0-9_-]*$ ]] || { echo 'Invalid VPS_USER.' >&2; exit $exitUsage; }
[[ "$SSH_PORT" =~ ^[0-9]{1,5}$ ]] || { echo 'Invalid SSH_PORT.' >&2; exit $exitUsage; }
[[ "${REMOTE_DIR:-}" =~ ^/[A-Za-z0-9_./-]+$ && "$REMOTE_DIR" != *..* ]] || {
    echo 'REMOTE_DIR must be an absolute path without spaces or "..".' >&2
    exit $exitUsage
}
for tool in ssh tar python3 sha256sum; do
    command -v "$tool" >/dev/null || { echo "Missing dependency: $tool" >&2; exit $exitUsage; }
done

sshArguments=(-T -p "$SSH_PORT" -o BatchMode=yes -o ConnectTimeout=15 -o ServerAliveInterval=15
    -o ServerAliveCountMax=4 -o StrictHostKeyChecking=yes)
[[ -z "$SSH_KEY" ]] || sshArguments+=(-i "$SSH_KEY")
destination="$VPS_USER@$VPS_HOST"

buildId="$(date -u +%Y%m%dT%H%M%SZ)-$(od -An -N4 -tx1 /dev/urandom | tr -d ' \n')"
jobDirectory="$REMOTE_DIR/Jobs/$buildId"
outputRoot="$projectRoot/Output"
stagingDirectory="$outputRoot/.Staging-$buildId"
publishedDirectory="$outputRoot/$mode/$buildId"
logDirectory="$outputRoot/Logs"
mkdir -p "$logDirectory"
logFile="$logDirectory/$buildId.log"
exec > >(tee -a "$logFile") 2>&1

phase=connect
Cleanup()
{
    local status=$?
    rm -rf -- "$stagingDirectory"
    if ((status != 0)); then
        echo "FAILED phase=$phase exit=$status. Previously published packages are unchanged. Log: $logFile"
    fi
}
trap Cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

echo "[$mode] build $buildId -> $destination:$jobDirectory"
ssh "${sshArguments[@]}" "$destination" "mkdir -p '$jobDirectory/Source'" || exit $exitConnect

phase=upload
# Only what the VPS compiles is uploaded: no Output, keys, remote config or VCS data.
sourceItems=(Main.cpp CMakeLists.txt .clang-format Source Bridge Scripts/VpsBuild.sh Scripts/CheckCompileOut.py)
(cd "$projectRoot" && tar -czf - --exclude='*.pyc' --exclude='__pycache__' "${sourceItems[@]}") |
    ssh "${sshArguments[@]}" "$destination" "tar -xzf - -C '$jobDirectory/Source'" || exit $exitUpload
sourceDigest=$(cd "$projectRoot" && tar -cf - --sort=name --mtime='@0' --owner=0 --group=0 --numeric-owner --mode='a+rX,u+w,go-w' \
    --exclude='*.pyc' --exclude='__pycache__' "${sourceItems[@]}" | sha256sum | cut -d' ' -f1)

phase=remote-build
remoteOutput=$(ssh "${sshArguments[@]}" "$destination" \
    "bash '$jobDirectory/Source/Scripts/VpsBuild.sh' --mode '$mode' --build-id '$buildId' --job-dir '$jobDirectory' --source-sha256 '$sourceDigest'" |
    tee /dev/stderr) || exit $exitRemoteBuild
reportDigest=$(sed -n 's/^TXMS_REPORT_SHA256=\([0-9a-f]\{64\}\)$/\1/p' <<<"$remoteOutput" | tail -n1)
[[ -n "$reportDigest" ]] || { echo 'VPS did not announce the build report checksum.' >&2; exit $exitRemoteBuild; }

phase=download
mkdir -p "$stagingDirectory"
ssh "${sshArguments[@]}" "$destination" "tar -C '$jobDirectory/Package' -cf - ." | tar -xf - -C "$stagingDirectory" ||
    exit $exitDownload

phase=verify
python3 "$projectRoot/Scripts/VerifyPackage.py" "$stagingDirectory" --mode "$mode" --build-id "$buildId" \
    --report-sha256 "$reportDigest" --source-sha256 "$sourceDigest" || exit $exitVerify
mkdir -p "$outputRoot/$mode"
mv -T -- "$stagingDirectory" "$publishedDirectory"
printf '%s\n' "$buildId" >"$outputRoot/$mode/Latest.tmp"
mv -f -- "$outputRoot/$mode/Latest.tmp" "$outputRoot/$mode/Latest"

phase=complete
echo "SUCCESS [$mode] verified package: $publishedDirectory"
