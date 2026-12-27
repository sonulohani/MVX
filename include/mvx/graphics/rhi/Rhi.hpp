// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#pragma once

// MVX's own thin rendering hardware interface (Vulkan only, no Qt).
//
// The API intentionally mirrors the subset of QRhi that MVX used, so renderer
// code reads the same: resources are created through the Device, configured
// with setters, then built with create(). Commands are recorded into a
// CommandBuffer; uploads and readbacks go through a ResourceUpdateBatch.
//
// Vulkan handles never appear in this header (see mvx/graphics/rhi/Native.hpp
// for interop with an application's own Vulkan objects).
//
// Threading: a Device and everything created from it belong to one thread.

#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <mvx/core/Geometry2D.hpp>
#include <mvx/core/Math.hpp>
#include <mvx/graphics/Export.hpp>

namespace mvx::rhi {

class Device;
class Buffer;
class Texture;
class Sampler;
class ShaderResourceBindings;
class GraphicsPipeline;
class ComputePipeline;
class RenderPassDescriptor;
class TextureRenderTarget;
class CommandBuffer;
class ResourceUpdateBatch;
class SwapChain;

using Flags = std::uint32_t;

struct Color {
    float r = 0, g = 0, b = 0, a = 1;
    [[nodiscard]] static constexpr Color fromRgbF(float r, float g, float b, float a = 1.0f) { return {r, g, b, a}; }
    [[nodiscard]] static constexpr Color fromRgb(int r, int g, int b, int a = 255)
    {
        return {static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f,
                static_cast<float>(a) / 255.0f};
    }
};

struct Viewport {
    float x = 0, y = 0, width = 0, height = 0, minDepth = 0.0f, maxDepth = 1.0f;
};

struct Scissor {
    int x = 0, y = 0, width = 0, height = 0;
};

struct DepthStencilClearValue {
    float depth = 1.0f;
    std::uint32_t stencil = 0;
};

// ----------------------------------------------------------------- resources --

/// Base of everything created by a Device. Deleting a resource (or deleteLater())
/// is always safe while the GPU may still use it: the Vulkan objects are retired
/// and destroyed once the frames that could reference them have completed.
/// Resources that outlive their Device are released by the Device's destructor.
class MVX_GRAPHICS_EXPORT Resource {
public:
    virtual ~Resource();
    Resource(const Resource&) = delete;
    Resource& operator=(const Resource&) = delete;

    /// Releases the GPU objects (retired, not freed immediately). create() can be called again.
    virtual void destroy() = 0;
    void deleteLater() { delete this; }
    void setName(std::string name) { m_name = std::move(name); }
    [[nodiscard]] const std::string& name() const noexcept { return m_name; }
    [[nodiscard]] Device* device() const noexcept { return m_device; }

    /// Internal: called by the device when a resource this one registered a dependency on was recreated
    /// (`deleted == false`) or deleted (`deleted == true`). Implementations must drop every pointer to `key`.
    virtual void dependencyReleased(const Resource* key, bool deleted) { (void)key; (void)deleted; }

protected:
    explicit Resource(Device* device);

private:
    friend class Device;
    Device* m_device;
    std::string m_name;
};

class MVX_GRAPHICS_EXPORT Buffer final : public Resource {
public:
    /// Immutable/Static: device-local, filled with uploadStaticBuffer().
    /// Dynamic: host-visible, filled with updateDynamicBuffer(); it keeps one copy per frame slot so
    /// updates never race with frames still in flight.
    enum Type { Immutable, Static, Dynamic };
    enum UsageFlag { VertexBuffer = 1 << 0, IndexBuffer = 1 << 1, UniformBuffer = 1 << 2, StorageBuffer = 1 << 3 };
    using UsageFlags = Flags;

    ~Buffer() override;
    [[nodiscard]] Type type() const noexcept { return m_type; }
    [[nodiscard]] UsageFlags usage() const noexcept { return m_usage; }
    [[nodiscard]] std::uint32_t size() const noexcept { return m_size; }
    void setSize(std::uint32_t size) noexcept { m_size = size; }

    bool create();
    void destroy() override;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }

private:
    friend class Device;
    Buffer(Device* dev, Type type, UsageFlags usage, std::uint32_t size);
    Type m_type;
    UsageFlags m_usage;
    std::uint32_t m_size;
    std::unique_ptr<Impl> d;
};

class MVX_GRAPHICS_EXPORT Texture final : public Resource {
public:
    enum Format {
        UnknownFormat,
        RGBA8,
        BGRA8,
        R8,
        R16,
        R16F,
        R32F,
        RGBA16F,
        RGBA32F,
        D16,
        D24,
        D24S8,
        D32F,
        RGBA32UI,   ///< four unsigned 32-bit integers (identifiers in pick targets; not filterable, no blending)
        R8UI,       ///< unsigned integer texels (label maps): read with a usampler, never filtered
        R16UI,
        R32UI,
    };
    enum Flag {
        RenderTarget = 1 << 0,
        ThreeDimensional = 1 << 1,
        UsedAsTransferSource = 1 << 2,
    };

