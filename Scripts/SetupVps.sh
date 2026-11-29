#!/usr/bin/env bash
# One-time VPS setup: installs the pinned toolchain into a dedicated directory and writes
# ~/.config/TXMS/Toolchain.env for VpsBuild.sh. Existing pinned downloads are reused only
# after their checksums verify. Run on the VPS: bash SetupVps.sh [toolchain-directory]
set -euo pipefail

[[ "$(uname -s)" == Linux && "$(uname -m)" == x86_64 ]] || { echo 'The VPS must be Linux x86_64.' >&2; exit 2; }
for tool in curl unzip sha256sum cmake ninja java javac python3 tar; do
    command -v "$tool" >/dev/null || { echo "Install $tool first (e.g. apt-get install cmake ninja-build openjdk-17-jdk-headless python3 curl unzip)." >&2; exit 2; }
done

toolchainRoot=${1:-$HOME/TXMS-Toolchain}
readonly repository=https://dl.google.com/android/repository
# directory|url|sha256|file that marks a complete unpack
downloads=(
    "Ndk|$repository/android-ndk-r27c-linux.zip|59c2f6dc96743b5daf5d1626684640b20a6bd2b1d85b13156b90333741bad5cc|android-ndk-r27c/source.properties"
    "BuildTools|$repository/build-tools_r34-linux.zip|e858c4b60069d0431051b225d384413b1643e1289b00a4825aed347f25bd510f|android-14/d8"
    "Platform|$repository/platform-34-ext7_r03.zip|16fdb74c55e59ae3ef52def135aec713508467bd56d7dabcd8c9be31fa8b20f3|android-34/android.jar"
    "Apktool|https://github.com/iBotPeaches/Apktool/releases/download/v2.10.0/apktool_2.10.0.jar|c0350abbab5314248dfe2ee0c907def4edd14f6faef1f5d372d3d4abd28f0431|apktool_2.10.0.jar"
)

mkdir -p "$toolchainRoot/Downloads"
for entry in "${downloads[@]}"; do
    IFS='|' read -r name url digest marker <<<"$entry"
    archive="$toolchainRoot/Downloads/$(basename "$url")"
    if [[ ! -f "$archive" ]] || ! echo "$digest  $archive" | sha256sum -c --status; then
        echo "Downloading $name ..."
        curl --fail --location --retry 3 --connect-timeout 20 -o "$archive.part" "$url"
        echo "$digest  $archive.part" | sha256sum -c --status || { echo "Checksum mismatch for $name" >&2; exit 2; }
        mv -f "$archive.part" "$archive"
    fi
    target="$toolchainRoot/$name"
    if [[ ! -e "$target/$marker" ]]; then
        rm -rf "$target.part"
        mkdir -p "$target.part"
        if [[ "$archive" == *.zip ]]; then unzip -q "$archive" -d "$target.part"; else cp "$archive" "$target.part/"; fi
        rm -rf "$target"
        mv "$target.part" "$target"
    fi
done

environmentFile=$HOME/.config/TXMS/Toolchain.env
mkdir -p "$(dirname "$environmentFile")"
cat >"$environmentFile.tmp" <<ENV
TXMS_NDK=$toolchainRoot/Ndk/android-ndk-r27c
TXMS_BUILD_TOOLS=$toolchainRoot/BuildTools/android-14
TXMS_ANDROID_JAR=$toolchainRoot/Platform/android-34/android.jar
TXMS_FRAMEWORK_AIDL=$toolchainRoot/Platform/android-34/framework.aidl
TXMS_APKTOOL_JAR=$toolchainRoot/Apktool/apktool_2.10.0.jar
ENV
mv -f "$environmentFile.tmp" "$environmentFile"
echo "VPS toolchain ready: $environmentFile"
