// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include "VkInternal.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <vector>
#include <cassert>
#include <cstring>

#include <mvx/graphics/rhi/Native.hpp>

namespace mvx::rhi {

namespace {

constexpr std::uint32_t kOwnedSlots = 3;

VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                             VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data,
                                             void* user)
{
    auto* impl = static_cast<Device::Impl*>(user);
    if (!impl || !impl->messageCallback)
        return VK_FALSE;
    const int sev = (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)     ? 2
                    : (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) ? 1
                                                                                    : 0;
    impl->messageCallback(sev, data && data->pMessage ? data->pMessage : "");
    return VK_FALSE;
}

bool hasInstanceExtension(const char* name)
{
    std::uint32_t n = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &n, nullptr);
    std::vector<VkExtensionProperties> props(n);
    vkEnumerateInstanceExtensionProperties(nullptr, &n, props.data());
    return std::any_of(props.begin(), props.end(), [&](const auto& p) { return std::strcmp(p.extensionName, name) == 0; });
}

bool hasLayer(const char* name)
{
    std::uint32_t n = 0;
    vkEnumerateInstanceLayerProperties(&n, nullptr);
    std::vector<VkLayerProperties> props(n);
    vkEnumerateInstanceLayerProperties(&n, props.data());
    return std::any_of(props.begin(), props.end(), [&](const auto& p) { return std::strcmp(p.layerName, name) == 0; });
}

DriverInfo::DeviceType toDeviceType(VkPhysicalDeviceType t)
{
    switch (t) {
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return DriverInfo::Integrated;
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return DriverInfo::Discrete;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return DriverInfo::Virtual;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return DriverInfo::Cpu;
    default: return DriverInfo::Unknown;
    }
}

DriverInfo infoFor(VkPhysicalDevice phys)
{
    VkPhysicalDeviceProperties p{};
    vkGetPhysicalDeviceProperties(phys, &p);
    DriverInfo i;
    i.deviceName = p.deviceName;
    i.vendorId = p.vendorID;
    i.deviceId = p.deviceID;
    i.apiVersion = p.apiVersion;
    i.deviceType = toDeviceType(p.deviceType);
    return i;
}

struct InstanceHolder {
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    bool validationActive = false;
};

