// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

#if defined(__GNUC__) || defined(__clang__)
// Vulkan create-info structs are initialised with just their sType throughout the backend.
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif

// Internal declarations shared by the Vulkan backend files. Not installed.

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

#include <mvx/graphics/rhi/Rhi.hpp>

namespace mvx::rhi {

constexpr std::uint32_t kInvalidIndex = ~0u;

// ----------------------------------------------------------------- memory ----

struct MemoryBlock {
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;
};

struct BufferAlloc {
    VkBuffer buffer = VK_NULL_HANDLE;
    MemoryBlock mem;
};

struct ReadbackPending {
    BufferAlloc buffer;
    std::uint32_t byteSize = 0;
    std::uint32_t srcOffset = 0;      ///< offset inside `buffer` where the data starts
    Texture::Format format = Texture::UnknownFormat;
    Size pixelSize;
    ReadbackResult* result = nullptr;
    VkDeviceSize capacity = 0;        ///< size of `buffer`, for the readback pool
};

struct TimerPending {
    std::uint32_t firstQuery = 0;
    ReadbackResult* result = nullptr;
};

struct FrameSlot {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    bool submitted = false;                              ///< fence is (or was) in flight
    std::vector<std::function<void()>> retired;          ///< destroy callbacks, run once the slot is known idle
    std::vector<ReadbackPending> readbacks;
    VkQueryPool queries = VK_NULL_HANDLE;                ///< timestamp queries, created on first use
    std::uint32_t queriesUsed = 0;
    std::vector<TimerPending> timers;
    std::uint64_t submission = 0;                        ///< order of submitOffscreenFrame() submissions
};

// ----------------------------------------------------------------- Impl types --

struct Buffer::Impl {
    BufferAlloc alloc;
    std::uint32_t slotStride = 0;    ///< bytes between per-slot copies (Dynamic buffers)
    std::uint32_t slots = 1;
};

struct Texture::Impl {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;          ///< sampling view (depth aspect only for depth formats)
    VkImageView attachView = VK_NULL_HANDLE;    ///< full-aspect view for attachments
    MemoryBlock mem;
    VkFormat vkFormat = VK_FORMAT_UNDEFINED;
    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
    bool external = false;
    std::uint32_t layers = 1;
};

struct Sampler::Impl {
    VkSampler sampler = VK_NULL_HANDLE;
};

struct ShaderResourceBindings::Impl {
    bool invalidated = false;                           ///< a referenced resource was deleted/recreated since create()
    std::vector<const Resource*> deps;                  ///< buffers/textures/samplers registered with the device
    VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;   // owned by the device cache
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;   // owned by the device cache
    VkDescriptorPool pool = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    struct DynamicUniform {
        int binding;
        Buffer* buffer;
        bool userOffset;
    };
    std::vector<DynamicUniform> dynamics;               ///< sorted by binding
    std::vector<Texture*> textures;                     ///< sampled in graphics passes
};

struct RenderPassDescriptor::Impl {
    VkRenderPass renderPass = VK_NULL_HANDLE;
    std::vector<VkFormat> colorFormats;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    std::uint32_t resolveCount = 0;
    std::uint32_t attachmentCount = 0;
};

struct TextureRenderTarget::Impl {
    std::vector<const Resource*> deps;      ///< attachment textures and render pass registered with the device
    VkFramebuffer framebuffer = VK_NULL_HANDLE;
    std::uint32_t attachmentCount = 0;
    std::uint32_t colorCount = 0;
    bool hasDepth = false;
    std::vector<Texture*> colorTextures;    ///< multisampled/real colour attachments
    std::vector<Texture*> resolveTextures;
    Texture* depthTexture = nullptr;
};

struct GraphicsPipeline::Impl {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    ShaderResourceBindings* srb = nullptr;
};

struct ComputePipeline::Impl {
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    ShaderResourceBindings* srb = nullptr;
};

// Recorded work inside a render pass; replayed at endPass().
struct CmdBindPipeline { VkPipeline pipeline; VkPipelineLayout layout; };
struct CmdBindSet { VkPipelineLayout layout; VkDescriptorSet set; std::vector<std::uint32_t> offsets; };
struct CmdBindVertex { std::uint32_t first; std::vector<VkBuffer> buffers; std::vector<VkDeviceSize> offsets; };
struct CmdBindIndex { VkBuffer buffer; VkDeviceSize offset; VkIndexType type; };
struct CmdViewport { VkViewport vp; };
struct CmdScissor { VkRect2D rect; };
struct CmdDraw { std::uint32_t vertexCount, instanceCount, firstVertex, firstInstance; };
struct CmdDrawIndexed { std::uint32_t indexCount, instanceCount, firstIndex; std::int32_t vertexOffset; std::uint32_t firstInstance; };
using PassCommand = std::variant<CmdBindPipeline, CmdBindSet, CmdBindVertex, CmdBindIndex, CmdViewport, CmdScissor, CmdDraw,
                                 CmdDrawIndexed>;

struct SwapChain::Impl {
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent2D extent{0, 0};
    std::vector<VkImage> images;
    std::vector<VkImageLayout> layouts;
    std::vector<VkSemaphore> renderDone;          ///< per image
    std::vector<VkSemaphore> acquire;             ///< per frame slot
    std::uint32_t imageIndex = 0;
    std::uint32_t acquireIndex = 0;
    bool acquired = false;
    bool outOfDate = false;
};

struct CommandBuffer::Impl {
    Device::Impl* dev = nullptr;
    VkCommandBuffer cmd = VK_NULL_HANDLE;