    /// Externally created image (for example the colour texture of a host framework).
    struct NativeTexture {
        std::uint64_t object = 0;   ///< VkImage
        int layout = 0;             ///< VkImageLayout the image is in
    };

    ~Texture() override;
    [[nodiscard]] Format format() const noexcept { return m_format; }
    [[nodiscard]] Size pixelSize() const noexcept { return m_size; }
    [[nodiscard]] int depth() const noexcept { return m_depth; }
    [[nodiscard]] int sampleCount() const noexcept { return m_samples; }
    [[nodiscard]] Flags flags() const noexcept { return m_flags; }
    void setPixelSize(Size s) noexcept { m_size = s; }
    void setFormat(Format f) noexcept { m_format = f; }

    bool create();
    /// Wraps an image owned by someone else. It is never destroyed here; its views are.
    /// `format`, size and flags must match how it was created.
    bool createFrom(NativeTexture src);
    void destroy() override;
    /// For wrapped images: tell MVX which layout the host left the image in / expects it back in.
    void setNativeLayout(int layout);
    [[nodiscard]] NativeTexture nativeTexture() const;
    /// VkImageView (colour or depth aspect) usable for sampling; 0 before create().
    [[nodiscard]] std::uint64_t nativeImageView() const;

    /// Unique per create()/createFrom() (0 before). Lets caches that key on a texture detect that the
    /// object was recreated or replaced, which a raw pointer cannot (addresses get reused).
    [[nodiscard]] std::uint64_t serial() const noexcept { return m_serial; }

    [[nodiscard]] static bool isDepthFormat(Format f) noexcept { return f >= D16 && f <= D32F; }
    [[nodiscard]] static int bytesPerPixel(Format f) noexcept;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }

private:
    friend class Device;
    Texture(Device* dev, Format format, Size size, int depth, int samples, Flags flags);
    Format m_format;
    Size m_size;
    int m_depth;
    int m_samples;
    Flags m_flags;
    std::uint64_t m_serial = 0;
    std::unique_ptr<Impl> d;
};

class MVX_GRAPHICS_EXPORT Sampler final : public Resource {
public:
    enum Filter { None, Nearest, Linear };
    enum AddressMode { Repeat, ClampToEdge, Mirror };

    ~Sampler() override;
    bool create();
    void destroy() override;
    [[nodiscard]] std::uint64_t nativeHandle() const;   ///< VkSampler

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }

private:
    friend class Device;
    Sampler(Device* dev, Filter mag, Filter min, Filter mip, AddressMode u, AddressMode v, AddressMode w);
    Filter m_mag, m_min, m_mip;
    AddressMode m_u, m_v, m_w;
    std::unique_ptr<Impl> d;
};

// ------------------------------------------------------------------- shaders --

/// SPIR-V binary (compiled ahead of time, see mvx_add_shaders in CMake).
class MVX_GRAPHICS_EXPORT Shader {
public:
    Shader() = default;
    explicit Shader(std::vector<std::uint32_t> spirv);
    Shader(const std::uint32_t* words, std::size_t wordCount);
    [[nodiscard]] bool isValid() const noexcept { return m_code && !m_code->empty(); }
    [[nodiscard]] const std::vector<std::uint32_t>& spirv() const noexcept { return *m_code; }

private:
    std::shared_ptr<const std::vector<std::uint32_t>> m_code;
};

struct ShaderStage {
    enum Type { Vertex, Fragment, Compute };
    Type type = Vertex;
    Shader shader;
    std::string entryPoint = "main";
    ShaderStage() = default;
    ShaderStage(Type t, Shader s, std::string entry = "main") : type(t), shader(std::move(s)), entryPoint(std::move(entry)) {}
};

struct VertexInputBinding {
    enum Classification { PerVertex, PerInstance };
    std::uint32_t stride = 0;
    Classification classification = PerVertex;
    std::uint32_t instanceStepRate = 1;
    VertexInputBinding() = default;
    VertexInputBinding(std::uint32_t s, Classification c = PerVertex, std::uint32_t rate = 1)
        : stride(s), classification(c), instanceStepRate(rate) {}
};

struct VertexInputAttribute {
    enum Format { Float4, Float3, Float2, Float, UNormByte4, UNormByte2, UNormByte, UInt4, UInt3, UInt2, UInt, SInt4, SInt3, SInt2, SInt };
    int binding = 0;
    int location = 0;
    Format format = Float4;
    std::uint32_t offset = 0;
    VertexInputAttribute() = default;
    VertexInputAttribute(int b, int l, Format f, std::uint32_t o) : binding(b), location(l), format(f), offset(o) {}
};

class VertexInputLayout {
public:
    void setBindings(std::initializer_list<VertexInputBinding> b) { m_bindings.assign(b.begin(), b.end()); }
    void setAttributes(std::initializer_list<VertexInputAttribute> a) { m_attributes.assign(a.begin(), a.end()); }
    void setBindings(std::vector<VertexInputBinding> b) { m_bindings = std::move(b); }
    void setAttributes(std::vector<VertexInputAttribute> a) { m_attributes = std::move(a); }
    [[nodiscard]] const std::vector<VertexInputBinding>& bindings() const noexcept { return m_bindings; }
    [[nodiscard]] const std::vector<VertexInputAttribute>& attributes() const noexcept { return m_attributes; }

private:
    std::vector<VertexInputBinding> m_bindings;
    std::vector<VertexInputAttribute> m_attributes;
};