bool createInstance(const DeviceCreateInfo& info, Device::Impl* sink, InstanceHolder& out, std::string* error)
{
    std::vector<const char*> exts;
    for (const auto& e : info.instanceExtensions)
        exts.push_back(e.c_str());
    std::vector<const char*> layers;
    bool debugUtils = false;
    if (info.validation) {
        if (hasLayer("VK_LAYER_KHRONOS_validation")) {
            layers.push_back("VK_LAYER_KHRONOS_validation");
            out.validationActive = true;
            if (hasInstanceExtension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
                debugUtils = true;
                if (std::none_of(exts.begin(), exts.end(), [](const char* e) { return std::strcmp(e, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0; }))
                    exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
            }
        } else if (info.messageCallback) {
            info.messageCallback(3, "validation requested but VK_LAYER_KHRONOS_validation is not installed");
        }
    }
    if (info.debugMarkers && hasInstanceExtension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME) &&
        std::none_of(exts.begin(), exts.end(), [](const char* e) { return std::strcmp(e, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0; }))
        exts.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = info.applicationName.c_str();
    app.pEngineName = "MVX";
    app.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = static_cast<std::uint32_t>(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    ci.enabledLayerCount = static_cast<std::uint32_t>(layers.size());
    ci.ppEnabledLayerNames = layers.data();
    const VkResult r = vkCreateInstance(&ci, nullptr, &out.instance);
    if (r != VK_SUCCESS) {
        if (error)
            *error = "vkCreateInstance failed (" + std::to_string(r) + "); is a Vulkan driver installed and are the requested instance extensions available?";
        return false;
    }
    if (debugUtils && sink) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(out.instance, "vkCreateDebugUtilsMessengerEXT"));
        if (create) {
            VkDebugUtilsMessengerCreateInfoEXT mi{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
            mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
            mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
            mi.pfnUserCallback = &debugCallback;
            mi.pUserData = sink;
            create(out.instance, &mi, nullptr, &out.messenger);
        }
    }
    return true;
}

void destroyInstance(InstanceHolder& h)
{
    if (h.messenger) {
        auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(h.instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (destroy)
            destroy(h.instance, h.messenger, nullptr);
    }
    if (h.instance)
        vkDestroyInstance(h.instance, nullptr);
    h = {};
}

} // namespace

// ---------------------------------------------------------------- helpers ----

VkFormat toVkFormat(Texture::Format f, const Device::Impl& dev)
{
    switch (f) {
    case Texture::RGBA8: return VK_FORMAT_R8G8B8A8_UNORM;
    case Texture::BGRA8: return VK_FORMAT_B8G8R8A8_UNORM;
    case Texture::R8: return VK_FORMAT_R8_UNORM;
    case Texture::R16: return VK_FORMAT_R16_UNORM;
    case Texture::R16F: return VK_FORMAT_R16_SFLOAT;
    case Texture::R32F: return VK_FORMAT_R32_SFLOAT;
    case Texture::RGBA16F: return VK_FORMAT_R16G16B16A16_SFLOAT;
    case Texture::RGBA32F: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case Texture::D16: return VK_FORMAT_D16_UNORM;
    case Texture::D24:
    case Texture::D24S8: {
        const VkFormat want = f == Texture::D24 ? VK_FORMAT_X8_D24_UNORM_PACK32 : VK_FORMAT_D24_UNORM_S8_UINT;
        VkFormatProperties p{};
        vkGetPhysicalDeviceFormatProperties(dev.phys, want, &p);
        if (p.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
            return want;
        return f == Texture::D24 ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_D32_SFLOAT_S8_UINT;   // many AMD GPUs lack D24
    }
    case Texture::D32F: return VK_FORMAT_D32_SFLOAT;
    case Texture::RGBA32UI: return VK_FORMAT_R32G32B32A32_UINT;
    case Texture::R8UI: return VK_FORMAT_R8_UINT;
    case Texture::R16UI: return VK_FORMAT_R16_UINT;
    case Texture::R32UI: return VK_FORMAT_R32_UINT;
    default: return VK_FORMAT_UNDEFINED;
    }
}

VkImageAspectFlags aspectOf(Texture::Format f)
{
    switch (f) {
    case Texture::D16:
    case Texture::D24:
    case Texture::D32F: return VK_IMAGE_ASPECT_DEPTH_BIT;
    case Texture::D24S8: return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    default: return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}

VkSampleCountFlagBits toSampleCount(int n)
{
    switch (n) {
    case 2: return VK_SAMPLE_COUNT_2_BIT;
    case 4: return VK_SAMPLE_COUNT_4_BIT;
    case 8: return VK_SAMPLE_COUNT_8_BIT;
    case 16: return VK_SAMPLE_COUNT_16_BIT;
    case 32: return VK_SAMPLE_COUNT_32_BIT;
    case 64: return VK_SAMPLE_COUNT_64_BIT;
    default: return VK_SAMPLE_COUNT_1_BIT;
    }
}

VkShaderStageFlags toStageFlags(Flags f)
{
    VkShaderStageFlags s = 0;
    if (f & ShaderResourceBinding::VertexStage)
        s |= VK_SHADER_STAGE_VERTEX_BIT;
    if (f & ShaderResourceBinding::FragmentStage)
        s |= VK_SHADER_STAGE_FRAGMENT_BIT;
    if (f & ShaderResourceBinding::ComputeStage)
        s |= VK_SHADER_STAGE_COMPUTE_BIT;
    return s;
}

int Texture::bytesPerPixel(Format f) noexcept
{
    switch (f) {
    case R8:
    case R8UI: return 1;
    case R16:
    case R16F:
    case R16UI:
    case D16: return 2;
    case RGBA8:
    case BGRA8:
    case R32F:
    case R32UI:
    case D24:
    case D24S8:
    case D32F: return 4;
    case RGBA16F: return 8;
    case RGBA32F:
    case RGBA32UI: return 16;
    default: return 0;
    }
}

// ----------------------------------------------------------- Device::Impl ----

std::uint32_t Device::Impl::findMemoryType(std::uint32_t typeBits, VkMemoryPropertyFlags required,
                                           VkMemoryPropertyFlags preferred) const
{
    for (std::uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        const auto flags = memProps.memoryTypes[i].propertyFlags;
        if ((typeBits & (1u << i)) && (flags & (required | preferred)) == (required | preferred))
            return i;
    }
    for (std::uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        const auto flags = memProps.memoryTypes[i].propertyFlags;
        if ((typeBits & (1u << i)) && (flags & required) == required)
            return i;
    }
    return kInvalidIndex;
}

bool Device::Impl::allocateMemory(const VkMemoryRequirements& reqs, VkMemoryPropertyFlags required,
                                  VkMemoryPropertyFlags preferred, MemoryBlock& out)
{
    const std::uint32_t type = findMemoryType(reqs.memoryTypeBits, required, preferred);
    if (type == kInvalidIndex)
        return false;
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = reqs.size;
    ai.memoryTypeIndex = type;
    if (vkAllocateMemory(device, &ai, nullptr, &out.memory) != VK_SUCCESS)
        return false;
    out.size = reqs.size;
    out.mapped = nullptr;
    if (memProps.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
        if (vkMapMemory(device, out.memory, 0, VK_WHOLE_SIZE, 0, &out.mapped) != VK_SUCCESS) {
            vkFreeMemory(device, out.memory, nullptr);
            out = {};
            return false;
        }
    }
    return true;
}

void Device::Impl::freeMemoryNow(MemoryBlock& m)
{
    if (m.memory)
        vkFreeMemory(device, m.memory, nullptr);
    m = {};
}

bool Device::Impl::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible, BufferAlloc& out)
{
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = std::max<VkDeviceSize>(size, 4);
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(device, &bi, nullptr, &out.buffer) != VK_SUCCESS)
        return false;
    VkMemoryRequirements reqs{};
    vkGetBufferMemoryRequirements(device, out.buffer, &reqs);
    const bool ok = hostVisible
        ? allocateMemory(reqs, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0, out.mem)
        : allocateMemory(reqs, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, out.mem);
    if (!ok || vkBindBufferMemory(device, out.buffer, out.mem.memory, 0) != VK_SUCCESS) {
        destroyBufferNow(out);
        return false;
    }
    return true;
}

void Device::Impl::destroyBufferNow(BufferAlloc& b)
{
    if (b.buffer)
        vkDestroyBuffer(device, b.buffer, nullptr);
    freeMemoryNow(b.mem);
    b = {};
}

void Device::Impl::retire(std::function<void()> fn)
{
    if (!fn)
        return;
    {
        std::lock_guard lock(retireMutex);
        if (!slots.empty()) {
            slots[currentSlot].retired.push_back(std::move(fn));
            return;
        }
    }
    // No frame slots (before initialisation or after teardown): nothing can be in flight, free at once.
    if (device)
        fn();
}

bool Device::Impl::acquireStaging(VkDeviceSize size, StagingBuffer& out)
{
    constexpr VkDeviceSize kMinStaging = 256 * 1024;
    VkDeviceSize capacity = std::max(size, kMinStaging);
    if (capacity <= kMaxPooledStaging) {
        VkDeviceSize pow2 = kMinStaging;
        while (pow2 < capacity)
            pow2 <<= 1;
        capacity = pow2;
        std::lock_guard lock(stagingMutex);
        std::size_t best = stagingPool.size();
        for (std::size_t i = 0; i < stagingPool.size(); ++i)
            if (stagingPool[i].capacity >= size && stagingPool[i].capacity <= capacity * 2 &&
                (best == stagingPool.size() || stagingPool[i].capacity < stagingPool[best].capacity))
                best = i;
        if (best != stagingPool.size()) {
            out = stagingPool[best];
            stagingPooledBytes -= out.capacity;
            stagingPool.erase(stagingPool.begin() + static_cast<std::ptrdiff_t>(best));
            ++stagingReused;
            return true;
        }
    }
    out = {};
    if (!createBuffer(capacity, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true, out.alloc))
        return false;
    out.capacity = capacity;
    std::lock_guard lock(stagingMutex);
    ++stagingCreated;
    return true;
}

void Device::Impl::retireStaging(StagingBuffer b)
{
    retire([this, b]() mutable {
        {
            std::lock_guard lock(stagingMutex);
            if (stagingPoolOpen && b.capacity <= kMaxPooledStaging && stagingPooledBytes + b.capacity <= kStagingPoolLimit) {
                stagingPooledBytes += b.capacity;
                stagingPool.push_back(b);
                return;
            }
        }
        destroyBufferNow(b.alloc);
    });
}

void Device::Impl::clearStagingPool()
{
    std::vector<StagingBuffer> pool;
    {
        std::lock_guard lock(stagingMutex);
        stagingPoolOpen = false;
        pool.swap(stagingPool);
        stagingPooledBytes = 0;
    }
    for (auto& b : pool)
        destroyBufferNow(b.alloc);
}

void Device::Impl::retireBuffer(BufferAlloc b)
{
    if (!b.buffer && !b.mem.memory)
        return;
    retire([this, b]() mutable { destroyBufferNow(b); });
}

VkDescriptorSetLayout Device::Impl::getSetLayout(const std::vector<ShaderResourceBinding>& bindings, std::string* sigOut)
{
    std::vector<VkDescriptorSetLayoutBinding> vk;
    std::string sig;
    for (const auto& b : bindings) {
        VkDescriptorSetLayoutBinding lb{};
        lb.binding = static_cast<std::uint32_t>(b.data.binding);
        lb.descriptorCount = 1;
        lb.stageFlags = toStageFlags(b.data.stages);
        switch (b.data.type) {
        case ShaderResourceBinding::UniformBuffer: lb.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC; break;
        case ShaderResourceBinding::SampledTexture: lb.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; break;
        case ShaderResourceBinding::BufferLoad:
        case ShaderResourceBinding::BufferLoadStore: lb.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; break;
        }
        vk.push_back(lb);
    }
    std::sort(vk.begin(), vk.end(), [](const auto& a, const auto& b) { return a.binding < b.binding; });
    for (const auto& lb : vk)
        sig += std::to_string(lb.binding) + ":" + std::to_string(lb.descriptorType) + ":" + std::to_string(lb.stageFlags) + ";";
    if (sigOut)
        *sigOut = sig;
    if (auto it = setLayouts.find(sig); it != setLayouts.end())
        return it->second;
    VkDescriptorSetLayoutCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    ci.bindingCount = static_cast<std::uint32_t>(vk.size());
    ci.pBindings = vk.data();
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    if (vkCreateDescriptorSetLayout(device, &ci, nullptr, &layout) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    setLayouts.emplace(sig, layout);
    return layout;
}

VkPipelineLayout Device::Impl::getPipelineLayout(VkDescriptorSetLayout setLayout)
{
    if (auto it = pipelineLayouts.find(setLayout); it != pipelineLayouts.end())
        return it->second;
    VkPipelineLayoutCreateInfo ci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    ci.setLayoutCount = 1;
    ci.pSetLayouts = &setLayout;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    if (vkCreatePipelineLayout(device, &ci, nullptr, &layout) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    pipelineLayouts.emplace(setLayout, layout);
    return layout;
}

bool Device::Impl::acquireReadback(VkDeviceSize size, ReadbackPending& out)
{
    // Round up so that the small readbacks of picking share buffers.
    VkDeviceSize capacity = 256;
    while (capacity < size)
        capacity *= 2;
    for (auto it = readbackPool.begin(); it != readbackPool.end(); ++it) {
        if (it->first == capacity) {
            out.buffer = it->second;
            out.capacity = capacity;
            readbackPooledBytes -= capacity;
            readbackPool.erase(it);
            return true;
        }
    }
    if (!createBuffer(capacity, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, out.buffer))
        return false;
    out.capacity = capacity;
    return true;
}

void Device::Impl::releaseReadback(ReadbackPending& p)
{
    if (!p.buffer.buffer)
        return;
    if (readbackPooledBytes + p.capacity <= kReadbackPoolLimit) {
        readbackPool.emplace_back(p.capacity, p.buffer);
        readbackPooledBytes += p.capacity;
        p.buffer = {};
    } else {
        destroyBufferNow(p.buffer);
    }
}

void Device::Impl::clearReadbackPool()
{
    for (auto& [capacity, buffer] : readbackPool)
        destroyBufferNow(buffer);
    readbackPool.clear();
    readbackPooledBytes = 0;
}

void Device::Impl::completeReadbacks(FrameSlot& slot)
{
    // Timers first: a readback callback may look at the time the work took.
    std::vector<TimerPending> timers;
    timers.swap(slot.timers);
    for (auto& t : timers) {
        std::uint64_t ticks[2]{};
        const bool ok = !lost && vkGetQueryPoolResults(device, slot.queries, t.firstQuery, 2, sizeof(ticks), ticks,
                                                       sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS;
        t.result->data.clear();
        if (ok) {
            const double ns = static_cast<double>(ticks[1] - ticks[0]) * static_cast<double>(props.limits.timestampPeriod);
            t.result->data.resize(sizeof(double));
            std::memcpy(t.result->data.data(), &ns, sizeof(double));
        }
        if (t.result->completed) {
            auto done = std::move(t.result->completed);
            done();
        }
    }
    slot.queriesUsed = 0;

    // Move out first: callbacks may enqueue further work.
    std::vector<ReadbackPending> pending;
    pending.swap(slot.readbacks);
    for (auto& rb : pending) {
        if (rb.result) {
            rb.result->format = rb.format;
            rb.result->pixelSize = rb.pixelSize;
            rb.result->data.resize(lost ? 0 : rb.byteSize);
            if (rb.buffer.mem.mapped && !lost)
                std::memcpy(rb.result->data.data(), static_cast<const char*>(rb.buffer.mem.mapped) + rb.srcOffset, rb.byteSize);
        }
        releaseReadback(rb);
        if (rb.result && rb.result->completed) {
            // Callbacks commonly delete their ReadbackResult (and so themselves): run a moved-out copy.
            auto done = std::move(rb.result->completed);
            done();
        }
    }
}

void Device::Impl::recycleSlot(FrameSlot& slot)
{
    completeReadbacks(slot);
    std::vector<std::function<void()>> retiredNow;
    {
        std::lock_guard lock(retireMutex);
        retiredNow.swap(slot.retired);
    }
    // Run unlocked: a destroy callback may retire further objects (they land in the current slot).
    for (auto& fn : retiredNow)
        fn();
}

bool Device::Impl::waitSlot(FrameSlot& slot)
{
    if (!slot.submitted)
        return true;
    const VkResult r = vkWaitForFences(device, 1, &slot.fence, VK_TRUE, UINT64_MAX);
    slot.submitted = false;
    lost = lost || r == VK_ERROR_DEVICE_LOST;
    return r == VK_SUCCESS;
}

void Device::Impl::beginFrameCommon(FrameKind kind)
{
    const std::uint32_t idx = static_cast<std::uint32_t>(frameCounter % slots.size());
    FrameSlot& s = slots[idx];
    waitSlot(s);
    currentSlot = idx;
    recycleSlot(s);
    ++frameCounter;
    ++recordingSerial;
    hostedOpen = false;   // a hosted frame begun later opens its own host frame
    inFrame = true;
    frameKind = kind;
}

void Device::Impl::releaseAllRetired()
{
    for (auto& s : slots)
        recycleSlot(s);
}

void Device::Impl::destroyAll()
{
    if (!device)
        return;
    vkDeviceWaitIdle(device);
    // Orphan live resources: their GPU objects are released now, later deletes are no-ops.
    std::vector<Resource*> live;
    {
        std::lock_guard lock(resourcesMutex);
        live.assign(resources.begin(), resources.end());
    }
    if (!live.empty() && messageCallback) {
        // Owners are expected to release their resources before the device; report what was left behind.
        std::string names;
        for (std::size_t i = 0; i < live.size() && i < 8; ++i)
            names += (i ? ", " : "") + (live[i]->name().empty() ? std::string("<unnamed>") : live[i]->name());
        messageCallback(3, std::to_string(live.size()) + " GPU resource(s) outlived their device and were released by it: "
                               + names + (live.size() > 8 ? ", ..." : ""));
    }
    for (Resource* r : live)
        r->destroy();
    {
        std::lock_guard lock(resourcesMutex);
        for (Resource* r : live)
            r->m_device = nullptr;
        resources.clear();
        dependents.clear();
    }
    batchPool.clear();
    freeBatches.clear();
    cb.reset();
    releaseAllRetired();
    clearStagingPool();   // after the retired lists: they hand their staging buffers back to the pool
    clearReadbackPool();
    for (auto& s : slots) {
        if (s.queries)
            vkDestroyQueryPool(device, s.queries, nullptr);
        if (s.pool)
            vkDestroyCommandPool(device, s.pool, nullptr);
        if (s.fence)
            vkDestroyFence(device, s.fence, nullptr);
    }
    slots.clear();
    for (auto& [sig, l] : setLayouts)
        vkDestroyDescriptorSetLayout(device, l, nullptr);
    setLayouts.clear();
    for (auto& [sl, pl] : pipelineLayouts)
        vkDestroyPipelineLayout(device, pl, nullptr);
    pipelineLayouts.clear();
    if (pipelineCache) {
        savePipelineCache();
        vkDestroyPipelineCache(device, pipelineCache, nullptr);
    }
    pipelineCache = VK_NULL_HANDLE;
    if (ownsDevice) {
        vkDestroyDevice(device, nullptr);
        if (messenger) {
            auto destroy = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroy)
                destroy(instance, messenger, nullptr);
        }
        vkDestroyInstance(instance, nullptr);
    }
    device = VK_NULL_HANDLE;
}

Device::Impl& implOf(Device& d) { return *d.impl(); }

// --------------------------------------------------------------- Resource ----

Resource::Resource(Device* device) : m_device(device)
{
    if (m_device) {
        auto* impl = m_device->impl();
        std::lock_guard lock(impl->resourcesMutex);
        impl->resources.insert(this);
    }
}

Resource::~Resource()
{
    if (m_device) {
        auto* impl = m_device->impl();
        // Whoever still points at this resource (descriptor sets, pipelines, the command being recorded) lets go.
        impl->notifyReleased(this, true);
        std::lock_guard lock(impl->resourcesMutex);
        impl->resources.erase(this);
    }
}

void Device::Impl::addDependency(const Resource* key, Resource* dependent)
{
    std::lock_guard lock(resourcesMutex);
    dependents.emplace(key, dependent);
}

void Device::Impl::removeDependency(const Resource* key, Resource* dependent)
{
    std::lock_guard lock(resourcesMutex);
    auto range = dependents.equal_range(key);
    for (auto it = range.first; it != range.second; ++it) {
        if (it->second == dependent) {
            dependents.erase(it);
            return;
        }
    }
}

void Device::Impl::notifyReleased(const Resource* key, bool deleted)
{
    std::vector<Resource*> deps;
    {
        std::lock_guard lock(resourcesMutex);
        if (dependents.empty())
            deps.clear();
        else {
            auto range = dependents.equal_range(key);
            for (auto it = range.first; it != range.second; ++it)
                deps.push_back(it->second);
            if (deleted)
                dependents.erase(range.first, range.second);
        }
    }
    for (Resource* r : deps)
        r->dependencyReleased(key, deleted);
    // Deleting a resource while a frame is being recorded is allowed (the GPU objects are retired); the recording
    // state must not keep pointing at it. Like all recording, this must not race with another thread recording.
    if (deleted && cb && inFrame)
        cb->impl()->forget(key);
}

// ----------------------------------------------------------------- Device ----

Device::Device() : d(std::make_unique<Impl>()) {}

Device::~Device() { d->destroyAll(); }

Device::ResourceStats Device::resourceStats() const
{
    ResourceStats st;
    {
        std::lock_guard lock(d->resourcesMutex);
        st.liveResources = d->resources.size();
    }
    std::lock_guard lock(d->retireMutex);
    for (const auto& s : d->slots) {
        st.pendingRetired += s.retired.size();
        st.pendingReadbacks += s.readbacks.size() + s.timers.size();
    }
    st.readbackPoolBytes = d->readbackPooledBytes;
    return st;
}

bool Device::ownsDevice() const noexcept { return d->ownsDevice; }
bool Device::validationActive() const noexcept { return d->validationActive; }

std::uint64_t Device::frameCount() const noexcept { return d->frameCounter; }

DriverInfo Device::driverInfo() const
{
    DriverInfo i = infoFor(d->phys);
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    VkPhysicalDeviceDriverProperties drv{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    p2.pNext = &drv;
    vkGetPhysicalDeviceProperties2(d->phys, &p2);
    i.driverName = drv.driverName;
    return i;
}

bool Device::isFeatureSupported(Feature f) const
{
    switch (f) {
    case Feature::Compute: return true;
    case Feature::ThreeDimensionalTextures: return true;
    case Feature::NonFillPolygonMode: return d->enabledFeatures.fillModeNonSolid;
    case Feature::Timestamps: return d->props.limits.timestampComputeAndGraphics;
    case Feature::MultiView: return false;
    case Feature::IndependentBlend: return d->enabledFeatures.independentBlend;
    case Feature::FragmentStoresAndAtomics: return d->enabledFeatures.fragmentStoresAndAtomics;
    case Feature::ReadBackNonUniformBuffer: return true;
    }
    return false;
}

int Device::resourceLimit(ResourceLimit l) const
{
    const auto& lim = d->props.limits;
    switch (l) {
    case ResourceLimit::TextureSizeMax: return static_cast<int>(std::min(lim.maxImageDimension2D, 1u << 30));
    case ResourceLimit::MaxColorAttachments: return static_cast<int>(lim.maxColorAttachments);
    case ResourceLimit::FramesInFlight: return static_cast<int>(d->slots.size());
    case ResourceLimit::UniformBufferAlignment: return static_cast<int>(std::max<VkDeviceSize>(lim.minUniformBufferOffsetAlignment, 1));
    case ResourceLimit::StorageBufferAlignment: return static_cast<int>(std::max<VkDeviceSize>(lim.minStorageBufferOffsetAlignment, 1));
    case ResourceLimit::MaxUniformBufferRange: return static_cast<int>(std::min(lim.maxUniformBufferRange, 0x7fffffffu));
    case ResourceLimit::Texture3DSizeMax: return static_cast<int>(std::min(lim.maxImageDimension3D, 1u << 30));
    }
    return 0;
}

bool Device::isTextureFormatSupported(Texture::Format f, Flags textureFlags) const
{
    const VkFormat vk = toVkFormat(f, *d);
    if (vk == VK_FORMAT_UNDEFINED)
        return false;
    VkFormatProperties p{};
    vkGetPhysicalDeviceFormatProperties(d->phys, vk, &p);
    VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
    if (textureFlags & Texture::RenderTarget)
        need |= Texture::isDepthFormat(f) ? VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
    return (p.optimalTilingFeatures & need) == need;
}

std::vector<int> Device::supportedSampleCounts() const
{
    const VkSampleCountFlags flags = d->props.limits.framebufferColorSampleCounts & d->props.limits.framebufferDepthSampleCounts;
    std::vector<int> out;
    for (int n : {1, 2, 4, 8, 16, 32, 64})
        if (flags & static_cast<VkSampleCountFlags>(n))
            out.push_back(n);
    return out;
}

Mat4f Device::clipSpaceCorrMatrix() const noexcept
{
    // GL clip -> Vulkan clip: y' = -y, z' = (z + w) / 2.  Column-major.
    Mat4f m;
    m.m = {1, 0, 0, 0,
           0, -1, 0, 0,
           0, 0, 0.5f, 0,
           0, 0, 0.5f, 1};
    return m;
}

void Device::finish()
{
    if (!d->device)
        return;
    if (d->lockQueue)
        d->lockQueue();
    vkDeviceWaitIdle(d->device);
    if (d->unlockQueue)
        d->unlockQueue();
    for (auto& s : d->slots)
        s.submitted = false;
    d->releaseAllRetired();
}

std::vector<AdapterDescription> Device::enumerateAdapters(const DeviceCreateInfo& info)
{
    std::vector<AdapterDescription> out;
    DeviceCreateInfo plain = info;
    plain.validation = false;
    InstanceHolder inst;
    if (!createInstance(plain, nullptr, inst, nullptr))
        return out;
    std::uint32_t n = 0;
    vkEnumeratePhysicalDevices(inst.instance, &n, nullptr);
    std::vector<VkPhysicalDevice> devs(n);
    vkEnumeratePhysicalDevices(inst.instance, &n, devs.data());
    for (std::uint32_t i = 0; i < n; ++i) {
        AdapterDescription a;
        a.index = static_cast<int>(i);
        a.info = infoFor(devs[i]);
        out.push_back(std::move(a));
    }
    destroyInstance(inst);
    return out;
}

namespace {

/// A saved pipeline cache, or empty when the file is missing or was written for another device or driver. The
/// Vulkan spec gives the cache a header (length, version, vendor, device, pipelineCacheUUID); drivers are
/// supposed to validate it themselves, but not all do, so check it here before handing the data over.
std::vector<std::uint8_t> readPipelineCacheFile(const std::string& path, const VkPhysicalDeviceProperties& props)
{
    if (path.empty())
        return {};
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
    if (!f)
        return {};
    const std::streamoff size = f.tellg();
    constexpr std::streamoff kHeader = 16 + VK_UUID_SIZE;
    if (size < kHeader || size > (std::streamoff{1} << 30))
        return {};
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    f.seekg(0);
    if (!f.read(reinterpret_cast<char*>(data.data()), size))
        return {};
    std::uint32_t header[4];
    std::memcpy(header, data.data(), sizeof header);
    if (header[0] < kHeader || header[0] > data.size() || header[1] != VK_PIPELINE_CACHE_HEADER_VERSION_ONE ||
        header[2] != props.vendorID || header[3] != props.deviceID ||
        std::memcmp(data.data() + 16, props.pipelineCacheUUID, VK_UUID_SIZE) != 0)
        return {};
    return data;
}

bool createSlots(Device::Impl& impl, std::uint32_t count, std::string* error)
{
    impl.slots.resize(count);
    for (auto& s : impl.slots) {
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = impl.queueFamily;
        pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateCommandPool(impl.device, &pi, nullptr, &s.pool) != VK_SUCCESS ||
            vkCreateFence(impl.device, &fi, nullptr, &s.fence) != VK_SUCCESS) {
            if (error)
                *error = "creating frame resources failed";
            return false;
        }
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = s.pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(impl.device, &ai, &s.cmd) != VK_SUCCESS) {
            if (error)
                *error = "allocating a command buffer failed";
            return false;
        }
    }
    const std::vector<std::uint8_t> saved = readPipelineCacheFile(impl.pipelineCachePath, impl.props);
    VkPipelineCacheCreateInfo pc{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
    pc.initialDataSize = saved.size();
    pc.pInitialData = saved.empty() ? nullptr : saved.data();
    if (vkCreatePipelineCache(impl.device, &pc, nullptr, &impl.pipelineCache) != VK_SUCCESS && !saved.empty()) {
        pc.initialDataSize = 0;   // the driver refused the saved data: start empty
        pc.pInitialData = nullptr;
        vkCreatePipelineCache(impl.device, &pc, nullptr, &impl.pipelineCache);
    } else {
        impl.pipelineCacheLoadedBytes = saved.size();
    }
    return true;
}

} // namespace

bool Device::Impl::savePipelineCache()
{
    if (pipelineCachePath.empty() || !pipelineCache)
        return false;
    std::size_t size = 0;
    if (vkGetPipelineCacheData(device, pipelineCache, &size, nullptr) != VK_SUCCESS || size == 0)
        return false;
    std::vector<std::uint8_t> data(size);
    if (vkGetPipelineCacheData(device, pipelineCache, &size, data.data()) != VK_SUCCESS)
        return false;
    data.resize(size);
    // Write beside the target and rename, so a crash or a second process never leaves a half-written cache.
    const std::filesystem::path target = std::filesystem::u8path(pipelineCachePath);
    std::filesystem::path tmp = target;
    tmp += ".tmp";
    std::error_code ec;
    if (target.has_parent_path())
        std::filesystem::create_directories(target.parent_path(), ec);
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size())))
            return false;
    }
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

