#!/usr/bin/env bash
# Builds the clean fixture game and the fixture Manager APKs (plus a Manager signed with a
# foreign key for the trust test) without Gradle. Output: Output/Fixture/.
set -euo pipefail

projectRoot=$(cd -- "$(dirname -- "$(readlink -f -- "$0")")/../.." && pwd)
environmentFile=${TXMS_TOOLCHAIN_ENV:-$HOME/.config/TXMS/Toolchain.env}
# shellcheck disable=SC1090
source "$environmentFile"
for variable in TXMS_BUILD_TOOLS TXMS_ANDROID_JAR TXMS_FRAMEWORK_AIDL; do
    [[ -e "${!variable:-}" ]] || { echo "$variable is not set in $environmentFile" >&2; exit 2; }
done

outputDirectory=$projectRoot/Output/Fixture
workDirectory=$(mktemp -d)
trap 'rm -rf -- "$workDirectory"' EXIT
mkdir -p "$outputDirectory"

# BuildApk <name> <manifest> <java root> <keystore> <output apk> [aidl root]
BuildApk()
{
    local name=$1 manifest=$2 javaRoot=$3 keystore=$4 output=$5 aidlRoot=${6:-}
    local work=$workDirectory/$name
    mkdir -p "$work/Generated" "$work/Classes" "$work/Dex"

    if [[ -n "$aidlRoot" ]]; then
        while IFS= read -r -d '' aidlFile; do
            "$TXMS_BUILD_TOOLS/aidl" -p"$TXMS_FRAMEWORK_AIDL" -I"$aidlRoot" -o"$work/Generated" "$aidlFile"
        done < <(find "$aidlRoot" -name '*.aidl' -print0 | sort -z)
    fi
    mapfile -d '' javaFiles < <(find "$work/Generated" "$javaRoot" -name '*.java' -print0 | sort -z)
    javac --release 8 -Xlint:-options -encoding UTF-8 -classpath "$TXMS_ANDROID_JAR" -d "$work/Classes" "${javaFiles[@]}"
    mapfile -d '' classFiles < <(find "$work/Classes" -name '*.class' -print0 | sort -z)
    "$TXMS_BUILD_TOOLS/d8" --release --min-api 26 --lib "$TXMS_ANDROID_JAR" --output "$work/Dex" "${classFiles[@]}"

    "$TXMS_BUILD_TOOLS/aapt2" link -o "$work/Base.apk" --manifest "$manifest" -I "$TXMS_ANDROID_JAR"
    (cd "$work/Dex" && zip -q -X "$work/Base.apk" classes.dex)
    "$TXMS_BUILD_TOOLS/zipalign" -f -p 4 "$work/Base.apk" "$work/Aligned.apk"
    "$TXMS_BUILD_TOOLS/apksigner" sign --ks "$keystore" --ks-pass pass:fixture --key-pass pass:fixture \
        --min-sdk-version 26 --out "$output" "$work/Aligned.apk"
    "$TXMS_BUILD_TOOLS/apksigner" verify --min-sdk-version 26 "$output"
    echo "built $output"
}

keys=$projectRoot/Fixture/Keys
BuildApk Game "$projectRoot/Fixture/Game/AndroidManifest.xml" "$projectRoot/Fixture/Game/Java" \
    "$keys/FixtureGame.p12" "$outputDirectory/FixtureGame-Clean.apk"
BuildApk Manager "$projectRoot/Fixture/Manager/AndroidManifest.xml" "$projectRoot/Fixture/Manager/Java" \
    "$keys/FixtureManager.p12" "$outputDirectory/FixtureManager.apk" "$projectRoot/Bridge/AIDL"
# Same code and package, foreign key: Native must refuse it as Manager.
"$TXMS_BUILD_TOOLS/apksigner" sign --ks "$keys/FixtureRogue.p12" --ks-pass pass:fixture --key-pass pass:fixture \
    --min-sdk-version 26 --out "$outputDirectory/FixtureManager-Rogue.apk" "$workDirectory/Manager/Aligned.apk"
echo "built $outputDirectory/FixtureManager-Rogue.apk"
