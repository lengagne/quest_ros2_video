#!/usr/bin/env bash
set -eo pipefail

mode=${1:-joy}
hand=${2:-right}
case "$mode" in
  joy|twist)
    case "$hand" in left|right) ;; *) printf 'Manette : left ou right.\n' >&2; exit 2 ;; esac
    ;;
  video) ;;
  *) printf 'Usage : %s [joy|twist] [left|right] ou %s video\n' "$0" "$0" >&2; exit 2 ;;
esac

setup=/opt/ros/humble/setup.bash
if [[ ! -r "$setup" ]]; then
  printf 'ROS 2 Humble introuvable dans %s.\n' "$setup" >&2
  exit 1
fi
source "$setup"
export ROS_DOMAIN_ID=63
export RMW_IMPLEMENTATION=rmw_cyclonedds_cpp
export ROS_LOCALHOST_ONLY=0

case "$mode" in
  joy|twist) exec ros2 topic echo "/quest/controller/$hand/$mode" ;;
  video)
    root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
    exec python3 "$root/demo_ros2.py" --publish-raw
    ;;
esac