bool Device::savePipelineCache() { return d->savePipelineCache(); }
std::uint64_t Device::pipelineCacheLoadedBytes() const noexcept { return d->pipelineCacheLoadedBytes; }

std::unique_ptr<Device> Device::create(const DeviceCreateInfo& info, std::string* error)
{
    std::unique_ptr<Device> dev(new Device);
    Impl& d = *dev->d;
    d.pipelineCachePath = info.pipelineCachePath;
    d.messageCallback = info.messageCallback;
    d.debugMarkers = info.debugMarkers;
    d.ownsDevice = true;

    InstanceHolder inst;
    if (!createInstance(info, &d, inst, error))
        return nullptr;
    d.instance = inst.instance;
    d.messenger = inst.messenger;
    d.validationActive = inst.validationActive;

    auto fail = [&](const std::string& msg) -> std::unique_ptr<Device> {
        if (error)
            *error = msg;
        // Impl::destroyAll needs a device; tear the instance down by hand here.
        InstanceHolder h{d.instance, d.messenger, false};
        destroyInstance(h);
        d.instance = VK_NULL_HANDLE;
        d.messenger = VK_NULL_HANDLE;
        return nullptr;
    };

    std::uint32_t n = 0;
    vkEnumeratePhysicalDevices(d.instance, &n, nullptr);
    if (n == 0)
        return fail("no Vulkan adapters found");
    std::vector<VkPhysicalDevice> devs(n);
    vkEnumeratePhysicalDevices(d.instance, &n, devs.data());

    int chosen = 0;
    if (info.adapterIndex >= 0) {
        if (info.adapterIndex >= static_cast<int>(n))
            return fail("adapterIndex " + std::to_string(info.adapterIndex) + " out of range (" + std::to_string(n) + " adapters)");
        chosen = info.adapterIndex;
    } else {
        for (std::uint32_t i = 0; i < n; ++i) {
            VkPhysicalDeviceProperties p{};
            vkGetPhysicalDeviceProperties(devs[i], &p);
            if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
                chosen = static_cast<int>(i);
                break;
            }
        }
    }
    d.phys = devs[static_cast<std::size_t>(chosen)];
    vkGetPhysicalDeviceProperties(d.phys, &d.props);
    vkGetPhysicalDeviceMemoryProperties(d.phys, &d.memProps);

    // Queue family: graphics + compute, and presentable when the caller can tell us.
    std::uint32_t qn = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(d.phys, &qn, nullptr);
    std::vector<VkQueueFamilyProperties> qprops(qn);
    vkGetPhysicalDeviceQueueFamilyProperties(d.phys, &qn, qprops.data());
    std::uint32_t family = kInvalidIndex;
    for (std::uint32_t i = 0; i < qn; ++i) {
        const VkQueueFlags need = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
        if ((qprops[i].queueFlags & need) != need)
            continue;
        if (info.queueFamilyCanPresent && !info.queueFamilyCanPresent(d.instance, d.phys, i))
            continue;
        family = i;
        break;
    }
    if (family == kInvalidIndex)
        return fail("no graphics+compute queue family" + std::string(info.queueFamilyCanPresent ? " that can present" : ""));
    d.queueFamily = family;

    // Features: everything MVX can use, when the device has it.
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(d.phys, &supported);
    VkPhysicalDeviceFeatures enable{};
    enable.fillModeNonSolid = supported.fillModeNonSolid;
    enable.independentBlend = supported.independentBlend;
    enable.fragmentStoresAndAtomics = supported.fragmentStoresAndAtomics;
    enable.vertexPipelineStoresAndAtomics = supported.vertexPipelineStoresAndAtomics;
    enable.samplerAnisotropy = supported.samplerAnisotropy;
    enable.wideLines = supported.wideLines;
    enable.depthBiasClamp = supported.depthBiasClamp;
    enable.shaderClipDistance = supported.shaderClipDistance;
    d.enabledFeatures = enable;

    // Device extensions: caller's + swapchain when available.
    std::uint32_t en = 0;
    vkEnumerateDeviceExtensionProperties(d.phys, nullptr, &en, nullptr);
    std::vector<VkExtensionProperties> avail(en);
    vkEnumerateDeviceExtensionProperties(d.phys, nullptr, &en, avail.data());
    auto available = [&](const char* name) {
        return std::any_of(avail.begin(), avail.end(), [&](const auto& e) { return std::strcmp(e.extensionName, name) == 0; });
    };
    std::vector<std::string> extNames = info.deviceExtensions;
    // VK_KHR_swapchain requires VK_KHR_surface on the instance: only offer it when the caller enabled that.
    const bool surfaceEnabled = std::find(info.instanceExtensions.begin(), info.instanceExtensions.end(),
                                          std::string(VK_KHR_SURFACE_EXTENSION_NAME)) != info.instanceExtensions.end();
    if (surfaceEnabled && available(VK_KHR_SWAPCHAIN_EXTENSION_NAME) &&
        std::find(extNames.begin(), extNames.end(), VK_KHR_SWAPCHAIN_EXTENSION_NAME) == extNames.end())
        extNames.emplace_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
    std::vector<const char*> exts;
    for (const auto& e : extNames) {
        if (!available(e.c_str()))
            return fail("required device extension " + e + " is not available");
        exts.push_back(e.c_str());
    }

    const float prio = 1.0f;
    VkDeviceQueueCreateInfo qi{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qi.queueFamilyIndex = family;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &qi;
    ci.pEnabledFeatures = &enable;
    ci.enabledExtensionCount = static_cast<std::uint32_t>(exts.size());
    ci.ppEnabledExtensionNames = exts.data();
    if (const VkResult r = vkCreateDevice(d.phys, &ci, nullptr, &d.device); r != VK_SUCCESS)
        return fail("vkCreateDevice failed (" + std::to_string(r) + ")");
    vkGetDeviceQueue(d.device, family, 0, &d.queue);

    std::string slotError;
    if (!createSlots(d, kOwnedSlots, &slotError)) {
        d.destroyAll();
        if (error)
            *error = slotError;
        return nullptr;
    }
    return dev;
}

