#!/usr/bin/env python3
"""Publish Oculus Reader controller input from ADB as ROS 2 Joy messages."""

import argparse
import math
import subprocess
import threading
import time

import rclpy
from rclpy.node import Node
from sensor_msgs.msg import Joy


CONTROLLERS = {
    'left': ('L', ('X', 'Y', 'LJ', 'LTr', 'LG')),
    'right': ('R', ('A', 'B', 'RJ', 'RTr', 'RG')),
}
STALE_AFTER = 0.3


def parse_sample(line):
    """Read the button fields after the pose payload in an Oculus Reader log."""
    _, separator, payload = line.partition('&')
    if not separator or '&' in payload:
        return None

    fields = {}
    pressed = set()
    for entry in payload.split(','):
        tokens = entry.split()
        if len(tokens) == 1:
            pressed.add(tokens[0])
        elif tokens:
            fields[tokens[0]] = tokens[1:]
    if not pressed.intersection(('L', 'R')):
        return None

    def axis(name, index, lower=0.0):
        try:
            value = float(fields[name][index])
        except (KeyError, IndexError, ValueError):
            return 0.0
        return min(1.0, max(lower, value)) if math.isfinite(value) else 0.0

    result = {}
    for hand, (marker, buttons) in CONTROLLERS.items():
        if marker in pressed:
            result[hand] = (
                [axis(f'{hand}JS', 0, -1.0), axis(f'{hand}JS', 1, -1.0),
                 axis(f'{hand}Trig', 0), axis(f'{hand}Grip', 0)],
                [int(button in pressed) for button in buttons],
            )
    return result


class QuestJoy(Node):
    def __init__(self, serial):
        super().__init__('quest_joy')
        self.joy_publishers = {
            hand: self.create_publisher(Joy, f'/quest/controller/{hand}/joy', 1)
            for hand in CONTROLLERS
        }
        self.lock = threading.Lock()
        self.latest = {}
        self.last_received = None
        self.active_hands = set()
        self.started_at = time.monotonic()
        self.warned = False

        adb = ['adb', '-s', serial] if serial else ['adb']
        self.process = subprocess.Popen(
            adb + ['logcat', '-T', '1', '-v', 'raw', 'wE9ryARX:V', '*:S'],
            stdout=subprocess.PIPE, text=True, errors='replace',
        )
        self.reader = threading.Thread(target=self.read_log, daemon=True)
        self.reader.start()
        self.create_timer(1 / 30, self.publish_state)

    def read_log(self):
        for line in self.process.stdout:
            sample = parse_sample(line)
            if sample is not None:
                with self.lock:
                    self.latest = sample
                    self.last_received = time.monotonic()

    def publish_state(self):
        now = time.monotonic()
        with self.lock:
            timestamp = self.last_received
            sample = self.latest if timestamp is not None and now - timestamp < STALE_AFTER else {}

        for hand, (axes, buttons) in sample.items():
            self.send(hand, axes, buttons)
        for hand in self.active_hands - sample.keys():
            self.send(hand, [0.0] * 4, [0] * 5)
        self.active_hands = set(sample)

        if sample:
            self.warned = False
        elif not self.warned and now - (timestamp or self.started_at) > 2.0:
            self.get_logger().warning(
                'Aucune donnée Touch. Vérifie la liaison ADB et ouvre Oculus Reader au premier plan.'
            )
            self.warned = True

    def send(self, hand, axes, buttons):
        message = Joy()
        message.header.stamp = self.get_clock().now().to_msg()
        message.axes = axes
        message.buttons = buttons
        self.joy_publishers[hand].publish(message)

    def close(self):
        if self.process.poll() is None:
            self.process.terminate()
            try:
                self.process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait()
        self.reader.join(timeout=2)
        self.process.stdout.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', help='Numéro de série ADB si plusieurs appareils sont connectés.')
    args = parser.parse_args()
    rclpy.init()
    node = None
    try:
        node = QuestJoy(args.serial)
        rclpy.spin(node)
    except KeyboardInterrupt:
        pass
    finally:
        if node is not None:
            node.close()
            node.destroy_node()
        rclpy.try_shutdown()


if __name__ == '__main__':
    main()