// ----------------------------------------------------------- shader resources --

class ShaderResourceBinding {
public:
    enum StageFlag { VertexStage = 1 << 0, FragmentStage = 1 << 1, ComputeStage = 1 << 2 };
    using StageFlags = Flags;
    enum Type { UniformBuffer, SampledTexture, BufferLoad, BufferLoadStore };

    struct Data {
        int binding = 0;
        StageFlags stages = 0;
        Type type = UniformBuffer;
        Buffer* buffer = nullptr;
        std::uint32_t offset = 0;
        std::uint32_t size = 0;   ///< 0 = whole buffer (minus offset)
        bool hasDynamicOffset = false;
        Texture* texture = nullptr;
        Sampler* sampler = nullptr;
    };

    [[nodiscard]] static ShaderResourceBinding uniformBuffer(int binding, StageFlags stages, Buffer* buf)
    {
        return make({binding, stages, UniformBuffer, buf, 0, 0, false, nullptr, nullptr});
    }
    [[nodiscard]] static ShaderResourceBinding uniformBuffer(int binding, StageFlags stages, Buffer* buf,
                                                             std::uint32_t offset, std::uint32_t size)
    {
        return make({binding, stages, UniformBuffer, buf, offset, size, false, nullptr, nullptr});
    }
    /// The draw-time offset is supplied to CommandBuffer::setShaderResources(). `size` is the range one draw sees.
    [[nodiscard]] static ShaderResourceBinding uniformBufferWithDynamicOffset(int binding, StageFlags stages,
                                                                              Buffer* buf, std::uint32_t size)
    {
        return make({binding, stages, UniformBuffer, buf, 0, size, true, nullptr, nullptr});
    }
    [[nodiscard]] static ShaderResourceBinding sampledTexture(int binding, StageFlags stages, Texture* tex, Sampler* smp)
    {
        return make({binding, stages, SampledTexture, nullptr, 0, 0, false, tex, smp});
    }
    [[nodiscard]] static ShaderResourceBinding bufferLoad(int binding, StageFlags stages, Buffer* buf)
    {
        return make({binding, stages, BufferLoad, buf, 0, 0, false, nullptr, nullptr});
    }
    [[nodiscard]] static ShaderResourceBinding bufferLoadStore(int binding, StageFlags stages, Buffer* buf)
    {
        return make({binding, stages, BufferLoadStore, buf, 0, 0, false, nullptr, nullptr});
    }

    Data data;

private:
    static ShaderResourceBinding make(Data d)
    {
        ShaderResourceBinding b;
        b.data = d;
        return b;
    }
};

class MVX_GRAPHICS_EXPORT ShaderResourceBindings final : public Resource {
public:
    ~ShaderResourceBindings() override;
    void setBindings(std::initializer_list<ShaderResourceBinding> b) { m_bindings.assign(b.begin(), b.end()); }
    void setBindings(std::vector<ShaderResourceBinding> b) { m_bindings = std::move(b); }
    template<class It>
    void setBindings(It first, It last) { m_bindings.assign(first, last); }
    [[nodiscard]] const std::vector<ShaderResourceBinding>& bindings() const noexcept { return m_bindings; }
    /// Builds the descriptor set. Call again after changing bindings or recreating a bound resource.
    bool create();
    void destroy() override;
    /// True while the descriptor set is usable. A buffer/texture/sampler it references being deleted or
    /// recreated invalidates it (binding it is then skipped with a warning); call create() again to rebuild.
    [[nodiscard]] bool isValid() const noexcept;
    void dependencyReleased(const Resource* key, bool deleted) override;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }

private:
    friend class Device;
    explicit ShaderResourceBindings(Device* dev);
    bool createDescriptors();
    std::vector<ShaderResourceBinding> m_bindings;
    std::unique_ptr<Impl> d;
};

// ------------------------------------------------------------ render targets --

class MVX_GRAPHICS_EXPORT RenderPassDescriptor final : public Resource {
public:
    ~RenderPassDescriptor() override;
    void destroy() override;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }

private:
    friend class Device;
    friend class TextureRenderTarget;
    explicit RenderPassDescriptor(Device* dev);
    std::unique_ptr<Impl> d;
};

struct ColorAttachment {
    Texture* texture = nullptr;
    Texture* resolveTexture = nullptr;   ///< single-sampled destination of a multisampled `texture`
    ColorAttachment() = default;
    ColorAttachment(Texture* t) : texture(t) {}   // NOLINT: mirrors QRhiColorAttachment
    void setResolveTexture(Texture* t) noexcept { resolveTexture = t; }
};