std::unique_ptr<Device> Device::adopt(const NativeDeviceHandles& h, std::string* error)
{
    if (!h.instance || !h.physicalDevice || !h.device) {
        if (error)
            *error = "adopt(): instance, physicalDevice and device are required";
        return nullptr;
    }
    std::unique_ptr<Device> dev(new Device);
    Impl& d = *dev->d;
    d.ownsDevice = false;
    d.instance = static_cast<VkInstance>(h.instance);
    d.phys = static_cast<VkPhysicalDevice>(h.physicalDevice);
    d.device = static_cast<VkDevice>(h.device);
    d.queueFamily = h.queueFamilyIndex;
    d.queue = static_cast<VkQueue>(h.queue);
    d.lockQueue = h.lockQueue;
    d.unlockQueue = h.unlockQueue;
    vkGetPhysicalDeviceProperties(d.phys, &d.props);
    vkGetPhysicalDeviceMemoryProperties(d.phys, &d.memProps);
    // The host chose the features; find out which ones MVX may rely on. Most hosts enable the ones
    // MVX cares about when the hardware has them, but this cannot be queried back from a VkDevice.
    VkPhysicalDeviceFeatures supported{};
    vkGetPhysicalDeviceFeatures(d.phys, &supported);
    d.enabledFeatures = supported;   // optimistic; the host is responsible for enabling them (see docs)
    if (h.queue == nullptr)
        d.queue = VK_NULL_HANDLE;
    const std::uint32_t count = static_cast<std::uint32_t>(std::clamp(h.hostFramesInFlight + 1, 2, 8));
    std::string slotError;
    if (!createSlots(d, count, &slotError)) {
        d.destroyAll();
        if (error)
            *error = slotError;
        return nullptr;
    }
    return dev;
}

