#include <android/log.h>
#include <jni.h>

#include <array>
#include <atomic>
#include <cstdlib>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <geometry_msgs/msg/pose_stamped.hpp>
#include <geometry_msgs/msg/twist_stamped.hpp>
#include <std_msgs/msg/empty.hpp>
#include <rclcpp/rclcpp.hpp>
#include <sensor_msgs/msg/compressed_image.hpp>
#include <sensor_msgs/msg/joy.hpp>

#include "xr_bridge.hpp"

namespace {
using Image = sensor_msgs::msg::CompressedImage;
constexpr auto kMaxJpegBytes = 2 * 1024 * 1024;
constexpr auto kLogTag = "QuestRosVideo";
using Joy = sensor_msgs::msg::Joy;
using Pose = geometry_msgs::msg::PoseStamped;
using Empty = std_msgs::msg::Empty;
constexpr std::array<const char *, 5> kPoseTopics = {
    "/quest/controller/left/pose", "/quest/controller/right/pose", "/quest/head/pose",
    "/quest/controller/left/pose_local", "/quest/controller/right/pose_local"};
constexpr std::array<const char *, 5> kPoseFrames = {
    "quest_left_reset", "quest_right_reset", "quest_local", "quest_local", "quest_local"};
constexpr std::array<const char *, 2> kResetTopics = {
    "/quest/controller/left/reset_pose", "/quest/controller/right/reset_pose"};
using Twist = geometry_msgs::msg::TwistStamped;
constexpr std::array<const char *, 2> kJoyTopics = {
    "/quest/controller/left/joy", "/quest/controller/right/joy"};
constexpr std::array<const char *, 2> kTwistTopics = {
    "/quest/controller/left/twist", "/quest/controller/right/twist"};
constexpr std::array<const char *, 2> kCameraTopics = {
    "/quest/camera/left/image_raw/compressed", "/quest/camera/right/image_raw/compressed"};
constexpr std::array<const char *, 2> kCameraFrames = {
    "quest_left_camera_optical_frame", "quest_right_camera_optical_frame"};
constexpr std::array<unsigned, 2> kCaptureFeatures = {QuestCaptureLeft, QuestCaptureRight};
constexpr std::array<const char *, 2> kDisplayTopics = {
    "/quest/display/left/compressed", "/quest/display/right/compressed"};

class Bridge {
 public:
  Bridge(int domain_id, const std::string &peer, unsigned features) {
    setenv("ROS_LOCALHOST_ONLY", "0", 1);
    if (!peer.empty()) {
      const auto config =
          "<CycloneDDS><Domain><Discovery><Peers><Peer address=\"" + peer +
          "\"/></Peers></Discovery></Domain></CycloneDDS>";
      setenv("CYCLONEDDS_URI", config.c_str(), 1);
    } else {
      unsetenv("CYCLONEDDS_URI");
    }

    rclcpp::InitOptions init_options;
    init_options.set_domain_id(domain_id);
    init_options.shutdown_on_signal = false;
    context_ = std::make_shared<rclcpp::Context>();
    context_->init(0, nullptr, init_options);

    rclcpp::NodeOptions node_options;
    node_options.context(context_);
    node_ = std::make_shared<rclcpp::Node>("quest_ros2_video", node_options);

    const auto qos = rclcpp::SensorDataQoS().keep_last(1);
    for (std::size_t side = 0; side < cameras_.size(); ++side) {
      if (features & kCaptureFeatures[side]) {
        cameras_[side] = node_->create_publisher<Image>(kCameraTopics[side], qos);
      }
    }
    for (std::size_t view = 0; (features & QuestDisplay) && view < kDisplayTopics.size(); ++view) {
      display_[view] = node_->create_subscription<Image>(
          kDisplayTopics[view], qos, [this, view](Image::ConstSharedPtr image) {
            if (image->data.empty() || image->data.size() > kMaxJpegBytes) {
              return;
            }
            std::lock_guard<std::mutex> lock(images_mutex_);
            latest_[view] = std::move(image);
          });
    }

    for (std::size_t hand = 0; hand < joy_.size(); ++hand) {
      if (features & QuestJoy) {
        joy_[hand] = node_->create_publisher<Joy>(kJoyTopics[hand], rclcpp::QoS(1));
      }
      if (features & QuestTwist) {
        twist_[hand] = node_->create_publisher<Twist>(kTwistTopics[hand], rclcpp::QoS(1));
      }
      if (features & QuestHandPose) {
        poses_[hand] = node_->create_publisher<Pose>(kPoseTopics[hand], rclcpp::QoS(1));
        poses_[hand + 3] =
            node_->create_publisher<Pose>(kPoseTopics[hand + 3], rclcpp::QoS(1));
        resets_[hand] = node_->create_subscription<Empty>(
            kResetTopics[hand], rclcpp::QoS(1), [this, hand](Empty::ConstSharedPtr) {
              reset_requested_[hand].store(true);
            });
      }
    }
    if (features & QuestHeadPose) {
      poses_[2] = node_->create_publisher<Pose>(kPoseTopics[2], rclcpp::QoS(1));
    }

    rclcpp::ExecutorOptions executor_options;
    executor_options.context = context_;
    executor_ = std::make_unique<rclcpp::executors::SingleThreadedExecutor>(
        executor_options);
    executor_->add_node(node_);
    thread_ = std::thread([this] {
      try {
        executor_->spin();
      } catch (const std::exception &error) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "DDS executor: %s", error.what());
      }
    });
  }

  ~Bridge() {
    try {
      context_->shutdown("Quest activity stopped");
    } catch (const std::exception &error) {
      __android_log_print(ANDROID_LOG_ERROR, kLogTag, "DDS shutdown: %s", error.what());
    }
    thread_.join();
  }

  void publish(unsigned side, std::vector<uint8_t> jpeg) {
    if (side >= cameras_.size() || !cameras_[side]) return;
    Image image;
    image.header.stamp = node_->now();
    image.header.frame_id = kCameraFrames[side];
    image.format = "bgr8; jpeg compressed bgr8";
    image.data = std::move(jpeg);
    cameras_[side]->publish(image);
  }

  void publish_joy(unsigned hand, const std::array<float, 4> &axes,
                   const std::array<int, 3> &buttons) {
    if (hand >= joy_.size() || !joy_[hand]) return;
    Joy joy;
    joy.header.stamp = node_->now();
    joy.axes.assign(axes.begin(), axes.end());
    joy.buttons.assign(buttons.begin(), buttons.end());
    joy_[hand]->publish(joy);
  }

  void publish_twist(unsigned hand, const std::array<float, 3> &linear,
                     const std::array<float, 3> &angular) {
    if (hand >= twist_.size() || !twist_[hand]) return;
    Twist message;
    message.header.stamp = node_->now();
    message.header.frame_id = "quest_local";
    message.twist.linear.x = linear[0];
    message.twist.linear.y = linear[1];
    message.twist.linear.z = linear[2];
    message.twist.angular.x = angular[0];
    message.twist.angular.y = angular[1];
    message.twist.angular.z = angular[2];
    twist_[hand]->publish(message);
  }

  bool take_reset(unsigned hand) {
    return reset_requested_.at(hand).exchange(false);
  }

  void publish_pose(unsigned index, const std::array<float, 3> &position,
                    const std::array<float, 4> &orientation) {
    if (index >= poses_.size() || !poses_[index]) return;
    Pose message;
    message.header.stamp = node_->now();
    message.header.frame_id = kPoseFrames[index];
    message.pose.position.x = position[0];
    message.pose.position.y = position[1];
    message.pose.position.z = position[2];
    message.pose.orientation.x = orientation[0];
    message.pose.orientation.y = orientation[1];
    message.pose.orientation.z = orientation[2];
    message.pose.orientation.w = orientation[3];
    poses_[index]->publish(message);
  }

  Image::ConstSharedPtr take(int view) {
    std::lock_guard<std::mutex> lock(images_mutex_);
    return std::move(latest_.at(view));
  }

 private:
  rclcpp::Context::SharedPtr context_;
  rclcpp::Node::SharedPtr node_;
  std::array<rclcpp::Publisher<Image>::SharedPtr, 2> cameras_;
  std::array<rclcpp::Publisher<Joy>::SharedPtr, 2> joy_;
  std::array<rclcpp::Publisher<Twist>::SharedPtr, 2> twist_;
  std::array<rclcpp::Publisher<Pose>::SharedPtr, kPoseTopics.size()> poses_;
  std::array<std::atomic<bool>, 2> reset_requested_{{false, false}};
  std::array<rclcpp::Subscription<Empty>::SharedPtr, 2> resets_;
  std::array<rclcpp::Subscription<Image>::SharedPtr, 2> display_;
  std::unique_ptr<rclcpp::executors::SingleThreadedExecutor> executor_;
  std::mutex images_mutex_;
  std::array<Image::ConstSharedPtr, 2> latest_;
  std::thread thread_;
};

