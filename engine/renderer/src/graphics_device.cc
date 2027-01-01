#include "graphics_device.h"

#include <nvrhi/validation.h>
#include <nvrhi/vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <exception>
#include <format>
#include <map>
#include <mutex>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>
#include <vulkan/vulkan.hpp>

// NVRHI calls Vulkan through this global table. The program must define it
// exactly once.
VULKAN_HPP_DEFAULT_DISPATCH_LOADER_DYNAMIC_STORAGE

namespace moengine {
namespace {

constexpr uint32_t kFramesInFlight = 2;
constexpr uint32_t kVulkanVersion = VK_API_VERSION_1_3;

// Vulkan functions. We call the C API, because the C++ one throws.
const auto& Vk() { return VULKAN_HPP_DEFAULT_DISPATCHER; }

Status VulkanError(std::string_view action, VkResult result) {
  return Status(StatusCode::kUnavailable,
                std::format("cannot {}: {}", action,
                            vk::to_string(static_cast<vk::Result>(result))));
}

// Runs a Vulkan function that fills an array, in its usual two steps.
template <typename T, typename Function>
std::vector<T> Enumerate(const Function& function) {
  std::vector<T> items;
  uint32_t count = 0;
  VkResult result = VK_INCOMPLETE;
  while (result == VK_INCOMPLETE) {
    if (function(&count, static_cast<T*>(nullptr)) != VK_SUCCESS) return {};
    items.resize(count);
    result = function(&count, items.data());
  }
  items.resize(result == VK_SUCCESS ? count : 0);
  return items;
}

bool Contains(const std::vector<VkExtensionProperties>& available,
              std::string_view name) {
  return std::ranges::any_of(available, [name](const auto& extension) {
    return name == extension.extensionName;
  });
}

// Counts and logs messages from NVRHI and Vulkan. Called from any thread.
class MessageHandler : public nvrhi::IMessageCallback {
 public:
  explicit MessageHandler(Logger* logger) : logger_(logger) {}

  void message(nvrhi::MessageSeverity severity, const char* text) override {
    Report(severity == nvrhi::MessageSeverity::Info      ? LogLevel::kDebug
           : severity == nvrhi::MessageSeverity::Warning ? LogLevel::kWarning
                                                         : LogLevel::kError,
           text);
  }

  void Report(LogLevel level, std::string_view text) {
    if (level >= LogLevel::kWarning) ++problem_count_;
    if (logger_) logger_->Log(level, "graphics", text);
  }

  int problem_count() const { return problem_count_; }

 private:
  Logger* const logger_;
  std::atomic<int> problem_count_ = 0;
};

VKAPI_ATTR VkBool32 VKAPI_CALL
OnVulkanMessage(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                VkDebugUtilsMessageTypeFlagsEXT /*types*/,
                const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
  static_cast<MessageHandler*>(user)->Report(
      severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT
          ? LogLevel::kError
          : LogLevel::kWarning,
      data->pMessage);
  return VK_FALSE;
}

struct Features {
  VkPhysicalDeviceFeatures2 core = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  VkPhysicalDeviceVulkan11Features v11 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES};
  VkPhysicalDeviceVulkan12Features v12 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  VkPhysicalDeviceVulkan13Features v13 = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};

  // Returns `core` with the others chained to it.
  VkPhysicalDeviceFeatures2* Link() {
    core.pNext = &v11;
    v11.pNext = &v12;
    v12.pNext = &v13;
    v13.pNext = nullptr;
    return &core;
  }
};