    // graphics pass (recorded, replayed at endPass)
    bool inPass = false;
    TextureRenderTarget* rt = nullptr;
    Color clearColor;
    DepthStencilClearValue clearDepthStencil;
    std::vector<PassCommand> commands;
    std::vector<Texture*> sampled;
    /// Forgets recording state that points at a resource that is being deleted.
    void forget(const Resource* r)
    {
        if (static_cast<const Resource*>(rt) == r) rt = nullptr;   // the pass is then skipped at endPass()
        if (static_cast<const Resource*>(curPipeline) == r) curPipeline = nullptr;
        if (static_cast<const Resource*>(curSrb) == r) curSrb = nullptr;
        if (static_cast<const Resource*>(curCompute) == r) curCompute = nullptr;
        sampled.erase(std::remove_if(sampled.begin(), sampled.end(),
                                     [r](const Texture* t) { return static_cast<const Resource*>(t) == r; }),
                      sampled.end());
    }
    GraphicsPipeline* curPipeline = nullptr;
    ShaderResourceBindings* curSrb = nullptr;

    std::uint32_t timerQuery = 0;   ///< first query of the open timer

    // compute pass (recorded immediately)
    bool inCompute = false;
    ComputePipeline* curCompute = nullptr;
};

struct ResourceUpdateBatch::Impl {
    struct BufferUpload {
        Buffer* buffer;
        std::uint32_t offset;
        std::vector<std::uint8_t> data;
        bool dynamic;
    };
    struct TextureUpload {
        Texture* texture;
        TextureUploadDescription desc;
    };
    struct TextureRead {
        ReadbackDescription desc;
        ReadbackResult* result;
    };
    struct BufferRead {
        Buffer* buffer;
        std::uint32_t offset, size;
        ReadbackResult* result;
    };
    std::vector<BufferUpload> bufferUploads;
    std::vector<TextureUpload> textureUploads;
    std::vector<TextureRead> textureReads;
    std::vector<BufferRead> bufferReads;
    bool inUse = false;
    void clear()
    {
        bufferUploads.clear();
        textureUploads.clear();
        textureReads.clear();
        bufferReads.clear();
    }
};

} // namespace mvx::rhi

namespace mvx::rhi {

struct Device::Impl {
    // vulkan objects
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    std::uint32_t queueFamily = 0;
    bool ownsDevice = false;
    VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
    SwapChain* activeSwap = nullptr;
    bool debugMarkers = false;
    bool validationActive = false;
    bool lost = false;   ///< VK_ERROR_DEVICE_LOST was seen: readbacks complete empty
    std::function<void(int, const std::string&)> messageCallback;
    std::function<void()> lockQueue, unlockQueue;

    // properties
    VkPhysicalDeviceProperties props{};
    VkPhysicalDeviceFeatures enabledFeatures{};
    VkPhysicalDeviceMemoryProperties memProps{};

    // frames
    std::vector<FrameSlot> slots;
    std::uint64_t frameCounter = 0;      ///< frame slots advanced (host frames, offscreen frames, swap-chain frames)
    std::uint64_t recordingSerial = 0;   ///< every begin*Frame call, including views joining a hosted frame
    // open hosted frame (views of one host frame share its slot): command buffer and who has begun in it
    bool hostedOpen = false;
    VkCommandBuffer hostedCmd = VK_NULL_HANDLE;
    std::vector<const void*> hostedViews;
    std::uint32_t currentSlot = 0;
    bool inFrame = false;
    enum class FrameKind { None, Offscreen, Hosted, Swap } frameKind = FrameKind::None;
    std::unique_ptr<CommandBuffer> cb;   ///< wraps the active command buffer
    VkCommandBuffer activeCmd = VK_NULL_HANDLE;

    // caches
    std::map<std::string, VkDescriptorSetLayout> setLayouts;
    std::map<VkDescriptorSetLayout, VkPipelineLayout> pipelineLayouts;
    VkPipelineCache pipelineCache = VK_NULL_HANDLE;
    std::string pipelineCachePath;               ///< empty: not persisted

