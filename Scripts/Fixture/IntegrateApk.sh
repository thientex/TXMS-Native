#!/usr/bin/env bash
# Assembles an APK from a clean APK and a verified TXMS package: the package's Smali,
# libTXMS.so, manifest entries and init call template are used as delivered.
# Usage: IntegrateApk.sh --package <Output/<mode>/<build-id>> --input <clean.apk> --output <apk>
#        --keystore <p12> --target 'LClass;->method(sig)V' [--target ...]
set -euo pipefail

projectRoot=$(cd -- "$(dirname -- "$(readlink -f -- "$0")")/../.." && pwd)
environmentFile=${TXMS_TOOLCHAIN_ENV:-$HOME/.config/TXMS/Toolchain.env}
# shellcheck disable=SC1090
source "$environmentFile"

packageDirectory=
inputApk=
outputApk=
keystore=
targets=()
while (($#)); do
    case "$1" in
    --package) packageDirectory=$2; shift 2 ;;
    --input) inputApk=$2; shift 2 ;;
    --output) outputApk=$2; shift 2 ;;
    --keystore) keystore=$2; shift 2 ;;
    --target) targets+=(--target "$2"); shift 2 ;;
    *) echo "Unknown argument: $1" >&2; exit 2 ;;
    esac
done
[[ -d "$packageDirectory" && -f "$inputApk" && -n "$outputApk" && -f "$keystore" && ${#targets[@]} -gt 0 ]] || {
    echo 'Missing or invalid arguments.' >&2
    exit 2
}

# Integrate only a package whose files still match its report.
python3 "$projectRoot/Scripts/VerifyPackage.py" "$packageDirectory"

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
java -jar "$TXMS_APKTOOL_JAR" decode --force --output "$work/Decoded" "$inputApk" >/dev/null

[[ ! -e "$work/Decoded/smali/TXMS/Bridge" ]] || { echo 'Input APK already contains the TXMS bridge.' >&2; exit 1; }
cp -R "$packageDirectory/smali/." "$work/Decoded/smali/"
mkdir -p "$work/Decoded/lib/arm64-v8a"
cp "$packageDirectory/libTXMS.so" "$work/Decoded/lib/arm64-v8a/libTXMS.so"

python3 - "$work/Decoded/AndroidManifest.xml" "$packageDirectory/Integration/ManifestEntries.xml" <<'PY'
import pathlib, re, sys
manifest = pathlib.Path(sys.argv[1])
entries = re.sub(r"<!--.*?-->", "", pathlib.Path(sys.argv[2]).read_text(), flags=re.S).strip()
text = manifest.read_text()
if "<queries>" in text:
    raise SystemExit("manifest already declares <queries>; merge by hand")
position = text.index("<application")
manifest.write_text(text[:position] + entries + "\n    " + text[position:])
PY
python3 "$projectRoot/Scripts/Fixture/InjectInitCall.py" --smali-root "$work/Decoded/smali" \
    --template "$packageDirectory/Integration/InitCall.smali" "${targets[@]}"

java -jar "$TXMS_APKTOOL_JAR" build --output "$work/Unsigned.apk" "$work/Decoded" >/dev/null
"$TXMS_BUILD_TOOLS/zipalign" -f -p 4 "$work/Unsigned.apk" "$work/Aligned.apk"
"$TXMS_BUILD_TOOLS/apksigner" sign --ks "$keystore" --ks-pass pass:fixture --key-pass pass:fixture \
    --min-sdk-version 26 --out "$outputApk" "$work/Aligned.apk"
"$TXMS_BUILD_TOOLS/apksigner" verify --min-sdk-version 26 "$outputApk"

# The APK must carry exactly the verified libTXMS.so.
expected=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["files"]["libTXMS.so"])' \
    "$packageDirectory/BuildReport.json")
actual=$(unzip -p "$outputApk" lib/arm64-v8a/libTXMS.so | sha256sum | cut -d' ' -f1)
[[ "$expected" == "$actual" ]] || { echo 'libTXMS.so inside the APK differs from the package.' >&2; exit 1; }
echo "integrated $outputApk (libTXMS.so sha256=$actual)"
