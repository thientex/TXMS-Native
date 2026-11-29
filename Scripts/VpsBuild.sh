#!/usr/bin/env bash
# Runs on the VPS inside one job directory: compiles libTXMS.so and the Java bridge for the
# requested mode, checks the artifact and writes Package/ with BuildReport.json. Every job
# has its own Build/ directory, so flags of different modes or jobs never mix.
set -euo pipefail

mode=
buildId=
jobDirectory=
expectedSourceDigest=
while (($#)); do
    case "$1" in
    --mode) mode=$2; shift 2 ;;
    --build-id) buildId=$2; shift 2 ;;
    --job-dir) jobDirectory=$2; shift 2 ;;
    --source-sha256) expectedSourceDigest=$2; shift 2 ;;
    *) echo "Unknown argument: $1" >&2; exit 2 ;;
    esac
done
case "$mode" in
debug-online | debug-local | production) ;;
*) echo "Invalid mode '$mode'." >&2; exit 2 ;;
esac
[[ "$buildId" =~ ^[0-9]{8}T[0-9]{6}Z-[0-9a-f]{8}$ ]] || { echo 'Invalid build id.' >&2; exit 2; }
[[ -d "$jobDirectory/Source" && "$(basename "$jobDirectory")" == "$buildId" ]] || { echo 'Invalid job directory.' >&2; exit 2; }
[[ "$expectedSourceDigest" =~ ^[0-9a-f]{64}$ ]] || { echo 'Invalid source checksum.' >&2; exit 2; }

environmentFile=${TXMS_TOOLCHAIN_ENV:-$HOME/.config/TXMS/Toolchain.env}
[[ -f "$environmentFile" ]] || { echo "Missing $environmentFile; run Scripts/SetupVps.sh on the VPS." >&2; exit 2; }
# shellcheck disable=SC1090
source "$environmentFile"

readonly pinnedNdkRevision=27.2.12479018
readonly pinnedBuildToolsRevision=34.0.0
readonly pinnedApktoolSha256=c0350abbab5314248dfe2ee0c907def4edd14f6faef1f5d372d3d4abd28f0431
readonly abi=arm64-v8a
readonly minApi=26

ndkRevision=$(sed -n 's/^Pkg.Revision *= *//p' "$TXMS_NDK/source.properties")
buildToolsRevision=$(sed -n 's/^Pkg.Revision *= *//p' "$TXMS_BUILD_TOOLS/source.properties")
apktoolSha256=$(sha256sum "$TXMS_APKTOOL_JAR" | cut -d' ' -f1)
[[ "$ndkRevision" == "$pinnedNdkRevision" ]] || { echo "NDK $ndkRevision is not the pinned $pinnedNdkRevision." >&2; exit 2; }
[[ "$buildToolsRevision" == "$pinnedBuildToolsRevision" ]] || { echo "Build-tools $buildToolsRevision is not pinned." >&2; exit 2; }
[[ "$apktoolSha256" == "$pinnedApktoolSha256" ]] || { echo 'apktool jar does not match the pinned checksum.' >&2; exit 2; }

sourceDirectory=$jobDirectory/Source
buildDirectory=$jobDirectory/Build
packageDirectory=$jobDirectory/Package
[[ ! -e "$buildDirectory" && ! -e "$packageDirectory" ]] || { echo 'Job directory was already used.' >&2; exit 2; }

sourceItems=(Main.cpp CMakeLists.txt .clang-format Source Bridge Scripts/VpsBuild.sh Scripts/CheckCompileOut.py)
sourceDigest=$(cd "$sourceDirectory" && tar -cf - --sort=name --mtime='@0' --owner=0 --group=0 --numeric-owner \
    --mode='a+rX,u+w,go-w' --exclude='*.pyc' --exclude='__pycache__' "${sourceItems[@]}" | sha256sum | cut -d' ' -f1)
[[ "$sourceDigest" == "$expectedSourceDigest" ]] || { echo 'Uploaded source does not match the client checksum.' >&2; exit 2; }

llvmBin=$TXMS_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
jobs=$(nproc)
((jobs <= 8)) || jobs=8

echo "== native ($mode, $abi, API $minApi, NDK $ndkRevision)"
cmake -S "$sourceDirectory" -B "$buildDirectory/Native" -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$TXMS_NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI="$abi" -DANDROID_PLATFORM="android-$minApi" -DANDROID_STL=c++_static \
    -DCMAKE_BUILD_TYPE=Release -DTXMS_BUILD_MODE="$mode" \
    -DCMAKE_CXX_FLAGS="-ffile-prefix-map=$jobDirectory=/TXMS" >/dev/null
cmake --build "$buildDirectory/Native" -j "$jobs"

mkdir -p "$packageDirectory/Integration"
cp "$buildDirectory/Native/libTXMS.so" "$packageDirectory/libTXMS.so"
if [[ "$mode" == production ]]; then
    "$llvmBin/llvm-strip" --strip-all "$packageDirectory/libTXMS.so"