class TextureRenderTargetDescription {
public:
    TextureRenderTargetDescription() = default;
    TextureRenderTargetDescription(ColorAttachment c) { m_colors.push_back(c); }   // NOLINT
    void setColorAttachments(std::initializer_list<ColorAttachment> c) { m_colors.assign(c.begin(), c.end()); }
    void setColorAttachments(std::vector<ColorAttachment> c) { m_colors = std::move(c); }
    void setDepthTexture(Texture* t) noexcept { m_depth = t; }
    [[nodiscard]] const std::vector<ColorAttachment>& colorAttachments() const noexcept { return m_colors; }
    [[nodiscard]] Texture* depthTexture() const noexcept { return m_depth; }
    /// Drops every attachment that is the resource `r` (used when a texture is deleted).
    void forgetTexture(const Resource* r) noexcept
    {
        for (auto& c : m_colors) {
            if (static_cast<const Resource*>(c.texture) == r) c.texture = nullptr;
            if (static_cast<const Resource*>(c.resolveTexture) == r) c.resolveTexture = nullptr;
        }
        if (static_cast<const Resource*>(m_depth) == r) m_depth = nullptr;
    }

private:
    std::vector<ColorAttachment> m_colors;
    Texture* m_depth = nullptr;
};

class MVX_GRAPHICS_EXPORT TextureRenderTarget final : public Resource {
public:
    enum Flag {
        PreserveColorContents = 1 << 0,
        PreserveDepthStencilContents = 1 << 1,
        DoNotStoreDepthStencilContents = 1 << 2,
    };
    using TargetFlags = Flags;

    ~TextureRenderTarget() override;
    [[nodiscard]] const TextureRenderTargetDescription& description() const noexcept { return m_desc; }
    [[nodiscard]] TargetFlags flags() const noexcept { return m_flags; }
    [[nodiscard]] Size pixelSize() const noexcept { return m_size; }
    [[nodiscard]] int sampleCount() const noexcept { return m_samples; }

    /// A render pass descriptor that pipelines can be created against. It is compatible with every
    /// render target that has the same attachment formats and sample count.
    [[nodiscard]] RenderPassDescriptor* newCompatibleRenderPassDescriptor();
    void setRenderPassDescriptor(RenderPassDescriptor* rp);
    [[nodiscard]] RenderPassDescriptor* renderPassDescriptor() const noexcept { return m_rp; }

    bool create();
    void destroy() override;
    /// An attachment texture or the render pass was deleted/recreated: the framebuffer is released and the target
    /// is skipped by passes until create() succeeds again.
    void dependencyReleased(const Resource* key, bool deleted) override;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }

private:
    friend class Device;
    TextureRenderTarget(Device* dev, TextureRenderTargetDescription desc, TargetFlags flags);
    TextureRenderTargetDescription m_desc;
    TargetFlags m_flags;
    RenderPassDescriptor* m_rp = nullptr;
    Size m_size;
    int m_samples = 1;
    std::unique_ptr<Impl> d;
};

// ----------------------------------------------------------------- pipelines --

class MVX_GRAPHICS_EXPORT GraphicsPipeline final : public Resource {
public:
    enum Topology { Triangles, TriangleStrip, TriangleFan, Lines, LineStrip, Points };
    enum CullMode { None, Front, Back };
    enum FrontFace { CCW, CW };
    enum PolygonMode { Fill, Line };
    enum CompareOp { Never, Less, Equal, LessOrEqual, Greater, NotEqual, GreaterOrEqual, Always };
    enum BlendFactor {
        Zero, One, SrcColor, OneMinusSrcColor, DstColor, OneMinusDstColor, SrcAlpha, OneMinusSrcAlpha, DstAlpha,
        OneMinusDstAlpha, ConstantColor, OneMinusConstantColor, ConstantAlpha, OneMinusConstantAlpha, SrcAlphaSaturate,
    };
    enum BlendOp { Add, Subtract, ReverseSubtract, Min, Max };
    enum ColorMaskComponent { R = 1 << 0, G = 1 << 1, B = 1 << 2, A = 1 << 3 };
    using ColorMask = Flags;

    struct TargetBlend {
        ColorMask colorWrite = R | G | B | A;
        bool enable = false;
        BlendFactor srcColor = One;
        BlendFactor dstColor = OneMinusSrcAlpha;
        BlendOp opColor = Add;
        BlendFactor srcAlpha = One;
        BlendFactor dstAlpha = OneMinusSrcAlpha;
        BlendOp opAlpha = Add;
    };

    ~GraphicsPipeline() override;
    void setShaderStages(std::initializer_list<ShaderStage> s) { m_stages.assign(s.begin(), s.end()); }
    void setShaderStages(std::vector<ShaderStage> s) { m_stages = std::move(s); }
    void setVertexInputLayout(VertexInputLayout l) { m_layout = std::move(l); }
    void setTopology(Topology t) noexcept { m_topology = t; }
    void setCullMode(CullMode c) noexcept { m_cull = c; }
    void setFrontFace(FrontFace f) noexcept { m_front = f; }
    void setPolygonMode(PolygonMode m) noexcept { m_polygon = m; }
    void setDepthTest(bool on) noexcept { m_depthTest = on; }
    void setDepthWrite(bool on) noexcept { m_depthWrite = on; }
    void setDepthOp(CompareOp op) noexcept { m_depthOp = op; }
    void setDepthBias(float constant, float slope) noexcept { m_biasConstant = constant; m_biasSlope = slope; }
    void setTargetBlends(std::initializer_list<TargetBlend> b) { m_blends.assign(b.begin(), b.end()); }
    void setTargetBlends(std::vector<TargetBlend> b) { m_blends = std::move(b); }
    void setSampleCount(int n) noexcept { m_samples = n; }
    void setLineWidth(float w) noexcept { m_lineWidth = w; }
    /// The SRB/render pass are tracked from the moment they are set: deleting one clears the pointer.
    void setShaderResourceBindings(ShaderResourceBindings* srb);
    void setRenderPassDescriptor(RenderPassDescriptor* rp);