// Copies the features the engine needs from `available` to `wanted`. Returns
// the names of those that are missing.
std::vector<std::string> SelectFeatures(const Features& available,
                                        Features& wanted) {
  std::vector<std::string> missing;
  const auto require = [&missing](std::string_view name, VkBool32 supported,
                                  VkBool32& feature) {
    feature = supported;
    if (!supported) missing.emplace_back(name);
  };
  const VkPhysicalDeviceFeatures& core = available.core.features;
  VkPhysicalDeviceFeatures& core_wanted = wanted.core.features;
  require("samplerAnisotropy", core.samplerAnisotropy,
          core_wanted.samplerAnisotropy);
  require("imageCubeArray", core.imageCubeArray, core_wanted.imageCubeArray);
  require("independentBlend", core.independentBlend,
          core_wanted.independentBlend);
  require("shaderStorageImageExtendedFormats",
          core.shaderStorageImageExtendedFormats,
          core_wanted.shaderStorageImageExtendedFormats);
  require("shaderDrawParameters", available.v11.shaderDrawParameters,
          wanted.v11.shaderDrawParameters);
  require("timelineSemaphore", available.v12.timelineSemaphore,
          wanted.v12.timelineSemaphore);
  require("dynamicRendering", available.v13.dynamicRendering,
          wanted.v13.dynamicRendering);
  require("synchronization2", available.v13.synchronization2,
          wanted.v13.synchronization2);
  require("shaderDemoteToHelperInvocation",
          available.v13.shaderDemoteToHelperInvocation,
          wanted.v13.shaderDemoteToHelperInvocation);
  require("maintenance4", available.v13.maintenance4, wanted.v13.maintenance4);
  return missing;
}

struct Adapter {
  VkPhysicalDevice device = VK_NULL_HANDLE;
  VkPhysicalDeviceProperties properties = {};
  uint32_t queue_family = 0;
  Features features;
  std::vector<const char*> extensions;
};

// Examines one GPU. Returns why it is unsuitable, if it is.
StatusOr<Adapter> ExamineAdapter(VkPhysicalDevice device,
                                 VkSurfaceKHR surface) {
  Adapter adapter;
  adapter.device = device;
  Vk().vkGetPhysicalDeviceProperties(device, &adapter.properties);
  const auto unsuitable = [&adapter](std::string_view reason) {
    return Status(StatusCode::kUnavailable,
                  std::format("{}: {}", adapter.properties.deviceName, reason));
  };
  if (adapter.properties.apiVersion < kVulkanVersion) {
    return unsuitable("the driver does not support Vulkan 1.3");
  }

  Features available;
  Vk().vkGetPhysicalDeviceFeatures2(device, available.Link());
  const std::vector<std::string> missing =
      SelectFeatures(available, adapter.features);
  if (!missing.empty()) {
    std::string names;
    for (const std::string& name : missing) names += " " + name;
    return unsuitable("missing features:" + names);
  }

  const auto extensions =
      Enumerate<VkExtensionProperties>([device](uint32_t* count, auto* items) {
        return Vk().vkEnumerateDeviceExtensionProperties(device, nullptr, count,
                                                         items);
      });
  if (surface) {
    if (!Contains(extensions, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) {
      return unsuitable("it cannot present to a window");
    }
    adapter.extensions.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
  }
  // Must be enabled where it exists, which is on MoltenVK.
  constexpr const char* kPortability = "VK_KHR_portability_subset";
  if (Contains(extensions, kPortability)) {
    adapter.extensions.push_back(kPortability);
  }

  uint32_t count = 0;
  Vk().vkGetPhysicalDeviceQueueFamilyProperties(device, &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  Vk().vkGetPhysicalDeviceQueueFamilyProperties(device, &count,
                                                families.data());
  for (uint32_t i = 0; i < count; ++i) {
    constexpr VkQueueFlags kNeeded =
        VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    if ((families[i].queueFlags & kNeeded) != kNeeded) continue;
    VkBool32 can_present = VK_TRUE;
    if (surface) {
      Vk().vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface,
                                                &can_present);
    }
    if (can_present) {
      adapter.queue_family = i;
      return adapter;
    }
  }
  return unsuitable("no queue supports drawing, compute and presenting");
}

// Higher is better.
int AdapterRank(const Adapter& adapter) {
  switch (adapter.properties.deviceType) {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
      return 3;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
      return 2;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
      return 1;
    default:
      return 0;
  }
}

StatusOr<Adapter> ChooseAdapter(VkInstance instance, VkSurfaceKHR surface) {
  const auto devices = Enumerate<VkPhysicalDevice>(
      [instance](uint32_t* count, VkPhysicalDevice* items) {
        return Vk().vkEnumeratePhysicalDevices(instance, count, items);
      });
  std::optional<Adapter> best;
  std::string problems;
  for (VkPhysicalDevice const device : devices) {
    StatusOr<Adapter> adapter = ExamineAdapter(device, surface);
    if (!adapter.ok()) {
      problems += "; " + adapter.status().message();
    } else if (!best || AdapterRank(*adapter) > AdapterRank(*best)) {
      best = *std::move(adapter);
    }
  }
  if (!best) {
    return Status(StatusCode::kUnavailable, "no suitable GPU found" + problems);
  }
  return *std::move(best);
}

}  // namespace

