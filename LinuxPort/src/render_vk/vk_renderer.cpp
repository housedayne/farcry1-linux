// Vulkan renderer: window, device, swapchain, frame loop, uploads, capture.
#include "vk_renderer.h"

#include <SDL.h>
#include <SDL_vulkan.h>
#include <zlib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <sys/stat.h>

bool WritePNG(const char *path, const byte *bgra, int w, int h, bool swapRB);

CVKRenderer *gcpVK = nullptr;

#define VK_CHECK(x) do { VkResult r_ = (x); if (r_ != VK_SUCCESS) { iLog->LogError("Vulkan: %s failed (%d) at %s:%d", #x, (int)r_, __FILE__, __LINE__); } } while (0)

// ---------------------------------------------------------------------------
// Factory, called from PackageRenderConstructor when built as xrendervk.so.

CRenderer *CreateVulkanRenderer()
{
  return new CVKRenderer();
}

CVKRenderer::CVKRenderer()
{
  gcpVK = this;
  // Replace the NULL texture manager with one that makes real images.
  delete m_TexMan;
  m_TexMan = new CVKTexMan;

  m_Proj = vk::Mat4::Identity();
  m_View = vk::Mat4::Identity();

  if (const char *s = getenv("FC_SCREENSHOT_FRAMES"))
  {
    const char *p = s;
    while (*p)
    {
      int n = atoi(p);
      if (n > 0)
        m_ShotFrames.push_back(n);
      while (*p && *p != ',') p++;
      if (*p == ',') p++;
    }
  }
  if (const char *s = getenv("FC_QUIT_AFTER_FRAMES"))
    m_QuitAfterFrames = atoi(s);
  if (const char *s = getenv("FC_SCREENSHOT_DIR"))
    m_ShotDir = s;
}

CVKRenderer::~CVKRenderer()
{
  ShutDown();
  if (gcpVK == this)
    gcpVK = nullptr;
}

// ---------------------------------------------------------------------------
// Validation messages go to the game log (and stderr, so test runs show them).

static VKAPI_ATTR VkBool32 VKAPI_CALL DebugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                    VkDebugUtilsMessageTypeFlagsEXT,
                                                    const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
  ((CVKRenderer *)user)->OnValidationMessage((int)severity, data->pMessage);
  return VK_FALSE;
}

void CVKRenderer::OnValidationMessage(int severity, const char *msg)
{
  if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
  {
    m_nValidationErrors++;
    if (m_nValidationErrors <= 50)
    {
      iLog->LogError("Vulkan validation: %s", msg);
      fprintf(stderr, "[vk error] %s\n", msg);
    }
  }
  else if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
  {
    iLog->LogWarning("Vulkan validation: %s", msg);
    fprintf(stderr, "[vk warning] %s\n", msg);
  }
}

// ---------------------------------------------------------------------------
// Init

WIN_HWND CVKRenderer::Init(int x, int y, int width, int height, unsigned int cbpp, int zbpp, int sbits, bool fullscreen, WIN_HINSTANCE hinst, WIN_HWND Glhwnd, WIN_HDC Glhdc, WIN_HGLRC hGLrc, bool bReInit)
{
  if (!bReInit)
  {
    // While the port is in development a crash in fullscreen can leave the
    // desktop black, so fullscreen needs FC_FULLSCREEN=1 as well as
    // r_Fullscreen.
    if (fullscreen && !(getenv("FC_FULLSCREEN") && atoi(getenv("FC_FULLSCREEN")) != 0))
    {
      iLog->Log("Vulkan renderer: r_Fullscreen ignored during development (set FC_FULLSCREEN=1 to allow it)");
      fprintf(stderr, "[vk] starting windowed; set FC_FULLSCREEN=1 for fullscreen\n");
      fullscreen = false;
    }
    iLog->Log("Vulkan renderer: init %dx%d %s", width, height, fullscreen ? "fullscreen" : "windowed");
    m_bVSync = CV_r_vsync != 0;
    if (!InitWindow(width, height, fullscreen) || !InitInstance() || !InitDevice() ||
        !CreateSwapchain() || !CreatePipelineLayout())
    {
      iLog->LogError("Vulkan renderer: initialisation failed");
      return 0;
    }
  }

  // Engine-side setup (shader scripts, default textures through CVKTexMan).
  CNULLRenderer::Init(x, y, (int)m_SwapExtent.width, (int)m_SwapExtent.height, cbpp, zbpp, sbits, fullscreen, hinst, Glhwnd, Glhdc, hGLrc, bReInit);

  m_width = (int)m_SwapExtent.width;
  m_height = (int)m_SwapExtent.height;
  m_VX = m_VY = 0;
  m_VWidth = m_width;
  m_VHeight = m_height;
  m_FullScreen = fullscreen;
  // What the D3D9 renderer reports for these. With RFT_COMPRESSTEXTURE the
  // engine passes DXT data through; without it, it decompresses with a
  // D3D-only routine. Shader-model flags (RFT_HW_*) come with the 3D renderer.
  m_Features |= RFT_MULTITEXTURE | RFT_SUPPORTZBIAS | RFT_DETAILTEXTURE | RFT_ALLOWANISOTROPIC;
  if (m_bHasBC)
    m_Features |= RFT_COMPRESSTEXTURE;

  FlushUploads();
  return (WIN_HWND)m_Window;
}

bool CVKRenderer::InitWindow(int width, int height, bool fullscreen)
{
  if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0)
  {
    iLog->LogError("SDL video init failed: %s", SDL_GetError());
    return false;
  }
  Uint32 flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
  if (fullscreen)
    flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
  m_Window = SDL_CreateWindow("Far Cry", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, width, height, flags);
  if (!m_Window)
  {
    iLog->LogError("SDL_CreateWindow failed: %s", SDL_GetError());
    return false;
  }
  iLog->Log("Vulkan renderer: SDL video driver '%s'", SDL_GetCurrentVideoDriver());
  return true;
}

