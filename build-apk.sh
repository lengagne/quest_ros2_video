#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
sdk=${ANDROID_HOME:-"$HOME/Android/quest-ros2-sdk"}
sdk=$(realpath -m "$sdk")
export JAVA_HOME=${JAVA_HOME:-/usr/lib/jvm/java-17-openjdk-amd64}
export PATH="$JAVA_HOME/bin:$PATH"

tools="$sdk/build-tools/33.0.0"
jar="$sdk/platforms/android-32/android.jar"
ndk="$sdk/ndk/25.1.8937393"
for required in "$tools/aapt2" "$tools/d8" "$jar" "$ndk/build/cmake/android.toolchain.cmake"; do
  if [[ ! -e "$required" ]]; then
    printf 'SDK incomplet : %s. Exécute ./install-deps.sh.\n' "$required" >&2
    exit 1
  fi
done

cache="$root/.build"
upstream="$cache/sensors_for_ros"
build="$cache/native"
sdk_view="$cache/sdk"
package="$cache/package"
mkdir -p "$cache" "$root/out" "$package/classes" "$package/lib/arm64-v8a"
if [[ ! -d "$upstream/.git" ]]; then
  git clone https://github.com/sloretz/sensors_for_ros.git "$upstream"
fi
git -C "$upstream" checkout --detach b23252adb6602638bdd030a1ab6a1d7eb56ea7a5
# Les consommateurs d'ament_cmake chargent aussi ses modules exportés.
python3 - "$upstream/CMakeLists.txt" <<'PY_CMAKE'
from pathlib import Path
import sys

path = Path(sys.argv[1])
content = path.read_text()
marker = '# Quest ROS 2: build ament_cmake exports before its consumers.'
if marker not in content:
    anchor = 'build_crosscompile_dependencies()'
    if content.count(anchor) != 1:
        raise SystemExit('Point d’insertion CMake ament introuvable.')
    patch = '''
# Quest ROS 2: build ament_cmake exports before its consumers.
add_dependencies(deps-ament_cmake
  deps-ament_cmake_export_definitions
  deps-ament_cmake_export_include_directories
  deps-ament_cmake_export_interfaces
  deps-ament_cmake_export_libraries
  deps-ament_cmake_export_link_flags
  deps-ament_cmake_export_targets
  deps-ament_cmake_gen_version_h
  deps-ament_cmake_libraries
  deps-ament_cmake_python
  deps-ament_cmake_target_dependencies
  deps-ament_cmake_test
  deps-ament_cmake_version
)
'''
    content = content.replace(anchor, anchor + '\n' + patch, 1)

# Order the ROS interface tools and the runtime they export.
for target, dependency in (
    ('rosidl_cmake', 'rosidl_adapter'),
    ('rosidl_cmake', 'rosidl_parser'),
    ('rosidl_default_generators', 'rosidl_default_runtime'),
):
    order = f'add_dependencies(deps-{target} deps-{dependency})'
    if order not in content:
        anchor = 'build_crosscompile_dependencies()'
        if content.count(anchor) != 1:
            raise SystemExit('Point d’insertion CMake rosidl introuvable.')
        content = content.replace(anchor, anchor + '\n' + order, 1)

if content != path.read_text():
    path.write_text(content)
PY_CMAKE
mkdir -p "$upstream/deps"
if [[ ! -f "$cache/ros-sources.repos" ]]; then
  vcs import --input "$upstream/ros.repos" "$upstream/deps"
  vcs export --exact "$upstream/deps" > "$cache/ros-sources.repos.tmp"
  mv "$cache/ros-sources.repos.tmp" "$cache/ros-sources.repos"
fi

# Le superbuild détecte le SDK par glob. Présenter une seule version de chaque outil.
mkdir -p "$sdk_view/ndk" "$sdk_view/build-tools" "$sdk_view/platforms"
ln -sfn "$ndk" "$sdk_view/ndk/25.1.8937393"
ln -sfn "$tools" "$sdk_view/build-tools/33.0.0"
ln -sfn "$sdk/platforms/android-30" "$sdk_view/platforms/android-30"