class GraphicsDevice::Impl {
 public:
  explicit Impl(const Options& options)
      : options_(options), messages_(options.logger) {}
  ~Impl();
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  // Each may be called once, in this order. After a failure, only destroy.
  Status CreateInstance();
  Status CreateDevice();

  StatusOr<nvrhi::IFramebuffer*> BeginFrame();
  Status EndFrame();

  nvrhi::IDevice* nvrhi() const {
    return validation_ ? validation_.Get() : device_.Get();
  }
  const std::string& adapter_name() const { return adapter_name_; }
  bool is_software() const { return is_software_; }
  int problem_count() const { return messages_.problem_count(); }

 private:
  struct SwapchainImage {
    nvrhi::FramebufferHandle framebuffer;
    // Signaled when drawing is finished. One per image, because presentation
    // may use it until the same image is acquired again.
    VkSemaphore finished = VK_NULL_HANDLE;
  };
  struct FrameSlot {
    VkSemaphore acquired = VK_NULL_HANDLE;
    nvrhi::EventQueryHandle finished;
    bool in_use = false;
  };

  // Replaces the swapchain. Leaves none if the window has no visible area.
  Status CreateSwapchain();
  void ReleaseSwapchainImages();
  StatusOr<VkSemaphore> CreateSemaphore();

  const Options options_;
  MessageHandler messages_;
  std::string adapter_name_;
  bool is_software_ = false;

  VkInstance instance_ = VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE;
  VkPhysicalDevice physical_device_ = VK_NULL_HANDLE;
  VkDevice vulkan_device_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;

  nvrhi::vulkan::DeviceHandle device_;
  nvrhi::DeviceHandle validation_;  // Wraps device_, if enabled.

  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
  WindowSize swapchain_size_;  // The window size it was made for.
  bool swapchain_outdated_ = true;
  std::vector<SwapchainImage> images_;
  uint32_t image_index_ = 0;
  std::array<FrameSlot, kFramesInFlight> slots_;
  uint32_t slot_index_ = 0;
};

GraphicsDevice::Impl::~Impl() {
  if (vulkan_device_) Vk().vkDeviceWaitIdle(vulkan_device_);
  ReleaseSwapchainImages();
  for (FrameSlot& slot : slots_) {
    slot.finished = nullptr;
    if (slot.acquired) {
      Vk().vkDestroySemaphore(vulkan_device_, slot.acquired, nullptr);
    }
  }
  if (device_) {
    try {
      device_->runGarbageCollection();
    } catch (const std::exception& error) {
      // The device was lost. What is left is released with it.
      if (options_.logger) {
        options_.logger->Warning(
            "graphics", std::format("cannot clean up: {}", error.what()));
      }
    }
  }
  validation_ = nullptr;
  device_ = nullptr;
  if (swapchain_) {
    Vk().vkDestroySwapchainKHR(vulkan_device_, swapchain_, nullptr);
  }
  if (vulkan_device_) Vk().vkDestroyDevice(vulkan_device_, nullptr);
  if (surface_) Vk().vkDestroySurfaceKHR(instance_, surface_, nullptr);
  if (messenger_) {
    Vk().vkDestroyDebugUtilsMessengerEXT(instance_, messenger_, nullptr);
  }
  if (instance_) Vk().vkDestroyInstance(instance_, nullptr);
}