    /// Host-visible staging buffers kept for reuse. An upload batch takes one (acquireStaging), the frame slot
    /// that used it hands it back once the GPU is done with it (retireStaging). Small and medium buffers are
    /// rounded up to a power of two so they fit later batches; the pool is capped and anything bigger than
    /// kMaxPooledStaging (a whole volume) is destroyed after use instead.
    struct StagingBuffer {
        BufferAlloc alloc;
        VkDeviceSize capacity = 0;
    };
    static constexpr VkDeviceSize kMaxPooledStaging = 64ull << 20;
    static constexpr VkDeviceSize kStagingPoolLimit = 128ull << 20;
    std::mutex stagingMutex;
    std::vector<StagingBuffer> stagingPool;
    VkDeviceSize stagingPooledBytes = 0;
    bool stagingPoolOpen = true;                 ///< false once the device is being torn down
    std::uint64_t stagingCreated = 0, stagingReused = 0;
    bool acquireStaging(VkDeviceSize size, StagingBuffer& out);
    void retireStaging(StagingBuffer b);
    void clearStagingPool();
    std::uint64_t pipelineCacheLoadedBytes = 0;
    bool savePipelineCache();

    // readback buffers kept for reuse (render thread only)
    static constexpr std::uint32_t kTimerQueries = 128;   ///< per frame slot, two per timer
    static constexpr VkDeviceSize kReadbackPoolLimit = 32ull << 20;
    std::vector<std::pair<VkDeviceSize, BufferAlloc>> readbackPool;
    VkDeviceSize readbackPooledBytes = 0;
    std::uint64_t submissionCounter = 0;
    bool acquireReadback(VkDeviceSize size, ReadbackPending& out);
    void releaseReadback(ReadbackPending& p);
    void clearReadbackPool();

    // live resources (for orphaning on device destruction)
    std::unordered_set<Resource*> resources;
    mutable std::mutex resourcesMutex;   ///< guards `resources` (resources may be created/deleted on any thread)
    /// resource -> objects holding raw pointers to it (SRB -> buffers/textures/samplers, pipeline -> SRB)
    std::unordered_multimap<const Resource*, Resource*> dependents;
    mutable std::mutex retireMutex;      ///< guards every FrameSlot::retired list
    std::vector<std::unique_ptr<ResourceUpdateBatch>> batchPool;
    std::vector<ResourceUpdateBatch*> freeBatches;

    // ---- helpers
    [[nodiscard]] std::uint32_t findMemoryType(std::uint32_t typeBits, VkMemoryPropertyFlags required,
                                               VkMemoryPropertyFlags preferred = 0) const;
    bool createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, bool hostVisible, BufferAlloc& out);
    void destroyBufferNow(BufferAlloc& b);
    bool allocateMemory(const VkMemoryRequirements& reqs, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred,
                        MemoryBlock& out);
    void freeMemoryNow(MemoryBlock& m);
    /// Run `fn` once the frames that may use the resource have completed.
    void retire(std::function<void()> fn);
    void retireBuffer(BufferAlloc b);
    VkDescriptorSetLayout getSetLayout(const std::vector<ShaderResourceBinding>& bindings, std::string* sig = nullptr);
    VkPipelineLayout getPipelineLayout(VkDescriptorSetLayout setLayout);

    void recycleSlot(FrameSlot& slot);
    void completeReadbacks(FrameSlot& slot);
    bool waitSlot(FrameSlot& slot);
    void beginFrameCommon(FrameKind kind);
    void releaseAllRetired();
    void destroyAll();

    /// `dependent` keeps a raw pointer to `key`; it is told through Resource::dependencyReleased() when `key`
    /// is recreated or deleted. Guarded by resourcesMutex.
    void addDependency(const Resource* key, Resource* dependent);
    void removeDependency(const Resource* key, Resource* dependent);
    /// `key` was recreated (deleted == false) or is being deleted (deleted == true).
    void notifyReleased(const Resource* key, bool deleted);
    void warn(const std::string& message) const { if (messageCallback) messageCallback(1, message); }

    [[nodiscard]] std::uint32_t slotCount() const { return static_cast<std::uint32_t>(slots.size()); }
};

// ------------------------------------------------------------ shared helpers --

[[nodiscard]] VkFormat toVkFormat(Texture::Format f, const Device::Impl& dev);
[[nodiscard]] VkImageAspectFlags aspectOf(Texture::Format f);
[[nodiscard]] VkSampleCountFlagBits toSampleCount(int n);
[[nodiscard]] VkShaderStageFlags toStageFlags(Flags f);

/// Image layout tracking + barrier batching (recorded into the active command buffer).
class BarrierBatch {
public:
    void transition(Texture::Impl& tex, VkImageLayout newLayout);
    /// Emits the collected image barriers plus a full memory barrier (conservative but correct).
    void flush(VkCommandBuffer cmd, VkPipelineStageFlags srcStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
               VkPipelineStageFlags dstStage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);

private:
    std::vector<VkImageMemoryBarrier> m_barriers;
};

/// A full memory barrier between all commands.
void memoryBarrier(VkCommandBuffer cmd, VkPipelineStageFlags srcStage, VkAccessFlags srcAccess,
                   VkPipelineStageFlags dstStage, VkAccessFlags dstAccess);

/// Executes a batch of uploads/readbacks into `cmd` (outside a render pass).
void executeBatch(Device::Impl& dev, VkCommandBuffer cmd, ResourceUpdateBatch* batch);

/// Detaches Impl from `Device` for tests of the backend.
[[nodiscard]] Device::Impl& implOf(Device& d);

} // namespace mvx::rhi
