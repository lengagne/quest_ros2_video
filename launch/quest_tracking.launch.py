"""Start the installed Quest APK with selectable camera and tracking features."""

from launch import LaunchDescription
from launch.actions import DeclareLaunchArgument, ExecuteProcess, OpaqueFunction
from launch.substitutions import LaunchConfiguration


FEATURES = {
    'head_pose': 'Publish the headset pose',
    'controller_pose': 'Publish relative controller poses and enable their reset topics',
    'controller_twist': 'Publish controller velocities',
    'joy': 'Publish sticks, triggers and buttons',
    'camera': 'Enable Quest camera capture',
    'camera_left': 'Publish the left Quest camera',
    'camera_right': 'Publish the right Quest camera',
    'display': 'Subscribe to the video returned by ROS 2',
}


def launch_quest(context):
    serial = LaunchConfiguration('adb_serial').perform(context)
    domain = LaunchConfiguration('ros_domain_id').perform(context)
    if not domain.isdecimal() or not 0 <= int(domain) <= 232:
        raise ValueError('ros_domain_id must be an integer between 0 and 232')

    fps = LaunchConfiguration('camera_fps').perform(context)
    if not fps.isdecimal() or not 1 <= int(fps) <= 20:
        raise ValueError('camera_fps must be an integer between 1 and 20')

    command = ['adb']
    if serial:
        command.extend(['-s', serial])
    command.extend([
        'shell', 'am', 'start', '-S', '-W',
        '-n', 'org.questros.video/.XrActivity',
        '-a', 'android.intent.action.MAIN',
        '-c', 'com.oculus.intent.category.VR',
        '--ei', 'ros_domain_id', domain,
        '--ei', 'camera_fps', fps,
    ])
    for feature in FEATURES:
        command.extend(['--ez', feature, LaunchConfiguration(feature).perform(context)])

    return [ExecuteProcess(cmd=command, output='screen')]


def generate_launch_description():
    arguments = [
        DeclareLaunchArgument('adb_serial', default_value='', description='Optional ADB serial'),
        DeclareLaunchArgument('ros_domain_id', default_value='63', description='Quest ROS domain'),
        DeclareLaunchArgument('camera_fps', default_value='8', description='FPS per camera'),
    ]
    arguments.extend(
        DeclareLaunchArgument(name, default_value='true', choices=['true', 'false'],
                              description=description)
        for name, description in FEATURES.items()
    )
    return LaunchDescription([*arguments, OpaqueFunction(function=launch_quest)])