fi
python3 "$sourceDirectory/Scripts/CheckCompileOut.py" --mode "$mode" --library "$packageDirectory/libTXMS.so" \
    --readelf "$llvmBin/llvm-readelf"

echo "== bridge"
bridgeBuild=$buildDirectory/Bridge
mkdir -p "$bridgeBuild/Generated" "$bridgeBuild/Classes" "$bridgeBuild/Dex"
while IFS= read -r -d '' aidlFile; do
    "$TXMS_BUILD_TOOLS/aidl" -p"$TXMS_FRAMEWORK_AIDL" -I"$sourceDirectory/Bridge/AIDL" -o"$bridgeBuild/Generated" "$aidlFile"
done < <(find "$sourceDirectory/Bridge/AIDL" -name '*.aidl' -print0 | sort -z)
mapfile -d '' javaFiles < <(find "$bridgeBuild/Generated" "$sourceDirectory/Bridge/Java" -name '*.java' -print0 | sort -z)
javac --release 8 -Xlint:-options -encoding UTF-8 -classpath "$TXMS_ANDROID_JAR" -d "$bridgeBuild/Classes" "${javaFiles[@]}"
mapfile -d '' classFiles < <(find "$bridgeBuild/Classes" -name '*.class' -print0 | sort -z)
d8Mode=--debug
[[ "$mode" != production ]] || d8Mode=--release
"$TXMS_BUILD_TOOLS/d8" "$d8Mode" --min-api "$minApi" --lib "$TXMS_ANDROID_JAR" --output "$bridgeBuild/Dex" "${classFiles[@]}"
# apktool disassembles a dex-only archive with its bundled baksmali; resources are not involved.
(cd "$bridgeBuild/Dex" && python3 -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1], "w").write("classes.dex")' Bridge.zip)
java -jar "$TXMS_APKTOOL_JAR" decode --no-res --force --output "$bridgeBuild/Decoded" "$bridgeBuild/Dex/Bridge.zip" >/dev/null
cp -R "$bridgeBuild/Decoded/smali" "$packageDirectory/smali"

managerPackage=$(sed -n 's/^TXMS_MANAGER_PACKAGE:STRING=//p' "$buildDirectory/Native/CMakeCache.txt")
cp "$sourceDirectory/Bridge/Integration/InitCall.smali" "$packageDirectory/Integration/InitCall.smali"
sed "s/{MANAGER_PACKAGE}/$managerPackage/g" "$sourceDirectory/Bridge/Integration/ManifestEntries.xml" \
    >"$packageDirectory/Integration/ManifestEntries.xml"

echo "== report"
python3 - "$packageDirectory" "$buildDirectory/Native/CMakeCache.txt" "$sourceDirectory/Source/IPC/Protocol.hpp" <<PY
import hashlib, json, pathlib, re, subprocess, sys
package = pathlib.Path(sys.argv[1])
cache = dict(re.findall(r"^(TXMS_[A-Z0-9_]+):[A-Z]+=(.*)$", pathlib.Path(sys.argv[2]).read_text(), re.M))
protocol = int(re.search(r"ipcProtocolVersion = (\d+);", pathlib.Path(sys.argv[3]).read_text())[1])
def Version(command):
    result = subprocess.run(command, capture_output=True, text=True)
    return (result.stdout + result.stderr).strip().splitlines()[0]
files = {str(path.relative_to(package)): hashlib.sha256(path.read_bytes()).hexdigest()
         for path in sorted(package.rglob("*")) if path.is_file()}
report = {
    "buildId": "$buildId",
    "mode": "$mode",
    "abi": "$abi",
    "minApi": $minApi,
    "sourceSha256": "$sourceDigest",
    "ipcProtocolVersion": protocol,
    "bootstrapDeadlineMs": int(cache["TXMS_BOOTSTRAP_DEADLINE_MS"]),
    "managerTrust": {
        "package": cache["TXMS_MANAGER_PACKAGE"],
        "service": cache["TXMS_MANAGER_SERVICE"],
        "certificateSha256": cache["TXMS_MANAGER_CERT_SHA256"],
    },
    "compileOutCheck": "passed" if "$mode" == "production" else "debug-markers-present",
    "toolchain": {
        "ndkRevision": "$ndkRevision",
        "buildToolsRevision": "$buildToolsRevision",
        "cmake": Version(["cmake", "--version"]),
        "javac": Version(["javac", "-version"]),
        "apktoolSha256": "$apktoolSha256",
        "androidJarSha256": hashlib.sha256(pathlib.Path("$TXMS_ANDROID_JAR").read_bytes()).hexdigest(),
    },
    "integration": {
        "initCall": "Integration/InitCall.smali",
        "manifestEntries": "Integration/ManifestEntries.xml",
        "nativeLibraryPath": "lib/$abi/libTXMS.so",
    },
    "files": files,
}
(package / "BuildReport.json").write_text(json.dumps(report, indent=2, sort_keys=True) + "\n")
PY
echo "TXMS_REPORT_SHA256=$(sha256sum "$packageDirectory/BuildReport.json" | cut -d' ' -f1)"
echo "VPS build complete: $packageDirectory"
