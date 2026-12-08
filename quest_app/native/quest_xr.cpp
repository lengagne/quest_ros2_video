#include <android/bitmap.h>
#include <android/log.h>
#include <jni.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "xr_bridge.hpp"

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
constexpr char kLog[] = "QuestRosXR";
constexpr uint32_t kWidth = 1024;
constexpr uint32_t kHeight = 512;
constexpr auto kLeft = "/user/hand/left";
constexpr auto kRight = "/user/hand/right";

std::atomic<bool> requested{false};
std::mutex pixels_mutex;
std::vector<uint8_t> pending_pixels;

void check(XrResult result, const char *operation) {
  if (XR_FAILED(result)) {
    throw std::runtime_error(std::string(operation) + " (" + std::to_string(result) + ")");
  }
}

#define XR_CHECK(call) check((call), #call)

std::array<float, 3> to_ros(XrVector3f value) {
  return {-value.z, -value.x, value.y};
}

std::array<float, 4> to_ros(XrQuaternionf value) {
  return {-value.z, -value.x, value.y, value.w};
}

XrQuaternionf multiply(XrQuaternionf a, XrQuaternionf b) {
  return {a.w*b.x + a.x*b.w + a.y*b.z - a.z*b.y,
          a.w*b.y - a.x*b.z + a.y*b.w + a.z*b.x,
          a.w*b.z + a.x*b.y - a.y*b.x + a.z*b.w,
          a.w*b.w - a.x*b.x - a.y*b.y - a.z*b.z};
}

XrPosef relative_to(XrPosef pose, XrPosef origin) {
  const auto q = origin.orientation;
  const XrQuaternionf inverse{-q.x, -q.y, -q.z, q.w};
  const XrQuaternionf displacement{pose.position.x - origin.position.x,
                                   pose.position.y - origin.position.y,
                                   pose.position.z - origin.position.z, 0.0f};
  const auto delta = multiply(multiply(inverse, displacement), q);
  return {multiply(inverse, pose.orientation), {delta.x, delta.y, delta.z}};
}

class XrPanel {
 public:
  explicit XrPanel(unsigned features) : features_(features) {}
  ~XrPanel() {
    neutralize();
    if (swapchain_ != XR_NULL_HANDLE) xrDestroySwapchain(swapchain_);
    for (auto space : grip_spaces_) {
      if (space != XR_NULL_HANDLE) xrDestroySpace(space);
    }
    if (local_ != XR_NULL_HANDLE) xrDestroySpace(local_);
    if (view_ != XR_NULL_HANDLE) xrDestroySpace(view_);
    if (session_ != XR_NULL_HANDLE) xrDestroySession(session_);
    if (action_set_ != XR_NULL_HANDLE) xrDestroyActionSet(action_set_);
    if (instance_ != XR_NULL_HANDLE) xrDestroyInstance(instance_);
    if (display_ != EGL_NO_DISPLAY) {
      eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
      if (surface_ != EGL_NO_SURFACE) eglDestroySurface(display_, surface_);
      if (context_ != EGL_NO_CONTEXT) eglDestroyContext(display_, context_);
      eglTerminate(display_);
    }
  }

  void start(JavaVM *vm, jobject activity) {
    PFN_xrInitializeLoaderKHR initialize_loader = nullptr;
    XR_CHECK(xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR",
                                  reinterpret_cast<PFN_xrVoidFunction *>(&initialize_loader)));
    XrLoaderInitInfoAndroidKHR loader{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    loader.applicationVM = vm;
    loader.applicationContext = activity;
    XR_CHECK(initialize_loader(reinterpret_cast<const XrLoaderInitInfoBaseHeaderKHR *>(&loader)));

    const char *extensions[] = {
        XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME,
        XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
    };
    XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    android.applicationVM = vm;
    android.applicationActivity = activity;
    XrInstanceCreateInfo info{XR_TYPE_INSTANCE_CREATE_INFO};
    info.next = &android;
    std::strcpy(info.applicationInfo.applicationName, "Quest ROS 2 Video");
    info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    info.enabledExtensionCount = 2;
    info.enabledExtensionNames = extensions;
    XR_CHECK(xrCreateInstance(&info, &instance_));

    XrSystemGetInfo system_info{XR_TYPE_SYSTEM_GET_INFO};
    system_info.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    XR_CHECK(xrGetSystem(instance_, &system_info, &system_));

    PFN_xrGetOpenGLESGraphicsRequirementsKHR graphics_requirements = nullptr;
    XR_CHECK(xrGetInstanceProcAddr(instance_, "xrGetOpenGLESGraphicsRequirementsKHR",
                                  reinterpret_cast<PFN_xrVoidFunction *>(&graphics_requirements)));
    XrGraphicsRequirementsOpenGLESKHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR};
    XR_CHECK(graphics_requirements(instance_, system_, &requirements));
    create_gl();