    bool create();
    void destroy() override;
    void dependencyReleased(const Resource* key, bool deleted) override;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }

private:
    friend class Device;
    explicit GraphicsPipeline(Device* dev);
    std::vector<ShaderStage> m_stages;
    VertexInputLayout m_layout;
    Topology m_topology = Triangles;
    CullMode m_cull = None;
    FrontFace m_front = CCW;
    PolygonMode m_polygon = Fill;
    bool m_depthTest = false, m_depthWrite = false;
    CompareOp m_depthOp = Less;
    float m_biasConstant = 0, m_biasSlope = 0, m_lineWidth = 1.0f;
    std::vector<TargetBlend> m_blends;
    int m_samples = 1;
    ShaderResourceBindings* m_srb = nullptr;
    RenderPassDescriptor* m_rp = nullptr;
    std::unique_ptr<Impl> d;
};

class MVX_GRAPHICS_EXPORT ComputePipeline final : public Resource {
public:
    ~ComputePipeline() override;
    void setShaderStage(ShaderStage s) { m_stage = std::move(s); }
    void setShaderResourceBindings(ShaderResourceBindings* srb);
    bool create();
    void destroy() override;
    void dependencyReleased(const Resource* key, bool deleted) override;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }

private:
    friend class Device;
    explicit ComputePipeline(Device* dev);
    ShaderStage m_stage;
    ShaderResourceBindings* m_srb = nullptr;
    std::unique_ptr<Impl> d;
};

// ------------------------------------------------------------ updates / readback

class TextureSubresourceUploadDescription {
public:
    TextureSubresourceUploadDescription() = default;
    /// Copies `size` bytes of tightly packed texels (rows of sourceSize().width() pixels).
    TextureSubresourceUploadDescription(const void* data, std::uint32_t size)
        : m_data(static_cast<const std::uint8_t*>(data), static_cast<const std::uint8_t*>(data) + size) {}
    explicit TextureSubresourceUploadDescription(std::vector<std::uint8_t> bytes) : m_data(std::move(bytes)) {}
    /// Source image size in pixels; default is the whole subresource.
    void setSourceSize(Size s) noexcept { m_sourceSize = s; }
    void setDestinationTopLeft(Point p) noexcept { m_dest = p; }
    [[nodiscard]] const std::vector<std::uint8_t>& data() const noexcept { return m_data; }
    [[nodiscard]] Size sourceSize() const noexcept { return m_sourceSize; }
    [[nodiscard]] Point destinationTopLeft() const noexcept { return m_dest; }

private:
    std::vector<std::uint8_t> m_data;
    Size m_sourceSize;   // invalid = whole subresource
    Point m_dest;
};

/// One slice of an upload. For 3D textures `layer` is the depth slice (the image is the XY plane).
struct TextureUploadEntry {
    int layer = 0;
    int level = 0;
    TextureSubresourceUploadDescription description;
    TextureUploadEntry() = default;
    TextureUploadEntry(int l, int lv, TextureSubresourceUploadDescription d) : layer(l), level(lv), description(std::move(d)) {}
};

class TextureUploadDescription {
public:
    TextureUploadDescription() = default;
    TextureUploadDescription(std::initializer_list<TextureUploadEntry> e) : m_entries(e.begin(), e.end()) {}
    template<class It>
    void setEntries(It first, It last) { m_entries.assign(first, last); }
    void setEntries(std::vector<TextureUploadEntry> e) { m_entries = std::move(e); }
    [[nodiscard]] const std::vector<TextureUploadEntry>& entries() const noexcept { return m_entries; }

private:
    std::vector<TextureUploadEntry> m_entries;
};

struct ReadbackDescription {
    Texture* texture = nullptr;
    int layer = 0;
    int level = 0;
    ReadbackDescription() = default;
    explicit ReadbackDescription(Texture* t) : texture(t) {}
};

struct ReadbackResult {
    std::function<void()> completed;
    Texture::Format format = Texture::UnknownFormat;
    Size pixelSize;
    std::vector<std::uint8_t> data;
};