bool CVKRenderer::InitInstance()
{
  unsigned int n = 0;
  SDL_Vulkan_GetInstanceExtensions(m_Window, &n, nullptr);
  std::vector<const char *> exts(n);
  SDL_Vulkan_GetInstanceExtensions(m_Window, &n, exts.data());

  bool validation = getenv("FC_VK_VALIDATION") && atoi(getenv("FC_VK_VALIDATION")) != 0;
  std::vector<const char *> layers;
  if (validation)
  {
    uint32_t lc = 0;
    vkEnumerateInstanceLayerProperties(&lc, nullptr);
    std::vector<VkLayerProperties> props(lc);
    vkEnumerateInstanceLayerProperties(&lc, props.data());
    bool found = false;
    for (auto &p : props)
      if (!strcmp(p.layerName, "VK_LAYER_KHRONOS_validation"))
        found = true;
    if (found)
    {
      layers.push_back("VK_LAYER_KHRONOS_validation");
      exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    else
    {
      iLog->LogWarning("FC_VK_VALIDATION set but VK_LAYER_KHRONOS_validation is not installed");
      validation = false;
    }
  }

  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pApplicationName = "Far Cry";
  app.applicationVersion = 1;
  app.pEngineName = "CryENGINE";
  app.engineVersion = 1;
  app.apiVersion = VK_API_VERSION_1_3;

  VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  ci.pApplicationInfo = &app;
  ci.enabledExtensionCount = (uint32_t)exts.size();
  ci.ppEnabledExtensionNames = exts.data();
  ci.enabledLayerCount = (uint32_t)layers.size();
  ci.ppEnabledLayerNames = layers.data();
  VkResult r = vkCreateInstance(&ci, nullptr, &m_Instance);
  if (r != VK_SUCCESS)
  {
    iLog->LogError("vkCreateInstance failed (%d): is a Vulkan driver installed?", (int)r);
    return false;
  }

  if (validation)
  {
    auto create = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(m_Instance, "vkCreateDebugUtilsMessengerEXT");
    VkDebugUtilsMessengerCreateInfoEXT mi{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                     VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    mi.pfnUserCallback = DebugCallback;
    mi.pUserData = this;
    if (create)
      create(m_Instance, &mi, nullptr, &m_Messenger);
    iLog->Log("Vulkan renderer: validation layer enabled");
  }

  if (!SDL_Vulkan_CreateSurface(m_Window, m_Instance, &m_Surface))
  {
    iLog->LogError("SDL_Vulkan_CreateSurface failed: %s", SDL_GetError());
    return false;
  }
  return true;
}

bool CVKRenderer::InitDevice()
{
  uint32_t n = 0;
  vkEnumeratePhysicalDevices(m_Instance, &n, nullptr);
  std::vector<VkPhysicalDevice> devs(n);
  vkEnumeratePhysicalDevices(m_Instance, &n, devs.data());

  int forced = getenv("FC_VK_DEVICE") ? atoi(getenv("FC_VK_DEVICE")) : -1;
  int bestScore = -1;
  for (uint32_t i = 0; i < n; i++)
  {
    VkPhysicalDeviceProperties p;
    vkGetPhysicalDeviceProperties(devs[i], &p);
    if (p.apiVersion < VK_API_VERSION_1_3)
      continue;

    uint32_t ec = 0;
    vkEnumerateDeviceExtensionProperties(devs[i], nullptr, &ec, nullptr);
    std::vector<VkExtensionProperties> ext(ec);
    vkEnumerateDeviceExtensionProperties(devs[i], nullptr, &ec, ext.data());
    bool hasSwap = false, hasPush = false;
    for (auto &e : ext)
    {
      if (!strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) hasSwap = true;
      if (!strcmp(e.extensionName, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME)) hasPush = true;
    }
    if (!hasSwap || !hasPush)
      continue;

    uint32_t qc = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qc, nullptr);
    std::vector<VkQueueFamilyProperties> q(qc);
    vkGetPhysicalDeviceQueueFamilyProperties(devs[i], &qc, q.data());
    int family = -1;
    for (uint32_t f = 0; f < qc; f++)
    {
      VkBool32 present = VK_FALSE;
      vkGetPhysicalDeviceSurfaceSupportKHR(devs[i], f, m_Surface, &present);
      if ((q[f].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present)
      {
        family = (int)f;
        break;
      }
    }
    if (family < 0)
      continue;

    int score = 1;
    if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) score = 3;
    else if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) score = 2;
    if (forced == (int)i) score = 100;
    if (score > bestScore)
    {
      bestScore = score;
      m_Phys = devs[i];
      m_QueueFamily = (uint32_t)family;
    }
  }
  if (!m_Phys)
  {
    iLog->LogError("Vulkan renderer: no GPU with Vulkan 1.3, swapchain and push descriptors");
    return false;
  }

  vkGetPhysicalDeviceProperties(m_Phys, &m_PhysProps);
  vkGetPhysicalDeviceMemoryProperties(m_Phys, &m_MemProps);
  iLog->Log("Vulkan renderer: GPU '%s', Vulkan %d.%d.%d, driver 0x%x", m_PhysProps.deviceName,
            VK_API_VERSION_MAJOR(m_PhysProps.apiVersion), VK_API_VERSION_MINOR(m_PhysProps.apiVersion),
            VK_API_VERSION_PATCH(m_PhysProps.apiVersion), m_PhysProps.driverVersion);

  VkPhysicalDeviceFeatures supported;
  vkGetPhysicalDeviceFeatures(m_Phys, &supported);

  VkPhysicalDeviceVulkan13Features f13{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
  f13.dynamicRendering = VK_TRUE;
  f13.synchronization2 = VK_TRUE;
  VkPhysicalDeviceVulkan12Features f12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
  f12.timelineSemaphore = VK_TRUE;
  f12.pNext = &f13;
  VkPhysicalDeviceFeatures2 f2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
  f2.pNext = &f12;
  f2.features.textureCompressionBC = supported.textureCompressionBC;
  f2.features.samplerAnisotropy = supported.samplerAnisotropy;
  f2.features.fillModeNonSolid = supported.fillModeNonSolid;
  m_bHasBC = supported.textureCompressionBC == VK_TRUE;
  m_MaxAniso = supported.samplerAnisotropy ? m_PhysProps.limits.maxSamplerAnisotropy : 1.0f;

  float prio = 1.0f;
  VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  qi.queueFamilyIndex = m_QueueFamily;
  qi.queueCount = 1;
  qi.pQueuePriorities = &prio;

  const char *devExts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME};
  VkDeviceCreateInfo di{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  di.pNext = &f2;
  di.queueCreateInfoCount = 1;
  di.pQueueCreateInfos = &qi;
  di.enabledExtensionCount = 2;
  di.ppEnabledExtensionNames = devExts;
  VkResult r = vkCreateDevice(m_Phys, &di, nullptr, &m_Device);
  if (r != VK_SUCCESS)
  {
    iLog->LogError("vkCreateDevice failed (%d)", (int)r);
    return false;
  }
  vkGetDeviceQueue(m_Device, m_QueueFamily, 0, &m_Queue);
  m_pfnPushDescriptor = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(m_Device, "vkCmdPushDescriptorSetKHR");

  VkSemaphoreTypeCreateInfo ti{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
  ti.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
  VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
  si.pNext = &ti;
  VK_CHECK(vkCreateSemaphore(m_Device, &si, nullptr, &m_Timeline));

  for (int i = 0; i < FRAMES; i++)
  {
    Frame &f = m_Frames[i];
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.queueFamilyIndex = m_QueueFamily;
    pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
    VK_CHECK(vkCreateCommandPool(m_Device, &pi, nullptr, &f.pool));
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = f.pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    VK_CHECK(vkAllocateCommandBuffers(m_Device, &ai, &f.cmd));
    VkSemaphoreCreateInfo bs{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VK_CHECK(vkCreateSemaphore(m_Device, &bs, nullptr, &f.acquired));
    if (!CreateBuffer(f.vb, VB_SIZE, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
      return false;
  }

  VkCommandPoolCreateInfo upi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  upi.queueFamilyIndex = m_QueueFamily;
  upi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  VK_CHECK(vkCreateCommandPool(m_Device, &upi, nullptr, &m_UploadPool));

  // Depth format: 24-bit depth with stencil like the D3D9 renderer asks for.
  VkFormat cands[] = {VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT, VK_FORMAT_D32_SFLOAT};
  for (VkFormat f : cands)
  {
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(m_Phys, f, &fp);
    if (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
    {
      m_DepthFormat = f;
      break;
    }
  }
  return true;
}

// ---------------------------------------------------------------------------
// Swapchain

bool CVKRenderer::CreateSwapchain()
{
  VkSurfaceCapabilitiesKHR caps;
  VK_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(m_Phys, m_Surface, &caps));

  int dw = 0, dh = 0;
  SDL_Vulkan_GetDrawableSize(m_Window, &dw, &dh);
  VkExtent2D ext = caps.currentExtent;
  if (ext.width == 0xFFFFFFFFu)
  {
    ext.width = (uint32_t)dw;
    ext.height = (uint32_t)dh;
  }
  ext.width = std::max(caps.minImageExtent.width, std::min(caps.maxImageExtent.width, ext.width));
  ext.height = std::max(caps.minImageExtent.height, std::min(caps.maxImageExtent.height, ext.height));
  if (ext.width == 0 || ext.height == 0)
    return false;   // minimised; try again later

  uint32_t fc = 0;
  vkGetPhysicalDeviceSurfaceFormatsKHR(m_Phys, m_Surface, &fc, nullptr);
  std::vector<VkSurfaceFormatKHR> fmts(fc);
  vkGetPhysicalDeviceSurfaceFormatsKHR(m_Phys, m_Surface, &fc, fmts.data());
  // The game's art and blending assume a non-sRGB (gamma-space) back buffer,
  // as on D3D9.
  VkSurfaceFormatKHR chosen = fmts[0];
  for (auto &f : fmts)
    if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
        f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
    {
      chosen = f;
      if (f.format == VK_FORMAT_B8G8R8A8_UNORM)
        break;
    }

  uint32_t pc = 0;
  vkGetPhysicalDeviceSurfacePresentModesKHR(m_Phys, m_Surface, &pc, nullptr);
  std::vector<VkPresentModeKHR> modes(pc);
  vkGetPhysicalDeviceSurfacePresentModesKHR(m_Phys, m_Surface, &pc, modes.data());
  VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR;
  if (!m_bVSync)
  {
    for (auto m : modes)
      if (m == VK_PRESENT_MODE_MAILBOX_KHR)
        mode = m;
    if (mode == VK_PRESENT_MODE_FIFO_KHR)
      for (auto m : modes)
        if (m == VK_PRESENT_MODE_IMMEDIATE_KHR)
          mode = m;
  }

  uint32_t count = std::max(caps.minImageCount, 3u);
  if (caps.maxImageCount)
    count = std::min(count, caps.maxImageCount);

  VkSwapchainKHR old = m_Swapchain;
  VkSwapchainCreateInfoKHR ci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
  ci.surface = m_Surface;
  ci.minImageCount = count;
  ci.imageFormat = chosen.format;
  ci.imageColorSpace = chosen.colorSpace;
  ci.imageExtent = ext;
  ci.imageArrayLayers = 1;
  ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                  (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
  ci.preTransform = caps.currentTransform;
  ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                        ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                        : (VkCompositeAlphaFlagBitsKHR)(caps.supportedCompositeAlpha & -caps.supportedCompositeAlpha);
  ci.presentMode = mode;
  ci.clipped = VK_TRUE;
  ci.oldSwapchain = old;
  VkResult r = vkCreateSwapchainKHR(m_Device, &ci, nullptr, &m_Swapchain);
  if (old)
    vkDestroySwapchainKHR(m_Device, old, nullptr);
  if (r != VK_SUCCESS)
  {
    iLog->LogError("vkCreateSwapchainKHR failed (%d)", (int)r);
    m_Swapchain = VK_NULL_HANDLE;
    return false;
  }

  if (m_SwapFormat != VK_FORMAT_UNDEFINED && m_SwapFormat != chosen.format)
  {
    for (auto &p : m_Pipelines)
      vkDestroyPipeline(m_Device, p.second, nullptr);
    m_Pipelines.clear();
  }
  m_SwapFormat = chosen.format;
  m_SwapExtent = ext;

  uint32_t ic = 0;
  vkGetSwapchainImagesKHR(m_Device, m_Swapchain, &ic, nullptr);
  m_SwapImages.resize(ic);
  vkGetSwapchainImagesKHR(m_Device, m_Swapchain, &ic, m_SwapImages.data());
  m_SwapViews.resize(ic);
  m_RenderDone.resize(ic);
  for (uint32_t i = 0; i < ic; i++)
  {
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = m_SwapImages[i];
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = m_SwapFormat;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VK_CHECK(vkCreateImageView(m_Device, &vi, nullptr, &m_SwapViews[i]));
    VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VK_CHECK(vkCreateSemaphore(m_Device, &si, nullptr, &m_RenderDone[i]));
  }

  // Depth buffer
  VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  ii.imageType = VK_IMAGE_TYPE_2D;
  ii.format = m_DepthFormat;
  ii.extent = {ext.width, ext.height, 1};
  ii.mipLevels = 1;
  ii.arrayLayers = 1;
  ii.samples = VK_SAMPLE_COUNT_1_BIT;
  ii.tiling = VK_IMAGE_TILING_OPTIMAL;
  ii.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
  VK_CHECK(vkCreateImage(m_Device, &ii, nullptr, &m_Depth.image));
  VkMemoryRequirements mr;
  vkGetImageMemoryRequirements(m_Device, m_Depth.image, &mr);
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = mr.size;
  ai.memoryTypeIndex = FindMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  VK_CHECK(vkAllocateMemory(m_Device, &ai, nullptr, &m_Depth.mem));
  VK_CHECK(vkBindImageMemory(m_Device, m_Depth.image, m_Depth.mem, 0));
  VkImageViewCreateInfo dv{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  dv.image = m_Depth.image;
  dv.viewType = VK_IMAGE_VIEW_TYPE_2D;
  dv.format = m_DepthFormat;
  dv.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
  VK_CHECK(vkCreateImageView(m_Device, &dv, nullptr, &m_Depth.view));
  m_Depth.format = m_DepthFormat;
  m_Depth.width = (int)ext.width;
  m_Depth.height = (int)ext.height;

  iLog->Log("Vulkan renderer: swapchain %ux%u, %u images, %s", ext.width, ext.height, ic,
            mode == VK_PRESENT_MODE_FIFO_KHR ? "vsync" : (mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : "immediate"));
  return true;
}

void CVKRenderer::DestroySwapchain()
{
  for (auto v : m_SwapViews)
    vkDestroyImageView(m_Device, v, nullptr);
  for (auto s : m_RenderDone)
    vkDestroySemaphore(m_Device, s, nullptr);
  m_SwapViews.clear();
  m_RenderDone.clear();
  m_SwapImages.clear();
  if (m_Depth.view) vkDestroyImageView(m_Device, m_Depth.view, nullptr);
  if (m_Depth.image) vkDestroyImage(m_Device, m_Depth.image, nullptr);
  if (m_Depth.mem) vkFreeMemory(m_Device, m_Depth.mem, nullptr);
  m_Depth = vk::Image();
}

void CVKRenderer::RecreateSwapchain()
{
  vkDeviceWaitIdle(m_Device);
  DestroySwapchain();
  if (CreateSwapchain())
  {
    m_bSwapchainDirty = false;
    m_width = (int)m_SwapExtent.width;
    m_height = (int)m_SwapExtent.height;
    m_VX = m_VY = 0;
    m_VWidth = m_width;
    m_VHeight = m_height;
  }
}

void CVKRenderer::EnableVSync(bool enable)
{
  if (enable != m_bVSync)
  {
    m_bVSync = enable;
    m_bSwapchainDirty = true;
  }
}

bool CVKRenderer::ChangeResolution(int nNewWidth, int nNewHeight, int nNewColDepth, int nNewRefreshHZ, bool bFullScreen)
{
  if (!m_Window)
    return false;
  if (bFullScreen)
    SDL_SetWindowFullscreen(m_Window, SDL_WINDOW_FULLSCREEN_DESKTOP);
  else
  {
    SDL_SetWindowFullscreen(m_Window, 0);
    SDL_SetWindowSize(m_Window, nNewWidth, nNewHeight);
  }
  m_FullScreen = bFullScreen;
  RecreateSwapchain();
  return true;
}

// ---------------------------------------------------------------------------
// Shutdown

void CVKRenderer::ShutDown(bool bReInit)
{
  if (!m_Device)
  {
    return;
  }
  vkDeviceWaitIdle(m_Device);
  if (bReInit)
    return;

  ReleaseResTextures();

  // Engine-side teardown releases textures (they queue their images).
  // Some textures outlive the engine's teardown (FT_NOREMOVE defaults, the
  // font caches CryFont owns), and FreeResources deletes the texture manager
  // that lists them, so free every image first.
  if (m_TexMan)
    for (int i = 0; i < m_TexMan->m_Textures.Num(); i++)
    {
      STexPicVK *tp = (STexPicVK *)m_TexMan->m_Textures[i];
      if (tp && tp->m_bHasImage)
        tp->ReleaseDriverTexture();
    }
  CNULLRenderer::ShutDown(bReInit);
  vkDeviceWaitIdle(m_Device);
  ReclaimUploads();

  for (int i = 0; i < FRAMES; i++)
  {
    Frame &f = m_Frames[i];
    for (auto &img : f.dead) DestroyImageLater(img);
    for (auto &b : f.deadBuffers) DestroyBuffer(b);
    f.dead.clear();
    f.deadBuffers.clear();
  }
  for (auto &img : m_PendingDead)
  {
    if (img.view) vkDestroyImageView(m_Device, img.view, nullptr);
    if (img.image) vkDestroyImage(m_Device, img.image, nullptr);
    if (img.mem) vkFreeMemory(m_Device, img.mem, nullptr);
  }
  m_PendingDead.clear();
  for (auto &b : m_PendingDeadBuffers) DestroyBuffer(b);
  m_PendingDeadBuffers.clear();
  for (auto &b : m_Upload.staging) DestroyBuffer(b);
  m_Upload.staging.clear();

  for (auto &p : m_Pipelines) vkDestroyPipeline(m_Device, p.second, nullptr);
  m_Pipelines.clear();
  for (auto &s : m_Samplers) vkDestroySampler(m_Device, s.second, nullptr);
  m_Samplers.clear();
  if (m_VS) vkDestroyShaderModule(m_Device, m_VS, nullptr);
  if (m_FS) vkDestroyShaderModule(m_Device, m_FS, nullptr);
  if (m_PipeLayout) vkDestroyPipelineLayout(m_Device, m_PipeLayout, nullptr);
  if (m_SetLayout) vkDestroyDescriptorSetLayout(m_Device, m_SetLayout, nullptr);

  for (int i = 0; i < FRAMES; i++)
  {
    Frame &f = m_Frames[i];
    DestroyBuffer(f.vb);
    if (f.acquired) vkDestroySemaphore(m_Device, f.acquired, nullptr);
    if (f.pool) vkDestroyCommandPool(m_Device, f.pool, nullptr);
    f = Frame();
  }
  if (m_UploadPool) vkDestroyCommandPool(m_Device, m_UploadPool, nullptr);
  if (m_Timeline) vkDestroySemaphore(m_Device, m_Timeline, nullptr);

  DestroySwapchain();
  if (m_Swapchain) vkDestroySwapchainKHR(m_Device, m_Swapchain, nullptr);
  vkDestroyDevice(m_Device, nullptr);
  m_Device = VK_NULL_HANDLE;
  if (m_Surface) vkDestroySurfaceKHR(m_Instance, m_Surface, nullptr);
  if (m_Messenger)
  {
    auto destroy = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(m_Instance, "vkDestroyDebugUtilsMessengerEXT");
    if (destroy) destroy(m_Instance, m_Messenger, nullptr);
  }
  vkDestroyInstance(m_Instance, nullptr);
  m_Instance = VK_NULL_HANDLE;
  if (m_Window)
    SDL_DestroyWindow(m_Window);
  m_Window = nullptr;
  if (m_nValidationErrors)
    fprintf(stderr, "[vk] %d validation errors this run\n", m_nValidationErrors);
}

// ---------------------------------------------------------------------------
// Memory and buffers

uint32_t CVKRenderer::FindMemoryType(uint32_t bits, VkMemoryPropertyFlags props)
{
  for (uint32_t i = 0; i < m_MemProps.memoryTypeCount; i++)
    if ((bits & (1u << i)) && (m_MemProps.memoryTypes[i].propertyFlags & props) == props)
      return i;
  // Fall back to any allowed type (e.g. no DEVICE_LOCAL on some software drivers).
  for (uint32_t i = 0; i < m_MemProps.memoryTypeCount; i++)
    if (bits & (1u << i))
      return i;
  return 0;
}

bool CVKRenderer::CreateBuffer(vk::Buffer &b, VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props)
{
  VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  bi.size = size;
  bi.usage = usage;
  bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
  if (vkCreateBuffer(m_Device, &bi, nullptr, &b.buf) != VK_SUCCESS)
    return false;
  VkMemoryRequirements mr;
  vkGetBufferMemoryRequirements(m_Device, b.buf, &mr);
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = mr.size;
  ai.memoryTypeIndex = FindMemoryType(mr.memoryTypeBits, props);
  if (vkAllocateMemory(m_Device, &ai, nullptr, &b.mem) != VK_SUCCESS)
  {
    vkDestroyBuffer(m_Device, b.buf, nullptr);
    b.buf = VK_NULL_HANDLE;
    iLog->LogError("Vulkan: out of memory allocating a %llu-byte buffer", (unsigned long long)size);
    return false;
  }
  vkBindBufferMemory(m_Device, b.buf, b.mem, 0);
  if (props & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)
    vkMapMemory(m_Device, b.mem, 0, VK_WHOLE_SIZE, 0, &b.mapped);
  b.size = size;
  return true;
}

void CVKRenderer::DestroyBuffer(vk::Buffer &b)
{
  if (b.buf) vkDestroyBuffer(m_Device, b.buf, nullptr);
  if (b.mem) vkFreeMemory(m_Device, b.mem, nullptr);
  b = vk::Buffer();
}

// ---------------------------------------------------------------------------
// Submission serials (one timeline semaphore for every submit)

uint64_t CVKRenderer::CompletedSerial()
{
  uint64_t v = 0;
  vkGetSemaphoreCounterValue(m_Device, m_Timeline, &v);
  return v;
}

void CVKRenderer::WaitSerial(uint64_t serial)
{
  if (!serial || CompletedSerial() >= serial)
    return;
  VkSemaphoreWaitInfo wi{VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO};
  wi.semaphoreCount = 1;
  wi.pSemaphores = &m_Timeline;
  wi.pValues = &serial;
  VK_CHECK(vkWaitSemaphores(m_Device, &wi, UINT64_MAX));
}

// ---------------------------------------------------------------------------
// Uploads: copies are recorded into a batch that is submitted before the
// next frame (or sooner, when the staging memory grows large). Same-queue
// submission order plus the barriers in the batch make the frame see them.

VkCommandBuffer CVKRenderer::UploadCmd()
{
  if (!m_Upload.cmd)
  {
    ReclaimUploads();
    if (!m_FreeUploadCmds.empty())
    {
      m_Upload.cmd = m_FreeUploadCmds.back();
      m_FreeUploadCmds.pop_back();
    }
    else
    {
      VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
      ai.commandPool = m_UploadPool;
      ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      ai.commandBufferCount = 1;
      VK_CHECK(vkAllocateCommandBuffers(m_Device, &ai, &m_Upload.cmd));
    }
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK_CHECK(vkBeginCommandBuffer(m_Upload.cmd, &bi));
  }
  return m_Upload.cmd;
}

void CVKRenderer::FlushUploads()
{
  if (!m_Upload.cmd)
    return;
  VK_CHECK(vkEndCommandBuffer(m_Upload.cmd));
  uint64_t serial = m_NextSerial++;
  VkCommandBufferSubmitInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
  cbi.commandBuffer = m_Upload.cmd;
  VkSemaphoreSubmitInfo sig{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
  sig.semaphore = m_Timeline;
  sig.value = serial;
  sig.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  si.commandBufferInfoCount = 1;
  si.pCommandBufferInfos = &cbi;
  si.signalSemaphoreInfoCount = 1;
  si.pSignalSemaphoreInfos = &sig;
  VK_CHECK(vkQueueSubmit2(m_Queue, 1, &si, VK_NULL_HANDLE));
  m_Upload.serial = serial;
  m_UploadsInFlight.push_back(std::move(m_Upload));
  m_Upload = UploadBatch();
}

void CVKRenderer::ReclaimUploads()
{
  uint64_t done = CompletedSerial();
  for (size_t i = 0; i < m_UploadsInFlight.size();)
  {
    UploadBatch &b = m_UploadsInFlight[i];
    if (b.serial <= done)
    {
      for (auto &s : b.staging)
        DestroyBuffer(s);
      vkResetCommandBuffer(b.cmd, 0);
      m_FreeUploadCmds.push_back(b.cmd);
      m_UploadsInFlight.erase(m_UploadsInFlight.begin() + i);
    }
    else
      i++;
  }
}

bool CVKRenderer::FormatSupported(VkFormat fmt, VkFormatFeatureFlags need)
{
  VkFormatProperties fp;
  vkGetPhysicalDeviceFormatProperties(m_Phys, fmt, &fp);
  return (fp.optimalTilingFeatures & need) == need;
}

bool CVKRenderer::CreateImage(vk::Image &img, VkFormat fmt, int w, int h, int mips, VkComponentMapping swz)
{
  VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
  ii.imageType = VK_IMAGE_TYPE_2D;
  ii.format = fmt;
  ii.extent = {(uint32_t)w, (uint32_t)h, 1};
  ii.mipLevels = (uint32_t)mips;
  ii.arrayLayers = 1;
  ii.samples = VK_SAMPLE_COUNT_1_BIT;
  ii.tiling = VK_IMAGE_TILING_OPTIMAL;
  ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
  if (vkCreateImage(m_Device, &ii, nullptr, &img.image) != VK_SUCCESS)
    return false;
  VkMemoryRequirements mr;
  vkGetImageMemoryRequirements(m_Device, img.image, &mr);
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
  ai.allocationSize = mr.size;
  ai.memoryTypeIndex = FindMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  if (vkAllocateMemory(m_Device, &ai, nullptr, &img.mem) != VK_SUCCESS)
  {
    vkDestroyImage(m_Device, img.image, nullptr);
    img.image = VK_NULL_HANDLE;
    iLog->LogError("Vulkan: out of video memory for a %dx%d texture", w, h);
    return false;
  }
  vkBindImageMemory(m_Device, img.image, img.mem, 0);
  VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  vi.image = img.image;
  vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
  vi.format = fmt;
  vi.components = swz;
  vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, (uint32_t)mips, 0, 1};
  VK_CHECK(vkCreateImageView(m_Device, &vi, nullptr, &img.view));
  img.format = fmt;
  img.width = w;
  img.height = h;
  img.mips = mips;
  return true;
}

static void ImageBarrier(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect, uint32_t baseMip, uint32_t mips,
                         VkImageLayout from, VkImageLayout to,
                         VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                         VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess)
{
  VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
  b.srcStageMask = srcStage;
  b.srcAccessMask = srcAccess;
  b.dstStageMask = dstStage;
  b.dstAccessMask = dstAccess;
  b.oldLayout = from;
  b.newLayout = to;
  b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = image;
  b.subresourceRange = {aspect, baseMip, mips, 0, 1};
  VkDependencyInfo di{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
  di.imageMemoryBarrierCount = 1;
  di.pImageMemoryBarriers = &b;
  vkCmdPipelineBarrier2(cmd, &di);
}

void CVKRenderer::UploadImage(vk::Image &img, const byte *data, const std::vector<VkBufferImageCopy> &regions, size_t size, bool genMips, bool firstUpload)
{
  vk::Buffer staging;
  if (!CreateBuffer(staging, size ? size : 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
    return;
  memcpy(staging.mapped, data, size);

  VkCommandBuffer cmd = UploadCmd();
  ImageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, 0, (uint32_t)img.mips,
               firstUpload ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT, 0,
               VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
  vkCmdCopyBufferToImage(cmd, staging.buf, img.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         (uint32_t)regions.size(), regions.data());

  if (genMips && img.mips > 1)
  {
    int w = img.width, h = img.height;
    for (int m = 1; m < img.mips; m++)
    {
      ImageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)(m - 1), 1,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
      int nw = std::max(1, w / 2), nh = std::max(1, h / 2);
      VkImageBlit blit{};
      blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)(m - 1), 0, 1};
      blit.srcOffsets[1] = {w, h, 1};
      blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)m, 0, 1};
      blit.dstOffsets[1] = {nw, nh, 1};
      vkCmdBlitImage(cmd, img.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, img.image,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
      ImageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)(m - 1), 1,
                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
      w = nw;
      h = nh;
    }
  }

  ImageBarrier(cmd, img.image, VK_IMAGE_ASPECT_COLOR_BIT, 0, (uint32_t)img.mips,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);

  m_Upload.staging.push_back(staging);
  // Keep staging memory bounded while a level streams in hundreds of textures.
  if (m_Upload.staging.size() >= 256)
    FlushUploads();
}

void CVKRenderer::DestroyImageLater(vk::Image &img)
{
  if (img.image)
    m_PendingDead.push_back(img);
  img = vk::Image();
}

// ---------------------------------------------------------------------------
// Window events (keyboard and mouse are read by CryInput's SDL backend)

void CVKRenderer::PumpWindowEvents()
{
  SDL_PumpEvents();
  SDL_Event ev[32];
  int n;
  while ((n = SDL_PeepEvents(ev, 32, SDL_GETEVENT, SDL_FIRSTEVENT, SDL_KEYDOWN - 1)) > 0)
  {
    for (int i = 0; i < n; i++)
    {
      if (ev[i].type == SDL_QUIT)
      {
        iLog->Log("Vulkan renderer: window closed");
        iSystem->Quit();
      }
      else if (ev[i].type == SDL_WINDOWEVENT &&
               (ev[i].window.event == SDL_WINDOWEVENT_SIZE_CHANGED || ev[i].window.event == SDL_WINDOWEVENT_RESTORED))
        m_bSwapchainDirty = true;
    }
  }
  // Nothing reads these yet (drag-and-drop, audio hotplug, render resets).
  SDL_FlushEvents(SDL_DROPFILE, SDL_USEREVENT - 1);
}

// ---------------------------------------------------------------------------
// Frame loop

void CVKRenderer::BeginRendering(bool clearColor)
{
  Frame &f = m_Frames[m_FrameIdx];
  VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  ca.imageView = m_SwapViews[m_ImageIdx];
  ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  ca.loadOp = clearColor ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
  ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  ca.clearValue.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
  VkRenderingAttachmentInfo da{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
  da.imageView = m_Depth.view;
  da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  da.loadOp = clearColor ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
  da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  da.clearValue.depthStencil = {1.0f, 0};
  VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
  ri.renderArea = {{0, 0}, m_SwapExtent};
  ri.layerCount = 1;
  ri.colorAttachmentCount = 1;
  ri.pColorAttachments = &ca;
  ri.pDepthAttachment = &da;
  vkCmdBeginRendering(f.cmd, &ri);
  m_bRendering = true;
}

void CVKRenderer::EndRendering()
{
  if (m_bRendering)
    vkCmdEndRendering(m_Frames[m_FrameIdx].cmd);
  m_bRendering = false;
}

void CVKRenderer::BeginFrame()
{
  if (!m_Device || m_bInFrame)
    return;
  PumpWindowEvents();
  if (m_bSwapchainDirty || !m_Swapchain)
    RecreateSwapchain();
  if (!m_Swapchain)
    return;   // minimised

  Frame &f = m_Frames[m_FrameIdx];
  WaitSerial(f.serial);
  for (auto &img : f.dead)
  {
    if (img.view) vkDestroyImageView(m_Device, img.view, nullptr);
    if (img.image) vkDestroyImage(m_Device, img.image, nullptr);
    if (img.mem) vkFreeMemory(m_Device, img.mem, nullptr);
  }
  f.dead.clear();
  for (auto &b : f.deadBuffers)
    DestroyBuffer(b);
  f.deadBuffers.clear();
  f.vbUsed = 0;
  ReclaimUploads();

  VkResult r = vkAcquireNextImageKHR(m_Device, m_Swapchain, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &m_ImageIdx);
  if (r == VK_ERROR_OUT_OF_DATE_KHR)
  {
    RecreateSwapchain();
    if (!m_Swapchain)
      return;
    r = vkAcquireNextImageKHR(m_Device, m_Swapchain, UINT64_MAX, f.acquired, VK_NULL_HANDLE, &m_ImageIdx);
  }
  if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR)
  {
    iLog->LogError("vkAcquireNextImageKHR failed (%d)", (int)r);
    return;
  }
  if (r == VK_SUBOPTIMAL_KHR)
    m_bSwapchainDirty = true;

  vkResetCommandPool(m_Device, f.pool, 0);
  VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  VK_CHECK(vkBeginCommandBuffer(f.cmd, &bi));

  ImageBarrier(f.cmd, m_SwapImages[m_ImageIdx], VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
               VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
  VkImageAspectFlags depthAspect = VK_IMAGE_ASPECT_DEPTH_BIT;
  if (m_DepthFormat != VK_FORMAT_D32_SFLOAT)
    depthAspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
  ImageBarrier(f.cmd, m_Depth.image, depthAspect, 0, 1,
               VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
  BeginRendering(true);

  m_bInFrame = true;
  m_bScissor = false;
  m_VX = m_VY = 0;
  m_VWidth = m_width;
  m_VHeight = m_height;
  m_Proj = vk::Mat4::Identity();
  m_View = vk::Mat4::Identity();
  m_ProjStack.clear();
  m_ViewStack.clear();
  m_bFontMode = false;
}

void CVKRenderer::Update()
{
  if (!m_Device)
    return;
  if (!m_bInFrame)
  {
    // Loading without frames still has to push its uploads out.
    FlushUploads();
    m_TexMan->Update();
    return;
  }

  Frame &f = m_Frames[m_FrameIdx];

  // Test aid: FC_VK_TEST_TEXTURE=<game texture path> draws it over the frame,
  // to check the texture loader on real game data without a level.
  if (const char *tex = getenv("FC_VK_TEST_TEXTURE"))
  {
    static int id = -1;
    if (id < 0)
    {
      id = (int)LoadTexture(tex);
      STexPic *tp = id > 0 ? m_TexMan->GetByID(id) : NULL;
      fprintf(stderr, "[vk] test texture '%s' -> id %d, %dx%d, format %d, mips %d, image %d\n", tex, id,
              tp ? tp->m_Width : 0, tp ? tp->m_Height : 0, tp ? (int)tp->m_ETF : -1, tp ? tp->m_nMips : 0,
              tp ? (int)((STexPicVK *)tp)->m_bHasImage : 0);
    }
    if (id > 0)
    {
      int st = m_CurState;
      EF_SetState(GS_NODEPTHTEST | GS_BLSRC_SRCALPHA | GS_BLDST_ONEMINUSSRCALPHA);
      Draw2dImage(100, 100, 600, 400, id, 0, 1, 1, 0);
      EF_SetState(st);
    }
  }

  EndRendering();

  // Frame capture for remote testing (FC_SCREENSHOT_FRAMES) and the
  // "ScreenShot" console command.
  std::string shotPath;
  for (int n : m_ShotFrames)
    if (n == m_nFrame + 1)
    {
      char name[512];
      snprintf(name, sizeof(name), "%s%sframe_%05d.png", m_ShotDir.c_str(), m_ShotDir.empty() ? "" : "/", m_nFrame + 1);
      shotPath = name;
    }
  if (shotPath.empty() && !m_PendingShot.empty())
    shotPath = m_PendingShot;
  m_PendingShot.clear();
  vk::Buffer readback;
  if (!shotPath.empty())
  {
    VkDeviceSize sz = (VkDeviceSize)m_SwapExtent.width * m_SwapExtent.height * 4;
    if (CreateBuffer(readback, sz, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
    {
      ImageBarrier(f.cmd, m_SwapImages[m_ImageIdx], VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
      VkBufferImageCopy c{};
      c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      c.imageExtent = {m_SwapExtent.width, m_SwapExtent.height, 1};
      vkCmdCopyImageToBuffer(f.cmd, m_SwapImages[m_ImageIdx], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.buf, 1, &c);
      ImageBarrier(f.cmd, m_SwapImages[m_ImageIdx], VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                   VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0);
    }
    else
      shotPath.clear();
  }
  if (shotPath.empty())
    ImageBarrier(f.cmd, m_SwapImages[m_ImageIdx], VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0);
  VK_CHECK(vkEndCommandBuffer(f.cmd));

  FlushUploads();

  uint64_t serial = m_NextSerial++;
  VkCommandBufferSubmitInfo cbi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
  cbi.commandBuffer = f.cmd;
  VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
  wait.semaphore = f.acquired;
  wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT;
  VkSemaphoreSubmitInfo sig[2] = {{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}, {VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO}};
  sig[0].semaphore = m_RenderDone[m_ImageIdx];
  sig[0].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  sig[1].semaphore = m_Timeline;
  sig[1].value = serial;
  sig[1].stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  VkSubmitInfo2 si{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
  si.waitSemaphoreInfoCount = 1;
  si.pWaitSemaphoreInfos = &wait;
  si.commandBufferInfoCount = 1;
  si.pCommandBufferInfos = &cbi;
  si.signalSemaphoreInfoCount = 2;
  si.pSignalSemaphoreInfos = sig;
  VK_CHECK(vkQueueSubmit2(m_Queue, 1, &si, VK_NULL_HANDLE));
  f.serial = serial;
  // Textures released up to now may still be read by this frame.
  f.dead.insert(f.dead.end(), m_PendingDead.begin(), m_PendingDead.end());
  m_PendingDead.clear();
  f.deadBuffers.insert(f.deadBuffers.end(), m_PendingDeadBuffers.begin(), m_PendingDeadBuffers.end());
  m_PendingDeadBuffers.clear();

  VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
  pi.waitSemaphoreCount = 1;
  pi.pWaitSemaphores = &m_RenderDone[m_ImageIdx];
  pi.swapchainCount = 1;
  pi.pSwapchains = &m_Swapchain;
  pi.pImageIndices = &m_ImageIdx;
  VkResult r = vkQueuePresentKHR(m_Queue, &pi);
  if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR)
    m_bSwapchainDirty = true;

  m_bInFrame = false;
  m_FrameIdx = (m_FrameIdx + 1) % FRAMES;
  m_nFrame++;
  m_TexMan->Update();

  if (!shotPath.empty())
  {
    WaitSerial(serial);
    bool swapRB = m_SwapFormat == VK_FORMAT_B8G8R8A8_UNORM || m_SwapFormat == VK_FORMAT_B8G8R8A8_SRGB;
    if (WritePNG(shotPath.c_str(), (const byte *)readback.mapped, (int)m_SwapExtent.width, (int)m_SwapExtent.height, swapRB))
    {
      iLog->Log("Vulkan renderer: saved %s", shotPath.c_str());
      fprintf(stderr, "[vk] saved %s\n", shotPath.c_str());
    }
    else
      iLog->LogError("Vulkan renderer: could not write %s", shotPath.c_str());
    DestroyBuffer(readback);
  }

  // Test aid: FC_EXEC="<frame>:<command>;<command>..." runs console commands
  // once that frame has been presented, as if typed.
  if (const char *ex = getenv("FC_EXEC"))
  {
    int at = atoi(ex);
    const char *cmds = strchr(ex, ':');
    if (cmds && m_nFrame == at)
    {
      std::string all(cmds + 1);
      size_t start = 0;
      while (start <= all.size())
      {
        size_t end = all.find(';', start);
        if (end == std::string::npos)
          end = all.size();
        std::string c = all.substr(start, end - start);
        if (!c.empty())
        {
          fprintf(stderr, "[vk] exec: %s\n", c.c_str());
          iConsole->ExecuteString(c.c_str());
        }
        start = end + 1;
      }
    }
  }

  if (m_QuitAfterFrames && m_nFrame >= m_QuitAfterFrames)
  {
    iLog->Log("Vulkan renderer: FC_QUIT_AFTER_FRAMES reached (%d)", m_nFrame);
    m_QuitAfterFrames = 0;
    iSystem->Quit();
  }
}

void CVKRenderer::ScreenShot(const char *filename)
{
  // Capture the next frame. Without a name, number them like the D3D9 build.
  char name[512];
  if (filename && *filename)
    snprintf(name, sizeof(name), "%s", filename);
  else
  {
    static int n = 0;
    snprintf(name, sizeof(name), "ScreenShots/FarCry%03d.png", n++);
    mkdir("ScreenShots", 0755);
  }
  m_PendingShot = name;
}

// ---------------------------------------------------------------------------
// PNG writer (8-bit RGB, zlib from the system)

static void PutU32(std::vector<byte> &v, uint32_t x)
{
  v.push_back((byte)(x >> 24));
  v.push_back((byte)(x >> 16));
  v.push_back((byte)(x >> 8));
  v.push_back((byte)x);
}

static void PutChunk(FILE *f, const char *type, const std::vector<byte> &data)
{
  std::vector<byte> buf;
  PutU32(buf, (uint32_t)data.size());
  buf.insert(buf.end(), type, type + 4);
  buf.insert(buf.end(), data.begin(), data.end());
  uLong crc = crc32(0, buf.data() + 4, (uInt)(buf.size() - 4));
  PutU32(buf, (uint32_t)crc);
  fwrite(buf.data(), 1, buf.size(), f);
}

bool WritePNG(const char *path, const byte *px, int w, int h, bool swapRB)
{
  if (!px)
    return false;
  std::vector<byte> raw((size_t)(w * 3 + 1) * h);
  for (int y = 0; y < h; y++)
  {
    byte *row = &raw[(size_t)(w * 3 + 1) * y];
    row[0] = 0;
    const byte *s = px + (size_t)w * 4 * y;
    for (int x = 0; x < w; x++)
    {
      row[1 + x * 3 + 0] = swapRB ? s[x * 4 + 2] : s[x * 4 + 0];
      row[1 + x * 3 + 1] = s[x * 4 + 1];
      row[1 + x * 3 + 2] = swapRB ? s[x * 4 + 0] : s[x * 4 + 2];
    }
  }
  uLongf zsize = compressBound((uLong)raw.size());
  std::vector<byte> z(zsize);
  if (compress2(z.data(), &zsize, raw.data(), (uLong)raw.size(), 6) != Z_OK)
    return false;
  z.resize(zsize);

  FILE *f = fopen(path, "wb");
  if (!f)
    return false;
  static const byte sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
  fwrite(sig, 1, 8, f);
  std::vector<byte> ihdr;
  PutU32(ihdr, (uint32_t)w);
  PutU32(ihdr, (uint32_t)h);
  ihdr.push_back(8);   // bit depth
  ihdr.push_back(2);   // RGB
  ihdr.push_back(0);
  ihdr.push_back(0);
  ihdr.push_back(0);
  PutChunk(f, "IHDR", ihdr);
  PutChunk(f, "IDAT", z);
  PutChunk(f, "IEND", std::vector<byte>());
  fclose(f);
  return true;
}