Status GraphicsDevice::Impl::CreateInstance() {
  uint32_t version = 0;
  if (!Vk().vkEnumerateInstanceVersion ||
      Vk().vkEnumerateInstanceVersion(&version) != VK_SUCCESS ||
      version < kVulkanVersion) {
    return Status(StatusCode::kUnavailable,
                  "the Vulkan library does not support Vulkan 1.3");
  }

  const auto available = Enumerate<VkExtensionProperties>([](uint32_t* count,
                                                             auto* items) {
    return Vk().vkEnumerateInstanceExtensionProperties(nullptr, count, items);
  });
  std::vector<const char*> extensions;
  if (options_.window) extensions = Window::RequiredVulkanExtensions();
  const bool has_debug_utils =
      Contains(available, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
  if (has_debug_utils) {
    extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
  }
  VkInstanceCreateFlags flags = 0;
  // Without this, the Vulkan loader hides MoltenVK.
  if (Contains(available, VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
    extensions.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
  }

  std::vector<const char*> layers;
  if (options_.enable_validation) {
    constexpr const char* kValidation = "VK_LAYER_KHRONOS_validation";
    const auto installed =
        Enumerate<VkLayerProperties>([](uint32_t* count, auto* items) {
          return Vk().vkEnumerateInstanceLayerProperties(count, items);
        });
    if (std::ranges::any_of(installed, [](const VkLayerProperties& layer) {
          return std::string_view(layer.layerName) == kValidation;
        })) {
      layers.push_back(kValidation);
    }
  }

  const VkDebugUtilsMessengerCreateInfoEXT messenger_info = {
      .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
      .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                         VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
      .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                     VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT,
      .pfnUserCallback = OnVulkanMessage,
      .pUserData = &messages_};

  // MoltenVK otherwise prints to stderr. Its errors reach the messenger.
  const int32_t log_level = 0;
  // With argument buffers, compute shaders sometimes lose what they write to a
  // texture. Seen with MoltenVK 1.4.2 on virtual machines, where Metal has no
  // residency sets. macOS 14 has none either.
  const VkBool32 use_argument_buffers = VK_FALSE;
  const std::array settings_values = {
      VkLayerSettingEXT{.pLayerName = "MoltenVK",
                        .pSettingName = "MVK_CONFIG_LOG_LEVEL",
                        .type = VK_LAYER_SETTING_TYPE_INT32_EXT,
                        .valueCount = 1,
                        .pValues = &log_level},
      VkLayerSettingEXT{.pLayerName = "MoltenVK",
                        .pSettingName = "MVK_CONFIG_USE_METAL_ARGUMENT_BUFFERS",
                        .type = VK_LAYER_SETTING_TYPE_BOOL32_EXT,
                        .valueCount = 1,
                        .pValues = &use_argument_buffers}};
  const VkLayerSettingsCreateInfoEXT settings = {
      .sType = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT,
      .settingCount = static_cast<uint32_t>(settings_values.size()),
      .pSettings = settings_values.data()};
  const bool has_settings =
      Contains(available, VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);
  if (has_settings) extensions.push_back(VK_EXT_LAYER_SETTINGS_EXTENSION_NAME);

  const VkApplicationInfo application = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pEngineName = "moengine",
      .apiVersion = kVulkanVersion};
  const VkInstanceCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pNext = has_settings ? &settings : nullptr,
      .flags = flags,
      .pApplicationInfo = &application,
      .enabledLayerCount = static_cast<uint32_t>(layers.size()),
      .ppEnabledLayerNames = layers.data(),
      .enabledExtensionCount = static_cast<uint32_t>(extensions.size()),
      .ppEnabledExtensionNames = extensions.data()};
  if (const VkResult result = Vk().vkCreateInstance(&info, nullptr, &instance_);
      result != VK_SUCCESS) {
    return VulkanError("start Vulkan", result);
  }
  // Functions loaded for the instance work with every device made from it.
  VULKAN_HPP_DEFAULT_DISPATCHER.init(vk::Instance(instance_));

  if (has_debug_utils) {
    const VkResult result = Vk().vkCreateDebugUtilsMessengerEXT(
        instance_, &messenger_info, nullptr, &messenger_);
    if (result != VK_SUCCESS) {
      return VulkanError("receive Vulkan messages", result);
    }
  }
  if (options_.window) {
    MO_ASSIGN_OR_RETURN(const uint64_t surface,
                        options_.window->CreateVulkanSurface(instance_));
    surface_ = std::bit_cast<VkSurfaceKHR>(surface);
  }
  return OkStatus();
}