// ------------------------------------------------------------- frames --------

Device::FrameOpResult Device::beginOffscreenFrame(CommandBuffer** out)
{
    if (d->inFrame)
        return FrameOpError;
    if (!d->queue)
        return FrameOpError;
    d->beginFrameCommon(Impl::FrameKind::Offscreen);
    FrameSlot& s = d->slots[d->currentSlot];
    vkResetCommandPool(d->device, s.pool, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(s.cmd, &bi) != VK_SUCCESS) {
        d->inFrame = false;
        return FrameOpError;
    }
    d->activeCmd = s.cmd;
    if (!d->cb)
        d->cb.reset(new CommandBuffer(this));
    d->cb->impl()->dev = d.get();
    d->cb->impl()->cmd = s.cmd;
    *out = d->cb.get();
    return FrameOpSuccess;
}

namespace {

bool submitAndWait(Device::Impl& d, FrameSlot& s, VkCommandBuffer cmd, bool wait,
                   const VkSemaphore* waitSem = nullptr, VkPipelineStageFlags waitStage = 0,
                   const VkSemaphore* signalSem = nullptr)
{
    if (d.lockQueue)
        d.lockQueue();
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    if (waitSem) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = waitSem;
        si.pWaitDstStageMask = &waitStage;
    }
    if (signalSem) {
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = signalSem;
    }
    vkResetFences(d.device, 1, &s.fence);
    const VkResult r = vkQueueSubmit(d.queue, 1, &si, s.fence);
    if (d.unlockQueue)
        d.unlockQueue();
    if (r != VK_SUCCESS)
        return false;
    s.submitted = true;
    if (wait)
        return d.waitSlot(s);
    return true;
}

} // namespace