/// Collected uploads/readbacks, executed by CommandBuffer::resourceUpdate()/beginPass()/endPass().
/// Obtained from Device::nextResourceUpdateBatch(); consumed (recycled) when executed or release()d.
class MVX_GRAPHICS_EXPORT ResourceUpdateBatch {
public:
    /// Whole-buffer upload (Immutable/Static buffers). `data` is copied now.
    void uploadStaticBuffer(Buffer* buf, const void* data);
    void uploadStaticBuffer(Buffer* buf, std::uint32_t offset, std::uint32_t size, const void* data);
    /// Dynamic buffers only. `data` is copied now and written for the current frame slot.
    void updateDynamicBuffer(Buffer* buf, std::uint32_t offset, std::uint32_t size, const void* data);
    void uploadTexture(Texture* tex, const TextureUploadDescription& desc);
    /// Like the copying overload, but takes over the pixel data (no second copy of a large upload).
    void uploadTexture(Texture* tex, TextureUploadDescription&& desc);
    /// `result` must stay alive until result->completed runs.
    void readBackTexture(const ReadbackDescription& desc, ReadbackResult* result);
    void readBackBuffer(Buffer* buf, std::uint32_t offset, std::uint32_t size, ReadbackResult* result);
    /// Returns the batch to the device without executing it.
    void release();

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }
    ~ResourceUpdateBatch();

private:
    friend class Device;
    ResourceUpdateBatch(Device* dev);
    Device* m_device;
    std::unique_ptr<Impl> d;
};

// ------------------------------------------------------------ command buffer --

class MVX_GRAPHICS_EXPORT CommandBuffer {
public:
    struct DynamicOffset {
        int binding = 0;
        std::uint32_t offset = 0;
    };
    using VertexInput = std::pair<Buffer*, std::uint32_t>;
    enum IndexFormat { IndexUInt16, IndexUInt32 };

    /// Executes `updates` (outside a pass), then begins a pass. The pass's commands are recorded and
    /// submitted at endPass(), when the layout transitions every bound resource needs are known.
    void beginPass(TextureRenderTarget* rt, Color clearColor, DepthStencilClearValue clearDepthStencil,
                   ResourceUpdateBatch* updates = nullptr);
    void endPass(ResourceUpdateBatch* updates = nullptr);

    void setGraphicsPipeline(GraphicsPipeline* ps);
    void setShaderResources(ShaderResourceBindings* srb = nullptr, int dynamicOffsetCount = 0,
                            const DynamicOffset* dynamicOffsets = nullptr);
    void setVertexInput(int startBinding, int bindingCount, const VertexInput* bindings, Buffer* indexBuf = nullptr,
                        std::uint32_t indexOffset = 0, IndexFormat indexFormat = IndexUInt32);
    void setViewport(const Viewport& vp);
    void setScissor(const Scissor& sc);
    void draw(std::uint32_t vertexCount, std::uint32_t instanceCount = 1, std::uint32_t firstVertex = 0,
              std::uint32_t firstInstance = 0);
    void drawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount = 1, std::uint32_t firstIndex = 0,
                     std::int32_t vertexOffset = 0, std::uint32_t firstInstance = 0);

    /// Executes `batch` outside any pass.
    void resourceUpdate(ResourceUpdateBatch* batch);

    /// GPU timer around the commands recorded between the two calls (both outside any pass, not nested).
    /// beginTimer() returns false when the device has no timestamps or the frame's timers are used up; then
    /// endTimer() must not be called. `result` completes like a readback, with one double (nanoseconds) in
    /// `data` (empty when the device was lost). `result` must stay alive until result->completed runs.
    [[nodiscard]] bool beginTimer();
    void endTimer(ReadbackResult* result);

    void beginComputePass(ResourceUpdateBatch* updates = nullptr);
    void endComputePass(ResourceUpdateBatch* updates = nullptr);
    void setComputePipeline(ComputePipeline* ps);
    void dispatch(int x, int y, int z);

    /// True between beginPass()/endPass().
    [[nodiscard]] bool inPass() const noexcept;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }
    ~CommandBuffer();

private:
    friend class Device;
    explicit CommandBuffer(Device* dev);
    std::unique_ptr<Impl> d;
};

// -------------------------------------------------------------------- device --

struct DriverInfo {
    enum DeviceType { Unknown, Integrated, Discrete, Virtual, Cpu };
    std::string deviceName;
    std::string driverName;
    std::uint32_t vendorId = 0;
    std::uint32_t deviceId = 0;
    std::uint32_t apiVersion = 0;
    DeviceType deviceType = Unknown;
};

enum class Feature { Compute, ThreeDimensionalTextures, NonFillPolygonMode, Timestamps, MultiView, IndependentBlend, FragmentStoresAndAtomics, ReadBackNonUniformBuffer };
enum class ResourceLimit { TextureSizeMax, MaxColorAttachments, FramesInFlight, UniformBufferAlignment, StorageBufferAlignment, MaxUniformBufferRange, Texture3DSizeMax };

struct AdapterDescription {
    int index = 0;
    DriverInfo info;
};

/// Handles of a Vulkan device someone else created (an application, ImGui's backend, Qt ...).
/// MVX uses them but never destroys them. All of them must outlive the Device.
struct NativeDeviceHandles {
    void* instance = nullptr;            ///< VkInstance
    void* physicalDevice = nullptr;      ///< VkPhysicalDevice
    void* device = nullptr;              ///< VkDevice
    std::uint32_t queueFamilyIndex = 0;  ///< a family with graphics + compute (+ transfer)
    void* queue = nullptr;               ///< VkQueue of that family (only needed for MVX-submitted frames)
    // MVX calls Vulkan through the loader it is linked against; the host must use the same loader.
    /// Frames the host keeps in flight; MVX retires resources after this many host frames + 1.
    int hostFramesInFlight = 3;
    /// Optional: serialise queue access with the host. Called around vkQueueSubmit/vkQueuePresentKHR.
    std::function<void()> lockQueue;
    std::function<void()> unlockQueue;
};

