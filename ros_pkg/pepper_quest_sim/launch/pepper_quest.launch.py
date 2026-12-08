"""Start Pepper in Gazebo Classic and connect its video and arms to ROS 2 Quest topics."""

from launch import LaunchDescription
from launch.actions import (
    AppendEnvironmentVariable, DeclareLaunchArgument, GroupAction, IncludeLaunchDescription,
    SetEnvironmentVariable,
)
from launch.conditions import IfCondition
from launch.launch_description_sources import PythonLaunchDescriptionSource
from launch.substitutions import LaunchConfiguration, PathJoinSubstitution, PythonExpression
from launch_ros.actions import Node
from launch_ros.parameter_descriptions import ParameterValue
from launch_ros.substitutions import FindPackagePrefix, FindPackageShare


def generate_launch_description():
    arg = LaunchConfiguration
    pepper_share = FindPackageShare('pepper_gazebo_plugin')
    simulation = IncludeLaunchDescription(
        PythonLaunchDescriptionSource(PathJoinSubstitution([
            FindPackageShare('pepper_quest_sim'), 'launch', 'pepper_model.launch.py',
        ])),
        launch_arguments={name: arg(name) for name in ('gui', 'rviz', 'sim_speed', 'hands')}.items(),
    )
    quest = IncludeLaunchDescription(
        PythonLaunchDescriptionSource(PathJoinSubstitution([
            FindPackageShare('meta_quest_bridge'), 'launch', 'quest_tracking.launch.py',
        ])),
        condition=IfCondition(arg('start_quest')),
        launch_arguments={
            'camera': 'false', 'display': arg('video'), 'head_pose': arg('head_tracking'),
            'controller_twist': 'false', 'controller_pose': 'true', 'joy': 'true',
            'ros_domain_id': arg('ros_domain_id'),
        }.items(),
    )
    other_side = PythonExpression([
        "'right' if '", arg('display_side'), "' == 'left' else 'left'",
    ])
    switch_on_b = PythonExpression([
        "'", arg('bottom_video'), "' == 'false'",
    ])
    initial_camera = PythonExpression([
        "'top' if '", arg('bottom_video'), "' == 'true' else '", arg('initial_camera'), "'",
    ])
    cameras = GroupAction(
        condition=IfCondition(arg('video')),
        actions=[
            Node(
                package='pepper_quest_sim', executable='camera_relay',
                name='pepper_quest_CameraTop', output='screen',
                parameters=[{
                    'fps': ParameterValue(arg('video_fps'), value_type=float),
                    'switch_on_b': ParameterValue(switch_on_b, value_type=bool),
                    'initial_camera': ParameterValue(initial_camera, value_type=str),
                }],
                remappings=[
                    ('in', arg('CameraTopic')),
                    ('alternate', '/CameraBottom/image_raw'),
                    ('out/compressed', ['/quest/display/', arg('display_side'), '/compressed']),
                ],
            ),
            Node(
                package='pepper_quest_sim', executable='camera_relay',
                name='pepper_quest_CameraBottom', output='screen',
                condition=IfCondition(arg('bottom_video')),
                parameters=[{'fps': ParameterValue(arg('video_fps'), value_type=float)}],
                remappings=[
                    ('in', '/CameraBottom/image_raw'),
                    ('out/compressed', ['/quest/display/', other_side, '/compressed']),
                ],
            ),
        ],
    )
    sign_parameters = ('left_lift_sign', 'right_lift_sign', 'left_wrist_sign', 'right_wrist_sign')
    teleop = Node(
        package='pepper_quest_sim', executable='arm_teleop', output='screen',
        condition=IfCondition(arg('teleop')),
        parameters=[{
            'control_mode': arg('control_mode'),
            'pose_reference': arg('pose_reference'),
            **{name: ParameterValue(arg(name), value_type=int) for name in sign_parameters},
        }],
    )
    head = Node(
        package='pepper_quest_sim', executable='head_gaze', output='screen',
        condition=IfCondition(arg('head_tracking')),
    )
    return LaunchDescription([
        DeclareLaunchArgument('sim_speed', default_value='1.15'),
        DeclareLaunchArgument('hands', default_value='true', choices=['true', 'false']),
        DeclareLaunchArgument('gui', default_value='true', choices=['true', 'false']),
        DeclareLaunchArgument('rviz', default_value='false', choices=['true', 'false']),
        DeclareLaunchArgument('video', default_value='true', choices=['true', 'false']),
        DeclareLaunchArgument('bottom_video', default_value='false', choices=['true', 'false']),
        DeclareLaunchArgument('initial_camera', default_value='top', choices=['top', 'bottom']),
        DeclareLaunchArgument('teleop', default_value='true', choices=['true', 'false']),
        DeclareLaunchArgument('head_tracking', default_value='true', choices=['true', 'false']),
        DeclareLaunchArgument('start_quest', default_value='false', choices=['true', 'false']),
        DeclareLaunchArgument('ros_domain_id', default_value='63'),
        DeclareLaunchArgument('CameraTopic', default_value='/CameraTop/image_raw'),
        DeclareLaunchArgument('video_fps', default_value='12.0'),
        DeclareLaunchArgument('display_side', default_value='left', choices=['left', 'right']),
        DeclareLaunchArgument('control_mode', default_value='pose', choices=['pose', 'joy']),
        DeclareLaunchArgument('pose_reference', default_value='local', choices=['local', 'reset']),
        *(DeclareLaunchArgument(name, default_value='1', choices=['1', '-1'])
          for name in sign_parameters),
        SetEnvironmentVariable('ROS_DOMAIN_ID', arg('ros_domain_id')),
        SetEnvironmentVariable('RMW_IMPLEMENTATION', 'rmw_cyclonedds_cpp'),
        SetEnvironmentVariable('ROS_LOCALHOST_ONLY', '0'),
        AppendEnvironmentVariable(
            'GAZEBO_MODEL_PATH', PathJoinSubstitution([pepper_share, 'models'])),
        AppendEnvironmentVariable(
            'GAZEBO_MODEL_PATH', PathJoinSubstitution([FindPackagePrefix('pepper_description'), 'share'])),
        AppendEnvironmentVariable(
            'GAZEBO_MODEL_PATH', PathJoinSubstitution([FindPackagePrefix('pepper_meshes'), 'share'])),
        AppendEnvironmentVariable(
            'GAZEBO_PLUGIN_PATH',
            PathJoinSubstitution([FindPackagePrefix('gazebo_model_velocity_plugin'), 'lib'])),
        simulation,
        cameras,
        teleop,
        head,
        quest,
    ])
