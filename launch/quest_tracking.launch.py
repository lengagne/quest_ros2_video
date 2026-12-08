"""Start the installed Quest APK with selectable camera and tracking features."""

from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument, ExecuteProcess, OpaqueFunction
from launch.substitutions import LaunchConfiguration


FEATURES = {
    'head_pose': 'Publish the headset pose',
    'controller_pose': 'Publish relative controller poses and enable their reset topics',
    'controller_twist': 'Publish controller velocities',
    'joy': 'Publish sticks, triggers and buttons',
    'camera': 'Capture and publish the left Quest camera',
    'display': 'Subscribe to the video returned by ROS 2',
}


def launch_quest(context):
    serial = LaunchConfiguration('adb_serial').perform(context)
    domain = LaunchConfiguration('ros_domain_id').perform(context)
    if not domain.isdecimal() or not 0 <= int(domain) <= 232:
        raise ValueError('ros_domain_id must be an integer between 0 and 232')

    command = ['adb']
    if serial:
        command.extend(['-s', serial])
    command.extend([
        'shell', 'am', 'start', '-S', '-W',
        '-n', 'org.questros.video/.XrActivity',
        '-a', 'android.intent.action.MAIN',
        '-c', 'com.oculus.intent.category.VR',
        '--ei', 'ros_domain_id', domain,
    ])
    for feature in FEATURES:
        command.extend(['--ez', feature, LaunchConfiguration(feature).perform(context)])

    return [ExecuteProcess(cmd=command, output='screen')]


def generate_launch_description():
    arguments = [
        DeclareLaunchArgument('adb_serial', default_value='', description='Optional ADB serial'),
        DeclareLaunchArgument('ros_domain_id', default_value='63', description='Quest ROS domain'),
    ]
    arguments.extend(
        DeclareLaunchArgument(name, default_value='true', choices=['true', 'false'],
                              description=description)
        for name, description in FEATURES.items()
    )
    return LaunchDescription([*arguments, OpaqueFunction(function=launch_quest)])