Device::FrameOpResult Device::endOffscreenFrame()
{
    if (!d->inFrame || d->frameKind != Impl::FrameKind::Offscreen)
        return FrameOpError;
    FrameSlot& s = d->slots[d->currentSlot];
    d->inFrame = false;
    d->frameKind = Impl::FrameKind::None;
    if (vkEndCommandBuffer(s.cmd) != VK_SUCCESS)
        return FrameOpError;
    if (!submitAndWait(*d, s, s.cmd, true))
        return FrameOpDeviceLost;
    d->completeReadbacks(s);
    return FrameOpSuccess;
}

Device::FrameOpResult Device::submitOffscreenFrame()
{
    if (!d->inFrame || d->frameKind != Impl::FrameKind::Offscreen)
        return FrameOpError;
    FrameSlot& s = d->slots[d->currentSlot];
    d->inFrame = false;
    d->frameKind = Impl::FrameKind::None;
    if (vkEndCommandBuffer(s.cmd) != VK_SUCCESS)
        return FrameOpError;
    s.submission = ++d->submissionCounter;
    if (!submitAndWait(*d, s, s.cmd, false)) {
        d->lost = true;
        d->completeReadbacks(s);   // nothing was submitted: fail what was recorded
        return FrameOpDeviceLost;
    }
    return FrameOpSuccess;
}