Status GraphicsDevice::Impl::CreateDevice() {
  MO_ASSIGN_OR_RETURN(Adapter adapter, ChooseAdapter(instance_, surface_));
  physical_device_ = adapter.device;
  adapter_name_ = adapter.properties.deviceName;
  is_software_ = adapter.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;

  constexpr float kPriority = 1.0f;
  const VkDeviceQueueCreateInfo queue_info = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueFamilyIndex = adapter.queue_family,
      .queueCount = 1,
      .pQueuePriorities = &kPriority};
  const VkDeviceCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .pNext = adapter.features.Link(),
      .queueCreateInfoCount = 1,
      .pQueueCreateInfos = &queue_info,
      .enabledExtensionCount = static_cast<uint32_t>(adapter.extensions.size()),
      .ppEnabledExtensionNames = adapter.extensions.data()};
  if (const VkResult result = Vk().vkCreateDevice(physical_device_, &info,
                                                  nullptr, &vulkan_device_);
      result != VK_SUCCESS) {
    return VulkanError("open the GPU", result);
  }
  Vk().vkGetDeviceQueue(vulkan_device_, adapter.queue_family, 0, &queue_);

  std::vector<const char*> instance_extensions;
  if (messenger_) {
    // Lets NVRHI name resources and passes for debugging tools.
    instance_extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
  }
  nvrhi::vulkan::DeviceDesc desc = {};
  desc.errorCB = &messages_;
  desc.instance = instance_;
  desc.physicalDevice = physical_device_;
  desc.device = vulkan_device_;
  desc.graphicsQueue = queue_;
  desc.graphicsQueueIndex = static_cast<int>(adapter.queue_family);
  desc.instanceExtensions = instance_extensions.data();
  desc.numInstanceExtensions = instance_extensions.size();
  desc.deviceExtensions = adapter.extensions.data();
  desc.numDeviceExtensions = adapter.extensions.size();
  try {
    device_ = nvrhi::vulkan::createDevice(desc);
    if (options_.enable_validation) {
      validation_ = nvrhi::validation::createValidationLayer(device_);
    }
  } catch (const std::exception& error) {
    return Status(StatusCode::kUnavailable,
                  std::format("cannot start NVRHI: {}", error.what()));
  }

  if (surface_) {
    for (FrameSlot& slot : slots_) {
      MO_ASSIGN_OR_RETURN(slot.acquired, CreateSemaphore());
      slot.finished = device_->createEventQuery();
    }
  }
  return OkStatus();
}

StatusOr<VkSemaphore> GraphicsDevice::Impl::CreateSemaphore() {
  const VkSemaphoreCreateInfo info = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  VkSemaphore semaphore = VK_NULL_HANDLE;
  const VkResult result =
      Vk().vkCreateSemaphore(vulkan_device_, &info, nullptr, &semaphore);
  if (result != VK_SUCCESS) return VulkanError("create a semaphore", result);
  return semaphore;
}

void GraphicsDevice::Impl::ReleaseSwapchainImages() {
  for (const SwapchainImage& image : images_) {
    Vk().vkDestroySemaphore(vulkan_device_, image.finished, nullptr);
  }
  images_.clear();
}

