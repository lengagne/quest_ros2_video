#!/usr/bin/env bash
set -euo pipefail

sdk=${ANDROID_HOME:-"$HOME/Android/quest-ros2-sdk"}
sudo apt update
sudo apt install -y build-essential cmake git curl unzip zip pkg-config   adb android-sdk-platform-tools-common openjdk-17-jdk   python3-pip python3-setuptools python3-wheel python3-vcstool   python3-catkin-pkg-modules python3-empy python3-lark python3-yaml

export JAVA_HOME=${JAVA_HOME:-/usr/lib/jvm/java-17-openjdk-amd64}
export PATH="$JAVA_HOME/bin:$PATH"

mkdir -p "$sdk/cmdline-tools"
if [[ ! -x "$sdk/cmdline-tools/latest/bin/sdkmanager" ]]; then
  temp=$(mktemp -d)
  trap 'rm -rf "$temp"' EXIT
  curl -fL --retry 3 -o "$temp/tools.zip"     https://dl.google.com/android/repository/commandlinetools-linux-15859902_latest.zip
  unzip -q "$temp/tools.zip" -d "$temp"
  mv "$temp/cmdline-tools" "$sdk/cmdline-tools/latest"
fi

manager="$sdk/cmdline-tools/latest/bin/sdkmanager"
"$manager" --sdk_root="$sdk" --licenses
"$manager" --sdk_root="$sdk"   "platform-tools" "platforms;android-30" "platforms;android-32"   "build-tools;33.0.0" "ndk;25.1.8937393"