std::size_t Device::pollReadbacks()
{
    if (d->inFrame)
        return 0;
    std::vector<FrameSlot*> pending;
    for (auto& s : d->slots)
        if (s.submitted && (!s.readbacks.empty() || !s.timers.empty()))
            pending.push_back(&s);
    std::sort(pending.begin(), pending.end(), [](const FrameSlot* a, const FrameSlot* b) { return a->submission < b->submission; });
    std::size_t completed = 0;
    for (FrameSlot* s : pending) {
        const VkResult r = vkGetFenceStatus(d->device, s->fence);
        if (r == VK_NOT_READY)
            break;   // later submissions finish later
        d->lost = d->lost || r == VK_ERROR_DEVICE_LOST;
        completed += s->readbacks.size() + s->timers.size();
        d->completeReadbacks(*s);
    }
    return completed;
}

bool Device::nextFrameReady() const
{
    if (d->slots.empty())
        return false;
    const FrameSlot& s = d->slots[static_cast<std::size_t>(d->frameCounter % d->slots.size())];
    return !s.submitted || vkGetFenceStatus(d->device, s.fence) != VK_NOT_READY;
}

Device::FrameOpResult Device::beginHostedFrame(void* vkCommandBuffer, CommandBuffer** out, const void* viewId)
{
    if (d->inFrame || !vkCommandBuffer)
        return FrameOpError;
    const auto cmd = static_cast<VkCommandBuffer>(vkCommandBuffer);
    const bool join = viewId && d->hostedOpen && d->hostedCmd == cmd &&
                      std::find(d->hostedViews.begin(), d->hostedViews.end(), viewId) == d->hostedViews.end();
    if (join) {
        // Another view recording into the same host frame: same slot, nothing is recycled.
        ++d->recordingSerial;
        d->inFrame = true;
        d->frameKind = Impl::FrameKind::Hosted;
    } else {
        d->beginFrameCommon(Impl::FrameKind::Hosted);
        d->hostedOpen = viewId != nullptr;
        d->hostedCmd = cmd;
        d->hostedViews.clear();
    }
    if (viewId)
        d->hostedViews.push_back(viewId);
    d->activeCmd = static_cast<VkCommandBuffer>(vkCommandBuffer);
    if (!d->cb)
        d->cb.reset(new CommandBuffer(this));
    d->cb->impl()->dev = d.get();
    d->cb->impl()->cmd = d->activeCmd;
    *out = d->cb.get();
    return FrameOpSuccess;
}