Status GraphicsDevice::Impl::CreateSwapchain() {
  // Until this succeeds, so that a failure is followed by another attempt.
  swapchain_outdated_ = true;
  // Nothing may use the old images or their semaphores any more.
  Vk().vkDeviceWaitIdle(vulkan_device_);
  ReleaseSwapchainImages();
  device_->runGarbageCollection();
  VkSwapchainKHR const old_swapchain = std::exchange(swapchain_, nullptr);
  const auto destroy_old = [&] {
    if (old_swapchain) {
      Vk().vkDestroySwapchainKHR(vulkan_device_, old_swapchain, nullptr);
    }
  };

  VkSurfaceCapabilitiesKHR surface = {
      .currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR};
  if (const VkResult result = Vk().vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
          physical_device_, surface_, &surface);
      result != VK_SUCCESS) {
    destroy_old();
    return VulkanError("examine the window", result);
  }
  const WindowSize window_size = options_.window->FramebufferSize();
  // The surface has no size of its own on some systems, such as Wayland.
  const bool surface_has_size = surface.currentExtent.width != UINT32_MAX;
  VkExtent2D extent = surface.currentExtent;
  if (!surface_has_size) {
    extent = {
        std::clamp(static_cast<uint32_t>(window_size.width),
                   surface.minImageExtent.width, surface.maxImageExtent.width),
        std::clamp(static_cast<uint32_t>(window_size.height),
                   surface.minImageExtent.height,
                   surface.maxImageExtent.height)};
  }
  if (extent.width == 0 || extent.height == 0) {
    destroy_old();
    return OkStatus();
  }

  const auto formats = Enumerate<VkSurfaceFormatKHR>(
      [this](uint32_t* count, VkSurfaceFormatKHR* items) {
        return Vk().vkGetPhysicalDeviceSurfaceFormatsKHR(
            physical_device_, surface_, count, items);
      });
  VkSurfaceFormatKHR format = {};
  nvrhi::Format nvrhi_format = nvrhi::Format::UNKNOWN;
  for (const VkSurfaceFormatKHR& candidate : formats) {
    if (candidate.colorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) continue;
    if (candidate.format == VK_FORMAT_B8G8R8A8_SRGB) {
      nvrhi_format = nvrhi::Format::SBGRA8_UNORM;
    } else if (candidate.format == VK_FORMAT_R8G8B8A8_SRGB) {
      nvrhi_format = nvrhi::Format::SRGBA8_UNORM;
    } else {
      continue;
    }
    format = candidate;
    break;
  }
  if (nvrhi_format == nvrhi::Format::UNKNOWN) {
    destroy_old();
    return Status(StatusCode::kUnavailable,
                  "the window does not support 8-bit sRGB color");
  }

  VkPresentModeKHR present_mode = VK_PRESENT_MODE_FIFO_KHR;  // Always there.
  if (!options_.vsync) {
    const auto modes = Enumerate<VkPresentModeKHR>(
        [this](uint32_t* count, VkPresentModeKHR* items) {
          return Vk().vkGetPhysicalDeviceSurfacePresentModesKHR(
              physical_device_, surface_, count, items);
        });
    if (std::ranges::find(modes, VK_PRESENT_MODE_IMMEDIATE_KHR) !=
        modes.end()) {
      present_mode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
  }

  uint32_t image_count = std::max(3u, surface.minImageCount);
  if (surface.maxImageCount > 0) {
    image_count = std::min(image_count, surface.maxImageCount);
  }
  const VkSwapchainCreateInfoKHR info = {
      .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
      .surface = surface_,
      .minImageCount = image_count,
      .imageFormat = format.format,
      .imageColorSpace = format.colorSpace,
      .imageExtent = extent,
      .imageArrayLayers = 1,
      .imageUsage =
          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
      .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .preTransform = surface.currentTransform,
      .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
      .presentMode = present_mode,
      .clipped = VK_TRUE,
      .oldSwapchain = old_swapchain};
  const VkResult result =
      Vk().vkCreateSwapchainKHR(vulkan_device_, &info, nullptr, &swapchain_);
  destroy_old();
  if (result != VK_SUCCESS) {
    swapchain_ = VK_NULL_HANDLE;
    return VulkanError("present to the window", result);
  }

  const auto textures =
      Enumerate<VkImage>([this](uint32_t* count, VkImage* items) {
        return Vk().vkGetSwapchainImagesKHR(vulkan_device_, swapchain_, count,
                                            items);
      });
  for (VkImage const texture : textures) {
    const auto desc = nvrhi::TextureDesc()
                          .setWidth(extent.width)
                          .setHeight(extent.height)
                          .setFormat(nvrhi_format)
                          .setIsRenderTarget(true)
                          .setInitialState(nvrhi::ResourceStates::Present)
                          .setKeepInitialState(true)
                          .setDebugName("Swapchain image");
    const nvrhi::TextureHandle handle = nvrhi()->createHandleForNativeTexture(
        nvrhi::ObjectTypes::VK_Image, nvrhi::Object(texture), desc);
    SwapchainImage image;
    image.framebuffer = nvrhi()->createFramebuffer(
        nvrhi::FramebufferDesc().addColorAttachment(handle));
    MO_ASSIGN_OR_RETURN(image.finished, CreateSemaphore());
    images_.push_back(std::move(image));
  }
  swapchain_size_ = window_size;
  swapchain_outdated_ = false;
  return OkStatus();
}

