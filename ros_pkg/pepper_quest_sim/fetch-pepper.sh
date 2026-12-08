#!/usr/bin/env bash
set -euo pipefail

mkdir -p src
pepper=src/pepper-robot-ros2-gazebo-simulation
gazebo_control=src/gazebo_ros2_control
pepper_commit=b5a67cc55bceff8ff454f824e84cf0da3c00942f

if [[ ! -e "$pepper" ]]; then
  git clone --no-checkout https://github.com/tuncismail/pepper-robot-ros2-gazebo-simulation.git "$pepper"
  git -C "$pepper" checkout --detach "$pepper_commit"
elif [[ $(git -C "$pepper" rev-parse --show-toplevel) != "$(realpath "$pepper")" ||
        $(git -C "$pepper" rev-parse HEAD) != "$pepper_commit" ]]; then
  printf 'Le dépôt %s existe avec une autre version. Il a été conservé.\n' "$pepper" >&2
  exit 1
fi

if [[ ! -e "$gazebo_control" ]]; then
  git clone --depth 1 --branch 0.4.10 \
    https://github.com/ros-controls/gazebo_ros2_control.git "$gazebo_control"
elif [[ $(git -C "$gazebo_control" rev-parse --show-toplevel) != "$(realpath "$gazebo_control")" ||
        $(git -C "$gazebo_control" rev-parse HEAD) != "$(git -C "$gazebo_control" rev-parse 'refs/tags/0.4.10^{commit}' 2>/dev/null)" ]]; then
  printf 'Le dépôt %s existe avec une autre version. Il a été conservé.\n' "$gazebo_control" >&2
  exit 1
fi

patch=$(realpath "$pepper/patches/fix_gazebo_ros2_control_urdf_argv.patch")
if ! git -C "$gazebo_control" apply --reverse --check "$patch" 2>/dev/null; then
  git -C "$gazebo_control" apply --check "$patch"
  git -C "$gazebo_control" apply "$patch"
fi