struct DeviceCreateInfo {
    std::string applicationName = "MVX";
    bool validation = false;
    bool debugMarkers = false;
    int adapterIndex = -1;                           ///< -1: prefer a discrete GPU
    std::vector<std::string> instanceExtensions;     ///< e.g. from glfwGetRequiredInstanceExtensions
    std::vector<std::string> deviceExtensions;       ///< VK_KHR_swapchain is added automatically
    /// Optional: pick only queue families that can present to your windows
    /// (glfwGetPhysicalDevicePresentationSupport). Arguments are VkInstance, VkPhysicalDevice, family.
    std::function<bool(void*, void*, std::uint32_t)> queueFamilyCanPresent;
    /// File that persists the Vulkan pipeline cache between runs (UTF-8 path; empty = no persistence). Read when the
    /// device is created - ignored if it is missing, corrupt or from another GPU/driver - and written when the
    /// device is destroyed or Device::savePipelineCache() is called. Not used for adopted devices.
    std::string pipelineCachePath;
    /// Receives validation-layer messages (severity: 0 info/verbose, 1 warning, 2 error, 3 notice from MVX itself).
    std::function<void(int severity, const std::string& message)> messageCallback;
};

class MVX_GRAPHICS_EXPORT Device {
public:
    /// Creates instance, device and queue (the Device owns them).
    [[nodiscard]] static std::unique_ptr<Device> create(const DeviceCreateInfo& info, std::string* error = nullptr);
    /// Uses a device the caller owns.
    [[nodiscard]] static std::unique_ptr<Device> adopt(const NativeDeviceHandles& handles, std::string* error = nullptr);
    /// Lists physical devices without creating a device.
    [[nodiscard]] static std::vector<AdapterDescription> enumerateAdapters(const DeviceCreateInfo& info = {});

    ~Device();
    Device(const Device&) = delete;
    Device& operator=(const Device&) = delete;

    [[nodiscard]] bool ownsDevice() const noexcept;
    /// Writes the pipeline cache to DeviceCreateInfo::pipelineCachePath now (it is also written on destruction).
    /// False when no path is set, the cache is empty or the file cannot be written.
    bool savePipelineCache();
    /// Bytes of a saved cache accepted when the device was created (0: none, or rejected).
    [[nodiscard]] std::uint64_t pipelineCacheLoadedBytes() const noexcept;
    /// The validation layer was requested and is active.
    [[nodiscard]] bool validationActive() const noexcept;
    [[nodiscard]] DriverInfo driverInfo() const;
    [[nodiscard]] const char* backendName() const noexcept { return "Vulkan"; }
    [[nodiscard]] bool isFeatureSupported(Feature f) const;
    [[nodiscard]] int resourceLimit(ResourceLimit l) const;
    [[nodiscard]] bool isTextureFormatSupported(Texture::Format f, Flags textureFlags = 0) const;
    [[nodiscard]] std::vector<int> supportedSampleCounts() const;
    [[nodiscard]] int ubufAlignment() const { return resourceLimit(ResourceLimit::UniformBufferAlignment); }
    [[nodiscard]] bool isYUpInNDC() const noexcept { return false; }
    /// Maps OpenGL-style clip space (y up, z in [-w, w]) to Vulkan's (y down, z in [0, w]); column-major.
    [[nodiscard]] Mat4f clipSpaceCorrMatrix() const noexcept;

    [[nodiscard]] Buffer* newBuffer(Buffer::Type type, Buffer::UsageFlags usage, std::uint32_t size);
    [[nodiscard]] Texture* newTexture(Texture::Format format, Size size, int sampleCount = 1, Flags flags = 0);
    [[nodiscard]] Texture* newTexture(Texture::Format format, int width, int height, int depth, int sampleCount = 1,
                                      Flags flags = Texture::ThreeDimensional);
    [[nodiscard]] Sampler* newSampler(Sampler::Filter mag, Sampler::Filter min, Sampler::Filter mip,
                                      Sampler::AddressMode u, Sampler::AddressMode v,
                                      Sampler::AddressMode w = Sampler::ClampToEdge);
    [[nodiscard]] ShaderResourceBindings* newShaderResourceBindings();
    [[nodiscard]] GraphicsPipeline* newGraphicsPipeline();
    [[nodiscard]] ComputePipeline* newComputePipeline();
    [[nodiscard]] TextureRenderTarget* newTextureRenderTarget(const TextureRenderTargetDescription& desc,
                                                              TextureRenderTarget::TargetFlags flags = 0);
    [[nodiscard]] SwapChain* newSwapChain();
    [[nodiscard]] ResourceUpdateBatch* nextResourceUpdateBatch();

    enum FrameOpResult { FrameOpSuccess, FrameOpError, FrameOpDeviceLost, FrameOpSwapChainOutOfDate };

