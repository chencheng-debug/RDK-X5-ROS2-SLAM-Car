#!/usr/bin/env bash
set -e
here="$(cd "$(dirname "$0")" && pwd)"
source /opt/ros/humble/setup.bash
export ROS_DOMAIN_ID=78 ROS_LOCALHOST_ONLY=1 IGN_PARTITION=firos_map78 IGN_IP=127.0.0.1
export MESA_D3D12_DEFAULT_ADAPTER_NAME=NVIDIA
unset LIBGL_ALWAYS_SOFTWARE
out="$HOME/firos_sim_ws/mapping"
case "${1:-map}" in
  map|baseline)
    python3 "$here/prepare.py" "$out" "--${1:-map}"
    exec ros2 launch "$out/mapping.launch.xml" ;;
  drive)
    exec ros2 run teleop_twist_keyboard teleop_twist_keyboard --ros-args -p speed:=0.12 -p turn:=0.6 ;;
  compare)
    exec python3 "$here/compare.py" ;;
  save)
    exec ros2 run nav2_map_server map_saver_cli -f "${2:-sim_$(date +%Y%m%d_%H%M%S)}" --ros-args -p save_map_timeout:=7.0 -p use_sim_time:=true ;;
  *) echo "Usage: bash run.sh [map|baseline|drive|compare|save [path_without_extension]]" >&2; exit 2 ;;
esac
