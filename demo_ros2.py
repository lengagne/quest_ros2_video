#!/usr/bin/env python3
"""Publish independent test cards and report Quest camera frames."""

import argparse

import cv2
import numpy as np
import rclpy
from rclpy.node import Node
from rclpy.qos import QoSProfile, ReliabilityPolicy
from sensor_msgs.msg import CompressedImage, Image


class VideoDemo(Node):
    def __init__(self, two_views, publish_raw):
        super().__init__('quest_video_demo')
        qos = QoSProfile(depth=1, reliability=ReliabilityPolicy.BEST_EFFORT)
        self.received = 0
        self.sequence = 0
        self.sides = ('left', 'right') if two_views else ('left',)
        self.displays = {
            side: self.create_publisher(
                CompressedImage, f'/quest/display/{side}/compressed', qos
            )
            for side in self.sides
        }
        self.raw = None
        if publish_raw:
            from cv_bridge import CvBridge
            self.bridge = CvBridge()
            self.raw = self.create_publisher(Image, '/quest/camera/left/image_raw', 1)
        self.camera = self.create_subscription(
            CompressedImage, '/quest/camera/left/image_raw/compressed',
            self.on_camera, qos,
        )
        self.create_timer(0.125, self.publish_cards)
        self.create_timer(2.0, self.report)

    def on_camera(self, message):
        if not message.data:
            return
        self.received += 1
        if self.raw is not None:
            jpeg = np.frombuffer(bytes(message.data), dtype=np.uint8)
            decoded = cv2.imdecode(jpeg, cv2.IMREAD_COLOR)
            if decoded is not None:
                image = self.bridge.cv2_to_imgmsg(decoded, encoding='bgr8')
                image.header = message.header
                self.raw.publish(image)

    def report(self):
        self.get_logger().info(f'Images de la camera Quest en 2 s : {self.received}')
        self.received = 0

    def publish_cards(self):
        self.sequence += 1
        for side, publisher in self.displays.items():
            color = (90, 45, 22) if side == 'left' else (30, 55, 110)
            image = np.full((360, 640, 3), color, dtype=np.uint8)
            cv2.putText(image, f'Ubuntu / ROS 2: {side}', (28, 84),
                        cv2.FONT_HERSHEY_SIMPLEX, 1, (255, 255, 255), 2)
            cv2.putText(image, f'Image {self.sequence}', (28, 150),
                        cv2.FONT_HERSHEY_SIMPLEX, 0.9, (255, 255, 255), 2)
            x = 28 + (self.sequence * 12) % 530
            cv2.rectangle(image, (x, 218), (x + 54, 280), (60, 220, 245), -1)
            success, jpeg = cv2.imencode('.jpg', image, [cv2.IMWRITE_JPEG_QUALITY, 75])
            if success:
                message = CompressedImage()
                message.header.stamp = self.get_clock().now().to_msg()
                message.format = 'bgr8; jpeg compressed bgr8'
                message.data = jpeg.tobytes()
                publisher.publish(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--two-views', action='store_true')
    parser.add_argument('--publish-raw', action='store_true')
    args = parser.parse_args()
    rclpy.init()
    node = VideoDemo(args.two_views, args.publish_raw)
    try:
        rclpy.spin(node)
    except KeyboardInterrupt:
        pass
    finally:
        node.destroy_node()
        rclpy.try_shutdown()


if __name__ == '__main__':
    main()