    XrGraphicsBindingOpenGLESAndroidKHR graphics{XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR};
    graphics.display = display_;
    graphics.config = config_;
    graphics.context = context_;
    XrSessionCreateInfo session_info{XR_TYPE_SESSION_CREATE_INFO};
    session_info.next = &graphics;
    session_info.systemId = system_;
    XR_CHECK(xrCreateSession(instance_, &session_info, &session_));

    XrReferenceSpaceCreateInfo space_info{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    space_info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    space_info.poseInReferenceSpace.orientation.w = 1.0f;
    XR_CHECK(xrCreateReferenceSpace(session_, &space_info, &view_));
    space_info.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    XR_CHECK(xrCreateReferenceSpace(session_, &space_info, &local_));
    create_actions();
    create_swapchain();
  }

  void run() {
    auto stop_deadline = Clock::time_point::max();
    while (!exiting_) {
      poll_events();
      if (exiting_) break;

      if (!requested.load()) {
        neutralize();
        if (!running_) break;
        if (stop_deadline == Clock::time_point::max()) {
          XR_CHECK(xrRequestExitSession(session_));
          stop_deadline = Clock::now() + 1s;
        }
        if (Clock::now() >= stop_deadline) break;
      }
      if (!running_) {
        std::this_thread::sleep_for(15ms);
        continue;
      }

      frame();
    }
  }

 private:
  XrPath path(const char *name) {
    XrPath result = XR_NULL_PATH;
    XR_CHECK(xrStringToPath(instance_, name, &result));
    return result;
  }

