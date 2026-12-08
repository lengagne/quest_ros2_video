"""Generate Pepper's simulation model and world for the selected launch options."""

import math
from pathlib import Path
import tempfile
import xml.etree.ElementTree as ET

from ament_index_python.packages import get_package_share_directory
from launch import LaunchDescription
from launch.actions import (
    IncludeLaunchDescription, OpaqueFunction, RegisterEventHandler,
)
from launch.conditions import IfCondition
from launch.event_handlers import OnProcessExit, OnShutdown
from launch.launch_description_sources import PythonLaunchDescriptionSource
from launch.substitutions import LaunchConfiguration
from launch_ros.actions import Node
from launch_ros.parameter_descriptions import ParameterValue
import xacro
import yaml


def configure_fingers(robot, controller_path):
    """Expose the visual finger joints as independent position interfaces."""
    control = robot.find('ros2_control')
    plugin_params = robot.find(
        "./gazebo/plugin[@filename='libgazebo_ros2_control.so']/parameters"
    )
    if control is None or plugin_params is None or not plugin_params.text:
        raise RuntimeError('Le modèle Pepper ne contient pas la configuration ros2_control.')
    source = Path(plugin_params.text.strip())
    if not source.is_file():
        source = (Path(get_package_share_directory('pepper_control')) / 'config'
                  / 'pepper_ros2_controllers_with_arms.yaml')

    config = yaml.safe_load(source.read_text())
    manager = config['controller_manager']['ros__parameters']
    groups = {'left': {'joints': [], 'open': [], 'closed': []},
              'right': {'joints': [], 'open': [], 'closed': []}}
    by_parent = {'LHand': groups['left'], 'RHand': groups['right']}
    for joint in robot.findall('joint'):
        mimic = joint.find('mimic')
        if mimic is None or mimic.get('joint') not in by_parent:
            continue
        group = by_parent[mimic.get('joint')]
        name = joint.attrib['name']
        multiplier = float(mimic.get('multiplier', '1'))
        offset = float(mimic.get('offset', '0'))
        opened = offset + multiplier * 0.98
        group['joints'].append(name)
        group['open'].append(opened)
        group['closed'].append(offset + multiplier * 0.02)

        joint.remove(mimic)
        hardware = ET.SubElement(control, 'joint', {'name': name})
        ET.SubElement(hardware, 'command_interface', {'name': 'position'})
        position = ET.SubElement(hardware, 'state_interface', {'name': 'position'})
        ET.SubElement(position, 'param', {'name': 'initial_value'}).text = str(opened)
        ET.SubElement(hardware, 'state_interface', {'name': 'velocity'})

    for side, group in groups.items():
        if not group['joints']:
            raise RuntimeError(f'Aucun doigt à la main {side}.')
        controller = f'{side}_hand_controller'
        manager[controller] = {'type': 'position_controllers/JointGroupPositionController'}
        config[controller] = {'ros__parameters': {'joints': group['joints']}}

    controller_path.write_text(yaml.safe_dump(config, sort_keys=False))
    plugin_params.text = str(controller_path)
    return groups


def simulation(context):
    scale = float(LaunchConfiguration('sim_speed').perform(context))
    if not math.isfinite(scale) or not 0.25 <= scale <= 2.0:
        raise ValueError('sim_speed doit être compris entre 0.25 et 2.0.')

    gazebo = Path(get_package_share_directory('gazebo_ros'))
    pepper = Path(get_package_share_directory('pepper_gazebo_plugin'))
    model = Path(get_package_share_directory('pepper_description'))
    files = tempfile.TemporaryDirectory(prefix='pepper-quest-')
    directory = Path(files.name)
    world = ET.parse(pepper / 'worlds/naoFoot.world')
    physics = world.find('./world/physics')
    if physics is None or physics.find('real_time_update_rate') is None:
        raise RuntimeError('Paramètres physiques introuvables dans naoFoot.world.')
    rate = physics.find('real_time_update_rate')
    rate.text = str(float(rate.text) * scale)
    factor = physics.find('real_time_factor')
    if factor is not None:
        factor.text = str(float(factor.text) * scale)
    world_path = directory / 'pepper.world'
    world.write(world_path, encoding='utf-8')

    urdf = model / 'urdf/pepper1.0_generated_urdf/pepper_robot_CPU.xacro'
    robot = ET.fromstring(xacro.process_file(str(urdf)).toxml())
    hands_enabled = LaunchConfiguration('hands').perform(context) == 'true'
    groups = configure_fingers(robot, directory / 'controllers.yaml') if hands_enabled else {}
    description = ET.tostring(robot, encoding='unicode')

    server = IncludeLaunchDescription(
        PythonLaunchDescriptionSource(str(gazebo / 'launch/gzserver.launch.py')),
        launch_arguments={'world': str(world_path), 'verbose': 'false'}.items(),
    )
    client = IncludeLaunchDescription(
        PythonLaunchDescriptionSource(str(gazebo / 'launch/gzclient.launch.py')),
        condition=IfCondition(LaunchConfiguration('gui')),
    )
    state = Node(
        package='robot_state_publisher', executable='robot_state_publisher',
        parameters=[{'robot_description': ParameterValue(description, value_type=str),
                     'use_sim_time': True}],
        output='screen',
    )
    spawn = Node(
        package='gazebo_ros', executable='spawn_entity.py',
        arguments=['-entity', 'pepper_MP', '-topic', 'robot_description',
                   '-x', '-0.5', '-y', '1', '-z', '0.05'],
        output='screen',
    )
    controllers = ['joint_state_broadcaster', 'head_controller', 'pelvis_controller',
                   'left_arm_controller', 'right_arm_controller']
    controllers.extend(f'{side}_hand_controller' for side in groups)

    def start_controllers(event, _context):
        if event.returncode != 0:
            return []
        return [Node(
            package='controller_manager', executable='spawner',
            arguments=[*controllers, '--controller-manager-timeout', '30'],
            output='screen',
        )]

    actions = [
        RegisterEventHandler(OnShutdown(on_shutdown=lambda _event, _context: files.cleanup())),
        RegisterEventHandler(OnProcessExit(target_action=spawn, on_exit=start_controllers)),
        server, client, state, spawn,
        Node(package='pepper_gazebo_plugin', executable='laser_publisher.py', output='screen'),
        Node(package='pepper_gazebo_plugin', executable='odom_publisher.py', output='screen'),
        Node(package='rviz2', executable='rviz2',
             arguments=['-d', str(pepper / 'config/pepper_sensors_rviz2.rviz')],
             parameters=[{'use_sim_time': True}], condition=IfCondition(LaunchConfiguration('rviz'))),
    ]
    if groups:
        params = {}
        for side, group in groups.items():
            params[f'{side}_open'] = group['open']
            params[f'{side}_closed'] = group['closed']
        actions.append(Node(package='pepper_quest_sim', executable='hand_teleop',
                            parameters=[params], output='screen'))
    return actions


def generate_launch_description():
    return LaunchDescription([OpaqueFunction(function=simulation)])