Device::RecordingStamp Device::recordingStamp() const noexcept
{
    RecordingStamp s;
    if (!d->inFrame)
        return s;
    s.recording = d->recordingSerial;
    s.epoch = d->frameCounter;
    s.command = d->activeCmd;
    s.synchronous = d->frameKind != Impl::FrameKind::Hosted;
    return s;
}

bool Device::isAvailable(const RecordingStamp& stamp) const noexcept
{
    if (stamp.recording == 0)
        return true;
    if (d->inFrame && stamp.recording == d->recordingSerial)
        return true;   // same recording: the upload is recorded before the use
    if (stamp.synchronous)
        return true;   // the offscreen frame completed, the swap-chain frame was submitted before any later one
    if (d->inFrame && d->frameKind == Impl::FrameKind::Hosted)
        return true;   // hosts submit their command buffers in recording order
    return d->frameCounter - stamp.epoch >= d->slots.size();   // the hosted frame is known to have finished
}

Device::FrameOpResult Device::endHostedFrame()
{
    if (!d->inFrame || d->frameKind != Impl::FrameKind::Hosted)
        return FrameOpError;
    d->inFrame = false;
    d->frameKind = Impl::FrameKind::None;
    d->activeCmd = VK_NULL_HANDLE;
    return FrameOpSuccess;
}

// Swap chain frames live in VkSwapChain.cpp (they need the swap chain Impl).

// ------------------------------------------------------------ factories ------

Buffer* Device::newBuffer(Buffer::Type type, Buffer::UsageFlags usage, std::uint32_t size)
{
    return new Buffer(this, type, usage, size);
}

Texture* Device::newTexture(Texture::Format format, Size size, int sampleCount, Flags flags)
{
    return new Texture(this, format, size, 1, sampleCount, flags);
}

Texture* Device::newTexture(Texture::Format format, int width, int height, int depth, int sampleCount, Flags flags)
{
    return new Texture(this, format, Size(width, height), depth, sampleCount, flags);
}

Sampler* Device::newSampler(Sampler::Filter mag, Sampler::Filter min, Sampler::Filter mip, Sampler::AddressMode u,
                            Sampler::AddressMode v, Sampler::AddressMode w)
{
    return new Sampler(this, mag, min, mip, u, v, w);
}

ShaderResourceBindings* Device::newShaderResourceBindings() { return new ShaderResourceBindings(this); }
GraphicsPipeline* Device::newGraphicsPipeline() { return new GraphicsPipeline(this); }
ComputePipeline* Device::newComputePipeline() { return new ComputePipeline(this); }

TextureRenderTarget* Device::newTextureRenderTarget(const TextureRenderTargetDescription& desc,
                                                    TextureRenderTarget::TargetFlags flags)
{
    return new TextureRenderTarget(this, desc, flags);
}

SwapChain* Device::newSwapChain() { return new SwapChain(this); }

ResourceUpdateBatch* Device::nextResourceUpdateBatch()
{
    if (!d->freeBatches.empty()) {
        ResourceUpdateBatch* b = d->freeBatches.back();
        d->freeBatches.pop_back();
        b->impl()->inUse = true;
        return b;
    }
    d->batchPool.emplace_back(new ResourceUpdateBatch(this));
    ResourceUpdateBatch* b = d->batchPool.back().get();
    b->impl()->inUse = true;
    return b;
}

// ---------------------------------------------------------------- native -----

NativeDeviceInfo nativeDevice(Device& dev)
{
    const auto& d = *dev.impl();
    NativeDeviceInfo n;
    n.instance = d.instance;
    n.physicalDevice = d.phys;
    n.device = d.device;
    n.queue = d.queue;
    n.queueFamilyIndex = d.queueFamily;
    return n;
}

} // namespace mvx::rhi