  void create_gl() {
    display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr) ||
        !eglBindAPI(EGL_OPENGL_ES_API)) {
      throw std::runtime_error("Initialisation EGL impossible");
    }
    const EGLint config_attrs[] = {
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8, EGL_NONE,
    };
    EGLint count = 0;
    if (!eglChooseConfig(display_, config_attrs, &config_, 1, &count) || !count) {
      throw std::runtime_error("Configuration EGL ES 3 indisponible");
    }
    const EGLint context_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const EGLint surface_attrs[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
    context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, context_attrs);
    surface_ = eglCreatePbufferSurface(display_, config_, surface_attrs);
    if (context_ == EGL_NO_CONTEXT || surface_ == EGL_NO_SURFACE ||
        !eglMakeCurrent(display_, surface_, surface_, context_)) {
      throw std::runtime_error("Contexte OpenGL ES indisponible");
    }
  }

  XrAction action(const char *name, const char *label, XrActionType type) {
    XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
    std::strcpy(info.actionName, name);
    std::strcpy(info.localizedActionName, label);
    info.actionType = type;
    info.countSubactionPaths = hands_.size();
    info.subactionPaths = hands_.data();
    XrAction result = XR_NULL_HANDLE;
    XR_CHECK(xrCreateAction(action_set_, &info, &result));
    return result;
  }

  void create_actions() {
    hands_ = {path(kLeft), path(kRight)};
    XrActionSetCreateInfo set_info{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strcpy(set_info.actionSetName, "quest_joy");
    std::strcpy(set_info.localizedActionSetName, "Quest controllers");
    XR_CHECK(xrCreateActionSet(instance_, &set_info, &action_set_));
    stick_ = action("stick", "Thumbstick", XR_ACTION_TYPE_VECTOR2F_INPUT);
    index_trigger_ = action("index_trigger", "Index trigger", XR_ACTION_TYPE_FLOAT_INPUT);
    squeeze_ = action("squeeze", "Grip trigger", XR_ACTION_TYPE_FLOAT_INPUT);
    grip_pose_ = action("grip_pose", "Grip pose", XR_ACTION_TYPE_POSE_INPUT);
    buttons_ = {
        action("stick_click", "Thumbstick click", XR_ACTION_TYPE_BOOLEAN_INPUT),
        action("primary", "Primary button", XR_ACTION_TYPE_BOOLEAN_INPUT),
        action("secondary", "Secondary button", XR_ACTION_TYPE_BOOLEAN_INPUT),
    };
    const XrActionSuggestedBinding bindings[] = {
        {stick_, path("/user/hand/left/input/thumbstick")},
        {stick_, path("/user/hand/right/input/thumbstick")},
        {index_trigger_, path("/user/hand/left/input/trigger/value")},
        {index_trigger_, path("/user/hand/right/input/trigger/value")},
        {squeeze_, path("/user/hand/left/input/squeeze/value")},
        {squeeze_, path("/user/hand/right/input/squeeze/value")},
        {grip_pose_, path("/user/hand/left/input/grip/pose")},
        {grip_pose_, path("/user/hand/right/input/grip/pose")},
        {buttons_[0], path("/user/hand/left/input/thumbstick/click")},
        {buttons_[0], path("/user/hand/right/input/thumbstick/click")},
        {buttons_[1], path("/user/hand/left/input/x/click")},
        {buttons_[1], path("/user/hand/right/input/a/click")},
        {buttons_[2], path("/user/hand/left/input/y/click")},
        {buttons_[2], path("/user/hand/right/input/b/click")},
    };
    XrInteractionProfileSuggestedBinding suggestion{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    suggestion.interactionProfile = path("/interaction_profiles/oculus/touch_controller");
    suggestion.countSuggestedBindings = std::size(bindings);
    suggestion.suggestedBindings = bindings;
    XR_CHECK(xrSuggestInteractionProfileBindings(instance_, &suggestion));

    XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attach.countActionSets = 1;
    attach.actionSets = &action_set_;
    XR_CHECK(xrAttachSessionActionSets(session_, &attach));

    for (unsigned hand = 0; hand < hands_.size(); ++hand) {
      XrActionSpaceCreateInfo space_info{XR_TYPE_ACTION_SPACE_CREATE_INFO};
      space_info.action = grip_pose_;
      space_info.subactionPath = hands_[hand];
      space_info.poseInActionSpace.orientation.w = 1.0f;
      XR_CHECK(xrCreateActionSpace(session_, &space_info, &grip_spaces_[hand]));
    }
  }

  void create_swapchain() {
    uint32_t count = 0;
    XR_CHECK(xrEnumerateSwapchainFormats(session_, 0, &count, nullptr));
    std::vector<int64_t> formats(count);
    XR_CHECK(xrEnumerateSwapchainFormats(session_, count, &count, formats.data()));
    const auto rgba = std::find(formats.begin(), formats.end(), GL_SRGB8_ALPHA8);
    const auto linear = std::find(formats.begin(), formats.end(), GL_RGBA8);
    if (rgba == formats.end() && linear == formats.end()) {
      throw std::runtime_error("Format OpenXR RGBA8 indisponible");
    }
    XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    info.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT |
                      XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
    info.format = rgba != formats.end() ? *rgba : *linear;
    info.sampleCount = info.faceCount = info.arraySize = info.mipCount = 1;
    info.width = kWidth;
    info.height = kHeight;
    XR_CHECK(xrCreateSwapchain(session_, &info, &swapchain_));
    XR_CHECK(xrEnumerateSwapchainImages(swapchain_, 0, &count, nullptr));
    images_.resize(count, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
    XR_CHECK(xrEnumerateSwapchainImages(swapchain_, count, &count,
        reinterpret_cast<XrSwapchainImageBaseHeader *>(images_.data())));

    pixels_.resize(kWidth * kHeight * 4);
    for (size_t i = 0; i < pixels_.size(); i += 4) {
      pixels_[i] = 15;
      pixels_[i + 1] = 27;
      pixels_[i + 2] = 44;
      pixels_[i + 3] = 255;
    }
  }

  void poll_events() {
    XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
    for (;;) {
      const auto result = xrPollEvent(instance_, &event);
      if (result == XR_EVENT_UNAVAILABLE) return;
      XR_CHECK(result);
      if (event.type == XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING) {
        exiting_ = true;
        return;
      }
      if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
        const auto &change = reinterpret_cast<const XrEventDataSessionStateChanged &>(event);
        focused_ = change.state == XR_SESSION_STATE_FOCUSED;
        switch (change.state) {
          case XR_SESSION_STATE_READY: {
            XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
            begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
            XR_CHECK(xrBeginSession(session_, &begin));
            running_ = true;
            break;
          }
          case XR_SESSION_STATE_STOPPING:
            running_ = false;
            neutralize();
            XR_CHECK(xrEndSession(session_));
            break;
          case XR_SESSION_STATE_EXITING:
          case XR_SESSION_STATE_LOSS_PENDING:
            exiting_ = true;
            return;
          default:
            break;
        }
      }
      event = {XR_TYPE_EVENT_DATA_BUFFER};
    }
  }

  void poll_actions(XrTime display_time) {
    if (features_ & QuestHeadPose) {
      XrSpaceLocation head{XR_TYPE_SPACE_LOCATION};
      if (XR_SUCCEEDED(xrLocateSpace(view_, local_, display_time, &head)) &&
          pose_valid(head)) {
        publish_quest_pose(2, to_ros(head.pose.position), to_ros(head.pose.orientation));
      }
    }
    if (!(features_ & (QuestJoy | QuestHandPose | QuestTwist))) return;

    XrActiveActionSet active_set{action_set_, XR_NULL_PATH};
    XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active_set;
    const auto result = xrSyncActions(session_, &sync);
    if (result == XR_SESSION_NOT_FOCUSED) {
      neutralize();
      return;
    }
    XR_CHECK(result);

    for (unsigned hand = 0; hand < hands_.size(); ++hand) {
      XrActionStateGetInfo get{XR_TYPE_ACTION_STATE_GET_INFO};
      get.subactionPath = hands_[hand];
      if (features_ & QuestJoy) {
        get.action = stick_;
        XrActionStateVector2f stick{XR_TYPE_ACTION_STATE_VECTOR2F};
        XR_CHECK(xrGetActionStateVector2f(session_, &get, &stick));
        std::array<float, 4> axes{};
        if (stick.isActive) {
          axes[0] = stick.currentState.x;
          axes[1] = stick.currentState.y;
        }

        std::array<int, 3> pressed{};
        bool connected = stick.isActive;
        const std::array<XrAction, 2> triggers{index_trigger_, squeeze_};
        for (unsigned trigger = 0; trigger < triggers.size(); ++trigger) {
          get.action = triggers[trigger];
          XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
          XR_CHECK(xrGetActionStateFloat(session_, &get, &state));
          if (state.isActive) {
            axes[trigger + 2] = std::clamp(state.currentState, 0.0f, 1.0f);
            connected = true;
          }
        }
        for (unsigned button = 0; button < buttons_.size(); ++button) {
          get.action = buttons_[button];
          XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
          XR_CHECK(xrGetActionStateBoolean(session_, &get, &state));
          pressed[button] = state.isActive && state.currentState;
          connected = connected || state.isActive;
        }
        if (connected || active_[hand]) publish_quest_joy(hand, axes, pressed);
        active_[hand] = connected;
      }
      if (!(features_ & (QuestHandPose | QuestTwist))) continue;
      get.action = grip_pose_;
      XrActionStatePose grip{XR_TYPE_ACTION_STATE_POSE};
      XR_CHECK(xrGetActionStatePose(session_, &get, &grip));
      if (grip.isActive) publish_tracking(hand, display_time);
    }
  }

  static bool pose_valid(const XrSpaceLocation &location) {
    constexpr XrSpaceLocationFlags required =
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    return (location.locationFlags & required) == required;
  }

  void publish_tracking(unsigned hand, XrTime display_time) {
    XrSpaceVelocity velocity{XR_TYPE_SPACE_VELOCITY};
    XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
    if (features_ & QuestTwist) location.next = &velocity;
    if (XR_FAILED(xrLocateSpace(grip_spaces_[hand], local_, display_time, &location))) return;

    if ((features_ & QuestHandPose) && pose_valid(location)) {
      publish_quest_pose(hand + 3, to_ros(location.pose.position), to_ros(location.pose.orientation));
      const bool reset = take_quest_pose_reset(hand);
      if (reset || !has_origin_[hand]) {
        origins_[hand] = location.pose;
        has_origin_[hand] = true;
      }
      const auto pose = relative_to(location.pose, origins_[hand]);
      publish_quest_pose(hand, to_ros(pose.position), to_ros(pose.orientation));
    }

    constexpr XrSpaceVelocityFlags both =
        XR_SPACE_VELOCITY_LINEAR_VALID_BIT | XR_SPACE_VELOCITY_ANGULAR_VALID_BIT;
    if ((features_ & QuestTwist) && (velocity.velocityFlags & both) == both) {
      publish_quest_twist(hand, to_ros(velocity.linearVelocity), to_ros(velocity.angularVelocity));
    }
  }

  void neutralize() {
    for (unsigned hand = 0; hand < active_.size(); ++hand) {
      if (active_[hand]) publish_quest_joy(hand, {}, {});
      active_[hand] = false;
    }
  }

  void upload_panel() {
    {
      std::lock_guard<std::mutex> lock(pixels_mutex);
      if (!pending_pixels.empty()) {
        pixels_.swap(pending_pixels);
        pending_pixels.clear();
        uploaded_ = false;
      }
    }
    if (uploaded_) return;

    uint32_t index = 0;
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    XR_CHECK(xrAcquireSwapchainImage(swapchain_, &acquire, &index));
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    XR_CHECK(xrWaitSwapchainImage(swapchain_, &wait));
    glBindTexture(GL_TEXTURE_2D, images_.at(index).image);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kWidth, kHeight,
                    GL_RGBA, GL_UNSIGNED_BYTE, pixels_.data());
    const auto error = glGetError();
    glFlush();
    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    XR_CHECK(xrReleaseSwapchainImage(swapchain_, &release));
    if (error != GL_NO_ERROR) {
      throw std::runtime_error("Copie du panneau OpenGL impossible (" + std::to_string(error) + ")");
    }
    uploaded_ = true;
  }

  void frame() {
    XrFrameState state{XR_TYPE_FRAME_STATE};
    XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
    XR_CHECK(xrWaitFrame(session_, &wait, &state));
    XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
    XR_CHECK(xrBeginFrame(session_, &begin));

    if (focused_ && requested.load()) {
      if (Clock::now() >= next_joy_) {
        poll_actions(state.predictedDisplayTime);
        next_joy_ = Clock::now() + 33ms;
      }
    } else {
      neutralize();
    }

    XrCompositionLayerQuad panel{XR_TYPE_COMPOSITION_LAYER_QUAD};
    panel.space = view_;
    panel.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    panel.subImage.swapchain = swapchain_;
    panel.subImage.imageRect.extent = {static_cast<int32_t>(kWidth),
                                       static_cast<int32_t>(kHeight)};
    panel.pose.orientation.w = 1.0f;
    panel.pose.position.z = -1.5f;
    panel.size = {1.35f, 0.675f};

    const XrCompositionLayerBaseHeader *layers[] = {
        reinterpret_cast<const XrCompositionLayerBaseHeader *>(&panel)};
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime = state.predictedDisplayTime;
    end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    if (state.shouldRender) {
      try {
        upload_panel();
        end.layerCount = 1;
        end.layers = layers;
      } catch (...) {
        xrEndFrame(session_, &end);
        throw;
      }
    }
    XR_CHECK(xrEndFrame(session_, &end));
  }

  const unsigned features_;
  std::array<XrPosef, 2> origins_{};
  std::array<bool, 2> has_origin_{};
  XrInstance instance_ = XR_NULL_HANDLE;
  XrSystemId system_ = XR_NULL_SYSTEM_ID;
  XrSession session_ = XR_NULL_HANDLE;
  XrSpace view_ = XR_NULL_HANDLE;
  XrSpace local_ = XR_NULL_HANDLE;
  std::array<XrSpace, 2> grip_spaces_{};
  XrSwapchain swapchain_ = XR_NULL_HANDLE;
  XrActionSet action_set_ = XR_NULL_HANDLE;
  XrAction stick_ = XR_NULL_HANDLE;
  XrAction index_trigger_ = XR_NULL_HANDLE;
  XrAction squeeze_ = XR_NULL_HANDLE;
  XrAction grip_pose_ = XR_NULL_HANDLE;
  std::array<XrAction, 3> buttons_{};
  std::array<XrPath, 2> hands_{};
  std::array<bool, 2> active_{};
  Clock::time_point next_joy_{};
  EGLDisplay display_ = EGL_NO_DISPLAY;
  EGLConfig config_{};
  EGLContext context_ = EGL_NO_CONTEXT;
  EGLSurface surface_ = EGL_NO_SURFACE;
  std::vector<XrSwapchainImageOpenGLESKHR> images_;
  std::vector<uint8_t> pixels_;
  bool uploaded_ = false;
  bool running_ = false;
  bool focused_ = false;
  bool exiting_ = false;
};
}  // namespace