# Chargeur OpenXR Android ARM64, publié par Khronos sur Maven Central.
xr_version=1.1.65
xr_aar="$cache/openxr-loader-$xr_version.aar"
xr_unpack="$cache/openxr-$xr_version"
if [[ ! -f "$xr_aar" ]]; then
  xr_url="https://repo.maven.apache.org/maven2/org/khronos/openxr/openxr_loader_for_android/$xr_version"
  curl -fL --retry 3 "$xr_url/openxr_loader_for_android-$xr_version.aar" -o "$xr_aar.tmp"
  unzip -tq "$xr_aar.tmp"
  mv "$xr_aar.tmp" "$xr_aar"
fi
mkdir -p "$xr_unpack"
unzip -oq "$xr_aar" -d "$xr_unpack"
xr_header=$(find "$xr_unpack" -type f -path '*/openxr/openxr.h' -print -quit)
xr_lib=$(find "$xr_unpack" -type f -path '*arm64-v8a/libopenxr_loader.so' -print -quit)
if [[ -z "$xr_header" || -z "$xr_lib" ]]; then
  printf 'Chargeur ou en-têtes ARM64 absents de %s.\n' "$xr_aar" >&2
  exit 1
fi

xr_src="$upstream/src/openxr-sdk"
mkdir -p "$xr_src/include"
cp -r "$(dirname "$xr_header")" "$xr_src/include/"
cp "$xr_lib" "$xr_src/libopenxr_loader.so"
cp "$root/native/CMakeLists.txt" "$root/native/bridge.cpp" \
  "$root/native/quest_xr.cpp" "$root/native/xr_bridge.hpp" "$upstream/src/"
# Écarter les préfixes d'un ROS éventuellement sourcé sur l'hôte.
env -u AMENT_PREFIX_PATH -u CMAKE_PREFIX_PATH -u COLCON_PREFIX_PATH -u PYTHONPATH   cmake -S "$upstream" -B "$build" -G 'Unix Makefiles' -DANDROID_HOME="$sdk_view"
env -u AMENT_PREFIX_PATH -u CMAKE_PREFIX_PATH -u COLCON_PREFIX_PATH -u PYTHONPATH   cmake --build "$build" --target ros_for_android --parallel "${JOBS:-4}"

cp "$build/ros_for_android/lib/libandroid-ros.so" \
   "$build/deps/lib/libddsc.so" \
   "$build/deps/lib/librmw_dds_common.so" \
   "$build/deps/lib/libyaml.so" "$xr_lib" "$package/lib/arm64-v8a/"
xr_stl=$(find "$xr_unpack" -type f -path '*arm64-v8a/libc++_shared.so' -print -quit)
if [[ -n "$xr_stl" ]]; then
  cp "$xr_stl" "$package/lib/arm64-v8a/"
else
  readelf_bin="$ndk/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-readelf"
  if "$readelf_bin" -d "$xr_lib" | grep -F 'libc++_shared.so' >/dev/null; then
    cp "$ndk/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib/aarch64-linux-android/libc++_shared.so" \
      "$package/lib/arm64-v8a/"
  fi
fi

javac -encoding UTF-8 -source 8 -target 8 -classpath "$jar" -d "$package/classes" \
  "$root/android/MainActivity.java" "$root/android/QuestCamera.java" "$root/android/XrActivity.java"
mapfile -d '' -t class_files < <(find "$package/classes" -name '*.class' -print0)
"$tools/d8" --lib "$jar" --min-api 30 --output "$package" "${class_files[@]}"
"$tools/aapt2" link -I "$jar" --manifest "$root/android/AndroidManifest.xml" \
  -o "$package/unsigned.apk"
(
  cd "$package"
  zip -q -0 -r unsigned.apk classes.dex lib
)
"$tools/zipalign" -f -p 4 "$package/unsigned.apk" "$package/aligned.apk"

key="$cache/debug.keystore"
if [[ ! -f "$key" ]]; then
  keytool -genkeypair -keystore "$key" -storepass android -keypass android \
    -alias questrosdebug -keyalg RSA -keysize 2048 -validity 10000 \
    -dname 'CN=Quest ROS Video Debug'
fi
"$tools/apksigner" sign --ks "$key" --ks-pass pass:android --key-pass pass:android \
  --out "$package/quest_ros2_video.apk" "$package/aligned.apk"
"$tools/apksigner" verify "$package/quest_ros2_video.apk"
cp "$package/quest_ros2_video.apk" "$root/out/quest_ros2_video.apk"
printf 'APK : %s\n' "$root/out/quest_ros2_video.apk"