    /// Offscreen frame owned by MVX: record into *cb, then endOffscreenFrame() submits and waits
    /// (readback callbacks run inside it). Owned and adopted devices need a queue.
    FrameOpResult beginOffscreenFrame(CommandBuffer** cb);
    FrameOpResult endOffscreenFrame();
    /// Like endOffscreenFrame() but returns at once, without waiting for the GPU. Readback callbacks then run from
    /// pollReadbacks() (or, at the latest, when the frame slot is reused, on the next begin*Frame call).
    FrameOpResult submitOffscreenFrame();
    /// Runs the callbacks of the readbacks of submitted frames the GPU has finished, oldest first, without
    /// waiting. Hosted frames are not covered (MVX has no fence for them; see beginHostedFrame). A lost device
    /// completes them with empty data. Returns the number of callbacks run. Call outside a frame.
    std::size_t pollReadbacks();
    /// True when the next begin*Frame call will not have to wait for the GPU.
    [[nodiscard]] bool nextFrameReady() const;

    /// Frame recorded into a host's VkCommandBuffer (outside any render pass). MVX never submits it.
    /// Readbacks complete (and retired resources are freed) once `hostFramesInFlight + 1` more host frames began.
    ///
    /// Several views can share this Device (see GraphicsContext::adopt). `viewId` identifies the caller (any
    /// stable address, nullptr = anonymous): a begin with the same command buffer as the previous one by a view
    /// that has not begun in the open host frame belongs to that host frame and does not advance the frame
    /// slot; every other begin starts a new host frame. Frames of one host frame must be recorded one after the
    /// other (begin/end pairs), not nested.
    FrameOpResult beginHostedFrame(void* vkCommandBuffer, CommandBuffer** cb, const void* viewId = nullptr);
    FrameOpResult endHostedFrame();

    /// Swap chain frames (present MVX output to a window surface).
    FrameOpResult beginFrame(SwapChain* sc, CommandBuffer** cb);
    FrameOpResult endFrame(SwapChain* sc);

    /// Waits until the device is idle.
    void finish();

    /// Resource-lifetime diagnostics (thread-safe snapshot).
    struct ResourceStats {
        std::size_t liveResources = 0;      ///< Resource objects created by this device and not yet deleted
        std::size_t pendingRetired = 0;     ///< destroyed objects still waiting for their frames to complete
        std::size_t pendingReadbacks = 0;   ///< readbacks not yet completed
        std::uint64_t readbackPoolBytes = 0; ///< host-visible readback buffers kept for reuse
    };
    [[nodiscard]] ResourceStats resourceStats() const;
    /// Number of frame slots advanced so far (any kind). Views that join an open host frame do not advance it.
    [[nodiscard]] std::uint64_t frameCount() const noexcept;

    /// Orders GPU work between views that share resources: names the command recording a resource was
    /// uploaded in. `recording == 0` means "nothing pending".
    struct RecordingStamp {
        std::uint64_t recording = 0;   ///< serial of the frame recording (every begin*Frame call, joined or not)
        std::uint64_t epoch = 0;       ///< frame slot counter when it was recorded
        void* command = nullptr;       ///< VkCommandBuffer recorded into
        bool synchronous = false;      ///< offscreen/swap-chain frame: submitted in order when it ends
    };
    /// Stamp of the frame being recorded (all zero outside a frame).
    [[nodiscard]] RecordingStamp recordingStamp() const noexcept;
    /// True when commands recorded into the current frame may use what `stamp` uploaded: the upload is in the
    /// same recording, in an earlier recording the host submits first (hosted frames are submitted in
    /// recording order, as the layout tracking already requires), in an offscreen/swap-chain frame that ended, or
    /// in a hosted frame that retired. False only when an offscreen or swap-chain frame would run before the
    /// host submitted the hosted recording that holds the upload.
    [[nodiscard]] bool isAvailable(const RecordingStamp& stamp) const noexcept;

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }

private:
    Device();
    friend class Resource;
    std::unique_ptr<Impl> d;
};

// ----------------------------------------------------------------- swap chain --

/// Presents MVX output to a window. The window system (GLFW, SDL, Win32 ...) creates the VkSurfaceKHR.
class MVX_GRAPHICS_EXPORT SwapChain final : public Resource {
public:
    ~SwapChain() override;
    void setSurface(std::uint64_t vkSurfaceKHR) noexcept { m_surface = vkSurfaceKHR; }
    void setPixelSize(Size s) noexcept { m_size = s; }
    void setVsync(bool on) noexcept { m_vsync = on; }
    [[nodiscard]] Size pixelSize() const noexcept { return m_size; }
    [[nodiscard]] Size currentPixelSize() const;
    /// (Re)creates the swap chain for the current surface and size.
    bool create();
    void destroy() override;

    /// Within a frame started by Device::beginFrame(): scales `source` (a colour texture) onto the
    /// current backbuffer image. The image is presented by Device::endFrame().
    void blit(CommandBuffer* cb, Texture* source);

    struct Impl;
    [[nodiscard]] Impl* impl() const noexcept { return d.get(); }

private:
    friend class Device;
    explicit SwapChain(Device* dev);
    std::uint64_t m_surface = 0;
    Size m_size;
    bool m_vsync = true;
    std::unique_ptr<Impl> d;
};

} // namespace mvx::rhi