extern "C" JNIEXPORT void JNICALL
Java_org_questros_video_MainActivity_nativeRequestXr(JNIEnv *, jclass, jboolean enabled) {
  requested.store(enabled == JNI_TRUE);
  if (!enabled) {
    std::lock_guard<std::mutex> lock(pixels_mutex);
    pending_pixels.clear();
  }
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_questros_video_MainActivity_nativeRunXr(JNIEnv *env, jclass, jobject activity, jint features) {
  if (!requested.load()) return nullptr;
  try {
    JavaVM *vm = nullptr;
    if (env->GetJavaVM(&vm) != JNI_OK) throw std::runtime_error("JavaVM indisponible");
    XrPanel app(static_cast<unsigned>(features));
    app.start(vm, activity);
    __android_log_print(ANDROID_LOG_INFO, kLog, "Session OpenXR initialisée");
    app.run();
    return nullptr;
  } catch (const std::exception &error) {
    __android_log_print(ANDROID_LOG_ERROR, kLog, "%s", error.what());
    return env->NewStringUTF(error.what());
  }
}

extern "C" JNIEXPORT void JNICALL
Java_org_questros_video_MainActivity_nativePanel(JNIEnv *env, jclass, jobject bitmap) {
  AndroidBitmapInfo info{};
  if (!requested.load() ||
      AndroidBitmap_getInfo(env, bitmap, &info) != ANDROID_BITMAP_RESULT_SUCCESS ||
      info.width != kWidth || info.height != kHeight ||
      info.format != ANDROID_BITMAP_FORMAT_RGBA_8888) return;

  try {
    constexpr size_t row_size = kWidth * 4;
    std::vector<uint8_t> pixels(row_size * kHeight);
    void *buffer = nullptr;
    if (AndroidBitmap_lockPixels(env, bitmap, &buffer) != ANDROID_BITMAP_RESULT_SUCCESS) return;
    const auto *source = static_cast<const uint8_t *>(buffer);
    for (uint32_t row = 0; row < kHeight; ++row) {
      std::memcpy(pixels.data() + row * row_size,
                  source + (kHeight - 1 - row) * info.stride, row_size);
    }
    AndroidBitmap_unlockPixels(env, bitmap);
    std::lock_guard<std::mutex> lock(pixels_mutex);
    if (requested.load()) pending_pixels = std::move(pixels);
  } catch (const std::exception &error) {
    __android_log_print(ANDROID_LOG_ERROR, kLog, "Panneau : %s", error.what());
  }
}
