"""Start Pepper's real camera relay and optionally preview arm commands."""

from launch import LaunchDescription
from launch.actions import (
    DeclareLaunchArgument, GroupAction, IncludeLaunchDescription, OpaqueFunction,
    SetEnvironmentVariable,
)
from launch.launch_description_sources import PythonLaunchDescriptionSource
from launch.substitutions import LaunchConfiguration, PathJoinSubstitution
from launch_ros.actions import Node, PushRosNamespace, SetRemap
from launch_ros.substitutions import FindPackageShare


def setup(context):
    def value(name):
        return LaunchConfiguration(name).perform(context)

    def enabled(name):
        return value(name) == 'true'

    start_driver = enabled('start_driver')
    video = enabled('video')
    switch_camera = enabled('switch_camera')
    arguments = []
    if start_driver:
        ip = value('robot_ip')
        if not ip or ip in ('127.0.0.1', 'localhost', '0.0.0.0', '::', '::1'):
            raise ValueError('Avec start_driver:=true, indique robot_ip:=IP_DU_PEPPER.')
        # The NAOqi driver normally subscribes to these absolute command topics.
        # Keep it away from the standard motion topics on the shared ROS domain.
        arguments.append(GroupAction(actions=[
            PushRosNamespace('pepper_real'),
            SetRemap(src='/cmd_vel', dst='/pepper_real/unused/cmd_vel'),
            SetRemap(src='/joint_angles', dst='/pepper_real/unused/joint_angles'),
            SetRemap(src='/move_base_simple/goal', dst='/pepper_real/unused/goal'),
            SetRemap(src='/joint_states', dst='/pepper_real/joint_states'),
            IncludeLaunchDescription(
                PythonLaunchDescriptionSource(PathJoinSubstitution([
                    FindPackageShare('naoqi_driver'), 'launch', 'naoqi_driver.launch.py',
                ])),
                launch_arguments={
                    'nao_ip': ip, 'network_interface': value('network_interface'),
                }.items(),
            ),
        ]))

    camera_namespace = '/pepper_real' if start_driver else ''
    front = value('camera_topic') or f'{camera_namespace}/camera/front/image_raw'
    bottom = value('bottom_camera_topic') or f'{camera_namespace}/camera/bottom/image_raw'
    joint_states = value('joint_states_topic') or f'{camera_namespace}/joint_states'
    if video:
        arguments.append(Node(
            package='pepper_quest_sim', executable='camera_relay',
            name='pepper_real_camera', output='screen',
            parameters=[{
                'fps': float(value('video_fps')),
                'switch_on_b': switch_camera,
                'initial_camera': value('initial_camera'),
            }],
            remappings=[
                ('in', front), ('alternate', bottom),
                ('out/compressed', f"/quest/display/{value('display_side')}/compressed"),
            ],
        ))

    if enabled('preview_arms'):
        arguments.append(Node(
            package='pepper_quest_sim', executable='arm_teleop',
            name='pepper_real_arms_preview', output='screen',
            parameters=[{'control_mode': value('control_mode')}],
            remappings=[
                ('/joint_states', joint_states),
                ('/left_arm_controller/joint_trajectory', '/pepper_real/preview/left_arm'),
                ('/right_arm_controller/joint_trajectory', '/pepper_real/preview/right_arm'),
            ],
        ))

    if enabled('start_quest'):
        arguments.append(IncludeLaunchDescription(
            PythonLaunchDescriptionSource(PathJoinSubstitution([
                FindPackageShare('meta_quest_bridge'), 'launch', 'quest_tracking.launch.py',
            ])),
            launch_arguments={
                'ros_domain_id': value('ros_domain_id'),
                'camera': 'false',
                'display': str(video).lower(),
                'head_pose': 'false',
                'controller_pose': str(
                    enabled('preview_arms') and value('control_mode') == 'pose'
                ).lower(),
                'controller_twist': 'false',
                'joy': str((video and switch_camera) or enabled('preview_arms')).lower(),
            }.items(),
        ))
    return arguments


def generate_launch_description():
    arg = LaunchConfiguration
    flags = {
        'start_driver': 'false',
        'start_quest': 'false',
        'video': 'true',
        'switch_camera': 'true',
        'preview_arms': 'false',
    }
    return LaunchDescription([
        *(DeclareLaunchArgument(name, default_value=default, choices=['true', 'false'])
          for name, default in flags.items()),
        DeclareLaunchArgument('robot_ip', default_value=''),
        DeclareLaunchArgument('network_interface', default_value='eth0'),
        DeclareLaunchArgument('ros_domain_id', default_value='63'),
        DeclareLaunchArgument('camera_topic', default_value=''),
        DeclareLaunchArgument('bottom_camera_topic', default_value=''),
        DeclareLaunchArgument('joint_states_topic', default_value=''),
        DeclareLaunchArgument('video_fps', default_value='8.0'),
        DeclareLaunchArgument('display_side', default_value='left', choices=['left', 'right']),
        DeclareLaunchArgument('initial_camera', default_value='top', choices=['top', 'bottom']),
        DeclareLaunchArgument('control_mode', default_value='pose', choices=['pose', 'joy']),
        SetEnvironmentVariable('ROS_DOMAIN_ID', arg('ros_domain_id')),
        SetEnvironmentVariable('RMW_IMPLEMENTATION', 'rmw_cyclonedds_cpp'),
        SetEnvironmentVariable('ROS_LOCALHOST_ONLY', '0'),
        OpaqueFunction(function=setup),
    ])