std::mutex bridge_mutex;
std::unique_ptr<Bridge> bridge;
}  // namespace

void publish_quest_joy(unsigned hand, const std::array<float, 4> &axes,
                       const std::array<int, 3> &buttons) {
  std::lock_guard<std::mutex> lock(bridge_mutex);
  try {
    if (bridge) bridge->publish_joy(hand, axes, buttons);
  } catch (const std::exception &error) {
    __android_log_print(ANDROID_LOG_ERROR, kLogTag, "Joy : %s", error.what());
  }
}

void publish_quest_twist(unsigned hand, const std::array<float, 3> &linear,
                         const std::array<float, 3> &angular) {
  std::lock_guard<std::mutex> lock(bridge_mutex);
  try {
    if (bridge) bridge->publish_twist(hand, linear, angular);
  } catch (const std::exception &error) {
    __android_log_print(ANDROID_LOG_ERROR, kLogTag, "Twist : %s", error.what());
  }
}

bool take_quest_pose_reset(unsigned hand) {
  std::lock_guard<std::mutex> lock(bridge_mutex);
  return bridge && bridge->take_reset(hand);
}

void publish_quest_pose(unsigned index, const std::array<float, 3> &position,
                        const std::array<float, 4> &orientation) {
  std::lock_guard<std::mutex> lock(bridge_mutex);
  try {
    if (bridge) bridge->publish_pose(index, position, orientation);
  } catch (const std::exception &error) {
    __android_log_print(ANDROID_LOG_ERROR, kLogTag, "Pose : %s", error.what());
  }
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_questros_video_MainActivity_nativeStart(
    JNIEnv *env, jclass, jint domain_id, jstring peer, jint features) {
  const char *chars = env->GetStringUTFChars(peer, nullptr);
  if (!chars) {
    return nullptr;
  }
  std::string peer_ip(chars);
  env->ReleaseStringUTFChars(peer, chars);

  std::lock_guard<std::mutex> lock(bridge_mutex);
  try {
    bridge.reset();
    bridge = std::make_unique<Bridge>(domain_id, peer_ip, static_cast<unsigned>(features));
    return nullptr;
  } catch (const std::exception &error) {
    __android_log_print(ANDROID_LOG_ERROR, kLogTag, "DDS init: %s", error.what());
    return env->NewStringUTF(error.what());
  }
}

extern "C" JNIEXPORT void JNICALL
Java_org_questros_video_MainActivity_nativeStop(JNIEnv *, jclass) {
  std::lock_guard<std::mutex> lock(bridge_mutex);
  bridge.reset();
}

extern "C" JNIEXPORT void JNICALL
Java_org_questros_video_MainActivity_nativePublish(
    JNIEnv *env, jclass, jint side, jbyteArray frame) {
  const auto size = env->GetArrayLength(frame);
  if (size <= 0 || size > kMaxJpegBytes) {
    return;
  }
  std::vector<uint8_t> data(size);
  env->GetByteArrayRegion(frame, 0, size, reinterpret_cast<jbyte *>(data.data()));
  if (env->ExceptionCheck()) {
    return;
  }

  std::lock_guard<std::mutex> lock(bridge_mutex);
  try {
    if (bridge) {
      bridge->publish(static_cast<unsigned>(side), std::move(data));
    }
  } catch (const std::exception &error) {
    __android_log_print(ANDROID_LOG_ERROR, kLogTag, "Publication: %s", error.what());
  }
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_questros_video_MainActivity_nativeTake(JNIEnv *env, jclass, jint view) {
  if (view < 0 || view >= static_cast<jint>(kDisplayTopics.size())) {
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(bridge_mutex);
  auto image = bridge ? bridge->take(view) : nullptr;
  if (!image) {
    return nullptr;
  }

  const auto size = static_cast<jsize>(image->data.size());
  auto result = env->NewByteArray(size);
  if (result) {
    env->SetByteArrayRegion(
        result, 0, size, reinterpret_cast<const jbyte *>(image->data.data()));
  }
  return result;
}