StatusOr<nvrhi::IFramebuffer*> GraphicsDevice::Impl::BeginFrame() {
  MO_CHECK(options_.window != nullptr, "BeginFrame needs a window");
  const WindowSize size = options_.window->FramebufferSize();
  if (size.width == 0 || size.height == 0 || options_.window->IsMinimized()) {
    return nullptr;
  }

  FrameSlot& slot = slots_[slot_index_];
  if (slot.in_use) {
    device_->waitEventQuery(slot.finished);
    device_->resetEventQuery(slot.finished);
    slot.in_use = false;
  }

  // The window can change again while the swapchain is being replaced.
  constexpr int kAttempts = 3;
  for (int attempt = 0; attempt < kAttempts; ++attempt) {
    if (swapchain_outdated_ || size != swapchain_size_) {
      MO_RETURN_IF_ERROR(CreateSwapchain());
      if (!swapchain_) return nullptr;
    }
    const VkResult result = Vk().vkAcquireNextImageKHR(
        vulkan_device_, swapchain_, /*timeout=*/UINT64_MAX, slot.acquired,
        VK_NULL_HANDLE, &image_index_);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
      swapchain_outdated_ = true;
      continue;
    }
    if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
      return VulkanError("get an image from the window", result);
    }
    // Suboptimal images can be shown; replace the swapchain afterwards.
    if (result == VK_SUBOPTIMAL_KHR) swapchain_outdated_ = true;
    device_->queueWaitForSemaphore(nvrhi::CommandQueue::Graphics, slot.acquired,
                                   0);
    return images_[image_index_].framebuffer.Get();
  }
  return nullptr;
}

Status GraphicsDevice::Impl::EndFrame() {
  FrameSlot& slot = slots_[slot_index_];
  VkSemaphore const finished = images_[image_index_].finished;
  // An empty submission carries the signal, after all earlier work.
  device_->queueSignalSemaphore(nvrhi::CommandQueue::Graphics, finished, 0);
  device_->executeCommandLists(nullptr, 0);

  const VkPresentInfoKHR info = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                                 .waitSemaphoreCount = 1,
                                 .pWaitSemaphores = &finished,
                                 .swapchainCount = 1,
                                 .pSwapchains = &swapchain_,
                                 .pImageIndices = &image_index_};
  const VkResult result = Vk().vkQueuePresentKHR(queue_, &info);

  device_->setEventQuery(slot.finished, nvrhi::CommandQueue::Graphics);
  slot.in_use = true;
  slot_index_ = (slot_index_ + 1) % kFramesInFlight;
  device_->runGarbageCollection();

  if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
    swapchain_outdated_ = true;
  } else if (result != VK_SUCCESS) {
    return VulkanError("present to the window", result);
  }
  return OkStatus();
}

StatusOr<void*> GraphicsDevice::LoadVulkan(const std::string& library) {
  // Never unloaded: NVRHI's function table is global, and drivers may leave
  // threads running.
  static std::mutex mutex;
  static auto& loaders = *new std::map<std::string, vk::detail::DynamicLoader>;
  const std::scoped_lock lock(mutex);
  try {
    auto loader = loaders.find(library);
    if (loader == loaders.end()) {
      loader = loaders.emplace(library, library).first;
    }
    const auto function =
        loader->second.getProcAddress<PFN_vkGetInstanceProcAddr>(
            "vkGetInstanceProcAddr");
    if (!function) {
      return Status(StatusCode::kUnavailable, "the Vulkan library is damaged");
    }
    return reinterpret_cast<void*>(function);
  } catch (const std::exception&) {
    return Status(
        StatusCode::kUnavailable,
        "Vulkan is not installed; updating the graphics driver may help");
  }
}

StatusOr<std::unique_ptr<GraphicsDevice>> GraphicsDevice::Create(
    const Options& options) {
  MO_ASSIGN_OR_RETURN(void* const get_proc, LoadVulkan(options.vulkan_library));
  VULKAN_HPP_DEFAULT_DISPATCHER.init(
      reinterpret_cast<PFN_vkGetInstanceProcAddr>(get_proc));
  auto impl = std::make_unique<Impl>(options);
  MO_RETURN_IF_ERROR(impl->CreateInstance());
  MO_RETURN_IF_ERROR(impl->CreateDevice());
  return std::unique_ptr<GraphicsDevice>(new GraphicsDevice(std::move(impl)));
}

GraphicsDevice::GraphicsDevice(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
GraphicsDevice::~GraphicsDevice() = default;

nvrhi::IDevice* GraphicsDevice::nvrhi() const { return impl_->nvrhi(); }
const std::string& GraphicsDevice::adapter_name() const {
  return impl_->adapter_name();
}
bool GraphicsDevice::is_software() const { return impl_->is_software(); }
int GraphicsDevice::problem_count() const { return impl_->problem_count(); }
StatusOr<nvrhi::IFramebuffer*> GraphicsDevice::BeginFrame() {
  return impl_->BeginFrame();
}
Status GraphicsDevice::EndFrame() { return impl_->EndFrame(); }

}  // namespace moengine
