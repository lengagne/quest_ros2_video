#include <android/log.h>
#include <jni.h>

#include <array>
#include <cstdlib>
#include <cstdint>
#include <exception>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <geometry_msgs/msg/twist_stamped.hpp>
#include <rclcpp/rclcpp.hpp>
#include <sensor_msgs/msg/compressed_image.hpp>
#include <sensor_msgs/msg/joy.hpp>

#include "xr_bridge.hpp"

namespace {
using Image = sensor_msgs::msg::CompressedImage;
constexpr auto kMaxJpegBytes = 2 * 1024 * 1024;
constexpr auto kLogTag = "QuestRosVideo";
using Joy = sensor_msgs::msg::Joy;
using Twist = geometry_msgs::msg::TwistStamped;
constexpr std::array<const char *, 2> kJoyTopics = {
    "/quest/controller/left/joy", "/quest/controller/right/joy"};
constexpr std::array<const char *, 2> kTwistTopics = {
    "/quest/controller/left/twist", "/quest/controller/right/twist"};
constexpr auto kCameraTopic = "/quest/camera/left/image_raw/compressed";
constexpr std::array<const char *, 2> kDisplayTopics = {
    "/quest/display/left/compressed", "/quest/display/right/compressed"};

class Bridge {
 public:
  Bridge(int domain_id, const std::string &peer, bool enable_joy) {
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
    camera_ = node_->create_publisher<Image>(kCameraTopic, qos);
    for (std::size_t view = 0; view < kDisplayTopics.size(); ++view) {
      display_[view] = node_->create_subscription<Image>(
          kDisplayTopics[view], qos, [this, view](Image::ConstSharedPtr image) {
            if (image->data.empty() || image->data.size() > kMaxJpegBytes) {
              return;
            }
            std::lock_guard<std::mutex> lock(images_mutex_);
            latest_[view] = std::move(image);
          });
    }

    if (enable_joy) {
      for (std::size_t hand = 0; hand < joy_.size(); ++hand) {
        joy_[hand] = node_->create_publisher<Joy>(kJoyTopics[hand], rclcpp::QoS(1));
        twist_[hand] = node_->create_publisher<Twist>(kTwistTopics[hand], rclcpp::QoS(1));
      }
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

  void publish(std::vector<uint8_t> jpeg) {
    Image image;
    image.header.stamp = node_->now();
    image.header.frame_id = "quest_left_camera_optical_frame";
    image.format = "bgr8; jpeg compressed bgr8";
    image.data = std::move(jpeg);
    camera_->publish(image);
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

  Image::ConstSharedPtr take(int view) {
    std::lock_guard<std::mutex> lock(images_mutex_);
    return std::move(latest_.at(view));
  }

 private:
  rclcpp::Context::SharedPtr context_;
  rclcpp::Node::SharedPtr node_;
  rclcpp::Publisher<Image>::SharedPtr camera_;
  std::array<rclcpp::Publisher<Joy>::SharedPtr, 2> joy_;
  std::array<rclcpp::Publisher<Twist>::SharedPtr, 2> twist_;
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

extern "C" JNIEXPORT jstring JNICALL
Java_org_questros_video_MainActivity_nativeStart(
    JNIEnv *env, jclass, jint domain_id, jstring peer, jboolean enable_joy) {
  const char *chars = env->GetStringUTFChars(peer, nullptr);
  if (!chars) {
    return nullptr;
  }
  std::string peer_ip(chars);
  env->ReleaseStringUTFChars(peer, chars);

  std::lock_guard<std::mutex> lock(bridge_mutex);
  try {
    bridge.reset();
    bridge = std::make_unique<Bridge>(domain_id, peer_ip, enable_joy == JNI_TRUE);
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
    JNIEnv *env, jclass, jbyteArray frame) {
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
      bridge->publish(std::move(data));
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
