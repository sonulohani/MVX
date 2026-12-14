// Copyright (c) 2026 Sonu Lohani <sonulohani@gmail.com>
// SPDX-License-Identifier: MIT
//
// This file is part of MVX and is licensed under the MIT License.
// See the LICENSE file in the project root for the full license text.

#include <atomic>
#include "VkInternal.hpp"

#include <algorithm>

#include <mvx/graphics/rhi/Native.hpp>

namespace mvx::rhi {

namespace {

Device::Impl& dev(Resource& r) { return *r.device()->impl(); }

std::uint32_t alignUp(std::uint32_t v, std::uint32_t a) { return (v + a - 1) / a * a; }

} // namespace

// ------------------------------------------------------------------ Shader ---

Shader::Shader(std::vector<std::uint32_t> spirv) : m_code(std::make_shared<const std::vector<std::uint32_t>>(std::move(spirv))) {}

Shader::Shader(const std::uint32_t* words, std::size_t wordCount)
    : m_code(std::make_shared<const std::vector<std::uint32_t>>(words, words + wordCount))
{
}

// ------------------------------------------------------------------ Buffer ---

Buffer::Buffer(Device* dev, Type type, UsageFlags usage, std::uint32_t size)
    : Resource(dev), m_type(type), m_usage(usage), m_size(size), d(std::make_unique<Impl>())
{
}

Buffer::~Buffer() { destroy(); }

void Buffer::destroy()
{
    if (!device())
        return;
    dev(*this).retireBuffer(d->alloc);
    d->alloc = {};
    dev(*this).notifyReleased(this, false);   // descriptor sets built from the old VkBuffer are stale
}

bool Buffer::create()
{
    if (!device() || m_size == 0)
        return false;
    destroy();
    auto& dv = dev(*this);
    const bool dynamic = m_type == Dynamic;
    d->slots = (dynamic && !(m_usage & StorageBuffer)) ? dv.slotCount() : 1;
    d->slotStride = alignUp(m_size, 256);
    VkBufferUsageFlags usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if (m_usage & VertexBuffer)
        usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    if (m_usage & IndexBuffer)
        usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
    if (m_usage & UniformBuffer)
        usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    if (m_usage & StorageBuffer)
        usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    if (!dv.createBuffer(static_cast<VkDeviceSize>(d->slotStride) * d->slots, usage, dynamic, d->alloc))
        return false;
    if (dynamic && d->alloc.mem.mapped)
        std::memset(d->alloc.mem.mapped, 0, static_cast<std::size_t>(d->slotStride) * d->slots);
    return true;
}

// ----------------------------------------------------------------- Texture ---

Texture::Texture(Device* dev, Format format, Size size, int depth, int samples, Flags flags)
    : Resource(dev), m_format(format), m_size(size), m_depth(depth), m_samples(samples), m_flags(flags),
      d(std::make_unique<Impl>())
{
}

Texture::~Texture() { destroy(); }

namespace {
std::uint64_t nextTextureSerial()
{
    static std::atomic<std::uint64_t> counter{0};
    return ++counter;
}
} // namespace

void Texture::destroy()
{
    if (!device())
        return;
    auto& dv = dev(*this);
    Impl old = *d;
    *d = {};
    if (!old.image && !old.view)
        return;
    dv.notifyReleased(this, false);   // descriptor sets / framebuffers built from the old views are stale
    dv.retire([dvp = &dv, old]() mutable {
        if (old.attachView && old.attachView != old.view)
            vkDestroyImageView(dvp->device, old.attachView, nullptr);
        if (old.view)
            vkDestroyImageView(dvp->device, old.view, nullptr);
        if (old.image && !old.external)
            vkDestroyImage(dvp->device, old.image, nullptr);
        dvp->freeMemoryNow(old.mem);
    });
}

namespace {

bool createViews(Device::Impl& dv, Texture::Impl& t, Texture::Format format, bool threeD)
{
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = t.image;
    vi.viewType = threeD ? VK_IMAGE_VIEW_TYPE_3D : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = t.vkFormat;
    vi.subresourceRange = {t.aspect & ~VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(dv.device, &vi, nullptr, &t.view) != VK_SUCCESS)
        return false;
    if (t.aspect & VK_IMAGE_ASPECT_STENCIL_BIT) {
        vi.subresourceRange.aspectMask = t.aspect;
        if (vkCreateImageView(dv.device, &vi, nullptr, &t.attachView) != VK_SUCCESS)
            return false;
    } else {
        t.attachView = t.view;
    }
    (void)format;
    return true;
}

} // namespace

bool Texture::create()
{
    if (!device() || m_size.isEmpty() || m_depth < 1 || m_format == UnknownFormat)
        return false;
    destroy();
    m_serial = nextTextureSerial();
    auto& dv = dev(*this);
    const bool threeD = (m_flags & ThreeDimensional) != 0;
    const bool depthFmt = isDepthFormat(m_format);
    d->vkFormat = toVkFormat(m_format, dv);
    d->aspect = aspectOf(m_format);
    d->external = false;

    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = threeD ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    ci.format = d->vkFormat;
    ci.extent = {static_cast<std::uint32_t>(m_size.width()), static_cast<std::uint32_t>(m_size.height()),
                 threeD ? static_cast<std::uint32_t>(m_depth) : 1u};
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = toSampleCount(m_samples);
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = 0;
    if (m_samples <= 1)
        ci.usage |= VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    else if (depthFmt && (dv.props.limits.sampledImageDepthSampleCounts & ci.samples) != 0)
        ci.usage |= VK_IMAGE_USAGE_SAMPLED_BIT; // multisampled depth can be read by a shader (OpaqueDepth resolves it)
    if (m_flags & RenderTarget)
        ci.usage |= depthFmt ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (ci.usage == 0)
        ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dv.device, &ci, nullptr, &d->image) != VK_SUCCESS)
        return false;
    VkMemoryRequirements reqs{};
    vkGetImageMemoryRequirements(dv.device, d->image, &reqs);
    if (!dv.allocateMemory(reqs, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, d->mem) ||
        vkBindImageMemory(dv.device, d->image, d->mem.memory, 0) != VK_SUCCESS) {
        destroy();
        return false;
    }
    d->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (!createViews(dv, *d, m_format, threeD)) {
        destroy();
        return false;
    }
    return true;
}

bool Texture::createFrom(NativeTexture src)
{
    if (!device() || !src.object || m_format == UnknownFormat)
        return false;
    destroy();
    m_serial = nextTextureSerial();
    auto& dv = dev(*this);
    d->image = reinterpret_cast<VkImage>(src.object);
    d->vkFormat = toVkFormat(m_format, dv);
    d->aspect = aspectOf(m_format);
    d->layout = static_cast<VkImageLayout>(src.layout);
    d->external = true;
    if (!createViews(dv, *d, m_format, (m_flags & ThreeDimensional) != 0)) {
        destroy();
        return false;
    }
    return true;
}

void Texture::setNativeLayout(int layout) { d->layout = static_cast<VkImageLayout>(layout); }

Texture::NativeTexture Texture::nativeTexture() const
{
    return {reinterpret_cast<std::uint64_t>(d->image), static_cast<int>(d->layout)};
}

std::uint64_t Texture::nativeImageView() const { return reinterpret_cast<std::uint64_t>(d->view); }

NativeImageInfo nativeImage(const Texture& t)
{
    NativeImageInfo i;
    i.image = t.impl()->image;
    i.view = t.impl()->view;
    i.format = t.impl()->vkFormat;
    i.layout = t.impl()->layout;
    i.width = static_cast<std::uint32_t>(t.pixelSize().width());
    i.height = static_cast<std::uint32_t>(t.pixelSize().height());
    return i;
}

void setTextureLayout(Texture& t, VkImageLayout layout) { t.impl()->layout = layout; }

// ----------------------------------------------------------------- Sampler ---

Sampler::Sampler(Device* dev, Filter mag, Filter min, Filter mip, AddressMode u, AddressMode v, AddressMode w)
    : Resource(dev), m_mag(mag), m_min(min), m_mip(mip), m_u(u), m_v(v), m_w(w), d(std::make_unique<Impl>())
{
}

Sampler::~Sampler() { destroy(); }

void Sampler::destroy()
{
    if (!device())
        return;
    auto& dv = dev(*this);
    if (d->sampler) {
        dv.retire([dvp = &dv, s = d->sampler] { vkDestroySampler(dvp->device, s, nullptr); });
        d->sampler = VK_NULL_HANDLE;
        dv.notifyReleased(this, false);
    }
}

namespace {

VkFilter toFilter(Sampler::Filter f) { return f == Sampler::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST; }

VkSamplerAddressMode toAddress(Sampler::AddressMode m)
{
    switch (m) {
    case Sampler::Repeat: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    case Sampler::Mirror: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
}

} // namespace

bool Sampler::create()
{
    if (!device())
        return false;
    destroy();
    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = toFilter(m_mag);
    si.minFilter = toFilter(m_min);
    si.mipmapMode = m_mip == Linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = toAddress(m_u);
    si.addressModeV = toAddress(m_v);
    si.addressModeW = toAddress(m_w);
    si.maxLod = m_mip == None ? 0.25f : VK_LOD_CLAMP_NONE;
    si.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    return vkCreateSampler(dev(*this).device, &si, nullptr, &d->sampler) == VK_SUCCESS;
}

std::uint64_t Sampler::nativeHandle() const { return reinterpret_cast<std::uint64_t>(d->sampler); }

VkSampler nativeSampler(const Sampler& s) { return s.impl()->sampler; }

namespace {

/// Re-points a tracked raw pointer: `self` stops depending on `from` and starts depending on `to`.
void relink(Resource* self, const Resource* from, const Resource* to)
{
    if (!self->device() || from == to)
        return;
    auto* dv = self->device()->impl();
    if (from)
        dv->removeDependency(from, self);
    if (to)
        dv->addDependency(to, self);
}

/// `self` is going away: it no longer depends on `key`.
void unlink(Resource* self, const Resource* key)
{
    if (self->device() && key)
        self->device()->impl()->removeDependency(key, self);
}

} // namespace

// ----------------------------------------------------- ShaderResourceBindings --

ShaderResourceBindings::ShaderResourceBindings(Device* dev) : Resource(dev), d(std::make_unique<Impl>()) {}

ShaderResourceBindings::~ShaderResourceBindings() { destroy(); }

void ShaderResourceBindings::destroy()
{
    if (!device())
        return;
    auto& dv = dev(*this);
    for (const Resource* key : d->deps)
        dv.removeDependency(key, this);
    if (d->pool) {
        dv.retire([dvp = &dv, p = d->pool] { vkDestroyDescriptorPool(dvp->device, p, nullptr); });
    }
    *d = {};
}

bool ShaderResourceBindings::isValid() const noexcept { return d->set != VK_NULL_HANDLE && !d->invalidated; }

void ShaderResourceBindings::dependencyReleased(const Resource* key, bool deleted)
{
    // The descriptor set still references the old Vulkan objects: it must not be bound again before create().
    // The pool stays alive (frames in flight may still use the set) and is retired by destroy().
    d->invalidated = true;
    d->set = VK_NULL_HANDLE;
    d->dynamics.clear();
    d->textures.clear();
    if (!deleted)
        return;
    for (auto& b : m_bindings) {
        if (static_cast<const Resource*>(b.data.buffer) == key) b.data.buffer = nullptr;
        if (static_cast<const Resource*>(b.data.texture) == key) b.data.texture = nullptr;
        if (static_cast<const Resource*>(b.data.sampler) == key) b.data.sampler = nullptr;
    }
}

bool ShaderResourceBindings::create()
{
    if (!device())
        return false;
    destroy();
    if (!createDescriptors()) {
        destroy();   // never leave a half-written descriptor set behind
        return false;
    }
    return true;
}

bool ShaderResourceBindings::createDescriptors()
{
    auto& dv = dev(*this);

    d->setLayout = dv.getSetLayout(m_bindings);
    if (!d->setLayout)
        return false;
    d->pipelineLayout = dv.getPipelineLayout(d->setLayout);
    if (!d->pipelineLayout)
        return false;

    std::uint32_t ubo = 0, ssbo = 0, img = 0;
    for (const auto& b : m_bindings) {
        switch (b.data.type) {
        case ShaderResourceBinding::UniformBuffer: ++ubo; break;
        case ShaderResourceBinding::SampledTexture: ++img; break;
        default: ++ssbo; break;
        }
    }
    std::vector<VkDescriptorPoolSize> sizes;
    if (ubo)
        sizes.push_back({VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, ubo});
    if (ssbo)
        sizes.push_back({VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, ssbo});
    if (img)
        sizes.push_back({VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, img});
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    if (!sizes.empty()) {
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 1;
        pi.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
        pi.pPoolSizes = sizes.data();
        if (vkCreateDescriptorPool(dv.device, &pi, nullptr, &d->pool) != VK_SUCCESS)
            return false;
    } else {
        VkDescriptorPoolSize one{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1};
        VkDescriptorPoolCreateInfo pi{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        pi.maxSets = 1;
        pi.poolSizeCount = 1;
        pi.pPoolSizes = &one;
        if (vkCreateDescriptorPool(dv.device, &pi, nullptr, &d->pool) != VK_SUCCESS)
            return false;
    }
    ai.descriptorPool = d->pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &d->setLayout;
    if (vkAllocateDescriptorSets(dv.device, &ai, &d->set) != VK_SUCCESS)
        return false;

    std::vector<VkWriteDescriptorSet> writes;
    std::vector<VkDescriptorBufferInfo> bufInfos(m_bindings.size());
    std::vector<VkDescriptorImageInfo> imgInfos(m_bindings.size());
    writes.reserve(m_bindings.size());
    for (std::size_t i = 0; i < m_bindings.size(); ++i) {
        const auto& b = m_bindings[i].data;
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = d->set;
        w.dstBinding = static_cast<std::uint32_t>(b.binding);
        w.descriptorCount = 1;
        if (b.type == ShaderResourceBinding::SampledTexture) {
            if (!b.texture || !b.sampler || !b.texture->impl()->view || !b.sampler->impl()->sampler)
                return false;
            imgInfos[i] = {b.sampler->impl()->sampler, b.texture->impl()->view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w.pImageInfo = &imgInfos[i];
            d->textures.push_back(b.texture);
        } else {
            if (!b.buffer || !b.buffer->impl()->alloc.buffer)
                return false;
            const std::uint32_t total = b.buffer->size();
            std::uint32_t range = b.size ? b.size : (total > b.offset ? total - b.offset : total);
            if (b.type == ShaderResourceBinding::UniformBuffer) {
                range = std::min<std::uint32_t>(range, static_cast<std::uint32_t>(dv.props.limits.maxUniformBufferRange));
                w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
                d->dynamics.push_back({b.binding, b.buffer, b.hasDynamicOffset});
            } else {
                w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            }
            bufInfos[i] = {b.buffer->impl()->alloc.buffer, b.offset, range};
            w.pBufferInfo = &bufInfos[i];
        }
        writes.push_back(w);
    }
    std::sort(d->dynamics.begin(), d->dynamics.end(), [](const auto& a, const auto& b) { return a.binding < b.binding; });
    if (!writes.empty())
        vkUpdateDescriptorSets(dv.device, static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr);
    // Track what the set references so deleting/recreating it invalidates the set instead of dangling.
    for (const auto& bnd : m_bindings) {
        const Resource* keys[] = {bnd.data.buffer, bnd.data.texture, bnd.data.sampler};
        for (const Resource* key : keys) {
            if (!key || std::find(d->deps.begin(), d->deps.end(), key) != d->deps.end())
                continue;
            d->deps.push_back(key);
            dv.addDependency(key, this);
        }
    }
    return true;
}

// ------------------------------------------------------- RenderPassDescriptor --

RenderPassDescriptor::RenderPassDescriptor(Device* dev) : Resource(dev), d(std::make_unique<Impl>()) {}

RenderPassDescriptor::~RenderPassDescriptor() { destroy(); }

void RenderPassDescriptor::destroy()
{
    if (!device())
        return;
    auto& dv = dev(*this);
    if (d->renderPass) {
        dv.retire([dvp = &dv, rp = d->renderPass] { vkDestroyRenderPass(dvp->device, rp, nullptr); });
        d->renderPass = VK_NULL_HANDLE;
        dv.notifyReleased(this, false);   // framebuffers built against the old render pass are stale
    }
}

// -------------------------------------------------------- TextureRenderTarget --

TextureRenderTarget::TextureRenderTarget(Device* dev, TextureRenderTargetDescription desc, TargetFlags flags)
    : Resource(dev), m_desc(std::move(desc)), m_flags(flags), d(std::make_unique<Impl>())
{
    const auto& colors = m_desc.colorAttachments();
    if (!colors.empty() && colors.front().texture) {
        m_size = colors.front().texture->pixelSize();
        m_samples = colors.front().texture->sampleCount();
    } else if (m_desc.depthTexture()) {
        m_size = m_desc.depthTexture()->pixelSize();
        m_samples = m_desc.depthTexture()->sampleCount();
    }
}

TextureRenderTarget::~TextureRenderTarget()
{
    destroy();
    unlink(this, m_rp);
}

void TextureRenderTarget::setRenderPassDescriptor(RenderPassDescriptor* rp)
{
    relink(this, m_rp, rp);
    m_rp = rp;
}

void TextureRenderTarget::destroy()
{
    if (!device())
        return;
    auto& dv = dev(*this);
    for (const Resource* key : d->deps)
        dv.removeDependency(key, this);
    if (d->framebuffer)
        dv.retire([dvp = &dv, fb = d->framebuffer] { vkDestroyFramebuffer(dvp->device, fb, nullptr); });
    *d = {};
}

void TextureRenderTarget::dependencyReleased(const Resource* key, bool deleted)
{
    // The framebuffer references image views / a render pass that are going away: retire it now (frames in flight
    // keep it alive) so passes skip this target instead of touching freed attachments. The dependency links stay:
    // a recreate is followed by the deletion notice for the same resource, and create() relinks.
    auto& dv = dev(*this);
    if (d->framebuffer)
        dv.retire([dvp = &dv, fb = d->framebuffer] { vkDestroyFramebuffer(dvp->device, fb, nullptr); });
    d->framebuffer = VK_NULL_HANDLE;
    d->colorTextures.clear();
    d->resolveTextures.clear();
    d->depthTexture = nullptr;
    if (!deleted)
        return;
    if (static_cast<const Resource*>(m_rp) == key)
        m_rp = nullptr;
    m_desc.forgetTexture(key);
}

RenderPassDescriptor* TextureRenderTarget::newCompatibleRenderPassDescriptor()
{
    auto* rp = new RenderPassDescriptor(device());
    auto& dv = dev(*this);
    auto& ri = *rp->impl();

    const auto& colors = m_desc.colorAttachments();
    Texture* depth = m_desc.depthTexture();
    const bool preserveColor = (m_flags & PreserveColorContents) != 0;
    const bool preserveDepth = (m_flags & PreserveDepthStencilContents) != 0;
    const bool storeDepth = (m_flags & DoNotStoreDepthStencilContents) == 0;

    std::vector<VkAttachmentDescription> att;
    std::vector<VkAttachmentReference> colorRefs, resolveRefs;
    bool anyResolve = false;
    ri.samples = toSampleCount(m_samples);

    for (const auto& c : colors) {
        if (!c.texture)
            continue;
        const VkFormat fmt = toVkFormat(c.texture->format(), dv);
        ri.colorFormats.push_back(fmt);
        VkAttachmentDescription a{};
        a.format = fmt;
        a.samples = toSampleCount(c.texture->sampleCount());
        a.loadOp = preserveColor ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp = (c.resolveTexture && !preserveColor) ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = a.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorRefs.push_back({static_cast<std::uint32_t>(att.size()), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL});
        att.push_back(a);
        anyResolve = anyResolve || c.resolveTexture;
    }
    for (const auto& c : colors) {
        if (!c.texture)
            continue;
        if (c.resolveTexture) {
            VkAttachmentDescription a{};
            a.format = toVkFormat(c.resolveTexture->format(), dv);
            a.samples = VK_SAMPLE_COUNT_1_BIT;
            a.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            a.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            a.initialLayout = a.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            resolveRefs.push_back({static_cast<std::uint32_t>(att.size()), VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL});
            att.push_back(a);
            ++ri.resolveCount;
        } else {
            resolveRefs.push_back({VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_UNDEFINED});
        }
    }
    VkAttachmentReference depthRef{};
    if (depth) {
        ri.depthFormat = toVkFormat(depth->format(), dv);
        VkAttachmentDescription a{};
        a.format = ri.depthFormat;
        a.samples = toSampleCount(depth->sampleCount());
        a.loadOp = preserveDepth ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.storeOp = storeDepth ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        const bool stencil = (aspectOf(depth->format()) & VK_IMAGE_ASPECT_STENCIL_BIT) != 0;
        a.stencilLoadOp = stencil ? a.loadOp : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = stencil ? a.storeOp : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = a.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depthRef = {static_cast<std::uint32_t>(att.size()), VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        att.push_back(a);
    }
    ri.attachmentCount = static_cast<std::uint32_t>(att.size());

    VkSubpassDescription sp{};
    sp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sp.colorAttachmentCount = static_cast<std::uint32_t>(colorRefs.size());
    sp.pColorAttachments = colorRefs.data();
    sp.pResolveAttachments = anyResolve ? resolveRefs.data() : nullptr;
    sp.pDepthStencilAttachment = depth ? &depthRef : nullptr;

    const VkPipelineStageFlags attachStages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                              VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                              VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags attachAccess = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                                       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
    VkSubpassDependency deps[2]{};
    deps[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass = 0;
    deps[0].srcStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    deps[0].dstStageMask = attachStages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                           VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
    deps[0].srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    deps[0].dstAccessMask = attachAccess | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_UNIFORM_READ_BIT |
                            VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
    deps[1].srcSubpass = 0;
    deps[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask = attachStages | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].dstStageMask = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    deps[1].srcAccessMask = attachAccess | VK_ACCESS_SHADER_WRITE_BIT;
    deps[1].dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;

    VkRenderPassCreateInfo ci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    ci.attachmentCount = static_cast<std::uint32_t>(att.size());
    ci.pAttachments = att.data();
    ci.subpassCount = 1;
    ci.pSubpasses = &sp;
    ci.dependencyCount = 2;
    ci.pDependencies = deps;
    if (vkCreateRenderPass(dv.device, &ci, nullptr, &ri.renderPass) != VK_SUCCESS) {
        delete rp;
        return nullptr;
    }
    return rp;
}

bool TextureRenderTarget::create()
{
    if (!device() || !m_rp || !m_rp->impl()->renderPass)
        return false;
    destroy();
    auto& dv = dev(*this);

    std::vector<VkImageView> views;
    const auto& colors = m_desc.colorAttachments();
    for (const auto& c : colors) {
        if (!c.texture || !c.texture->impl()->attachView)
            return false;
        views.push_back(c.texture->impl()->attachView);
        d->colorTextures.push_back(c.texture);
        ++d->colorCount;
    }
    for (const auto& c : colors) {
        if (c.resolveTexture) {
            if (!c.resolveTexture->impl()->attachView)
                return false;
            views.push_back(c.resolveTexture->impl()->attachView);
            d->resolveTextures.push_back(c.resolveTexture);
        }
    }
    if (Texture* depth = m_desc.depthTexture()) {
        if (!depth->impl()->attachView)
            return false;
        views.push_back(depth->impl()->attachView);
        d->depthTexture = depth;
        d->hasDepth = true;
    }
    if (views.size() != m_rp->impl()->attachmentCount)
        return false;   // the render pass was built for a different description

    VkFramebufferCreateInfo fi{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fi.renderPass = m_rp->impl()->renderPass;
    fi.attachmentCount = static_cast<std::uint32_t>(views.size());
    fi.pAttachments = views.data();
    fi.width = static_cast<std::uint32_t>(m_size.width());
    fi.height = static_cast<std::uint32_t>(m_size.height());
    fi.layers = 1;
    d->attachmentCount = fi.attachmentCount;
    if (vkCreateFramebuffer(dv.device, &fi, nullptr, &d->framebuffer) != VK_SUCCESS) {
        d->colorTextures.clear();
        d->resolveTextures.clear();
        d->depthTexture = nullptr;
        return false;
    }
    // Deleting/recreating an attachment or the render pass must not leave this target pointing at it.
    std::vector<const Resource*> keys(d->colorTextures.begin(), d->colorTextures.end());
    keys.insert(keys.end(), d->resolveTextures.begin(), d->resolveTextures.end());
    if (d->depthTexture)
        keys.push_back(d->depthTexture);
    for (const Resource* key : keys) {
        if (std::find(d->deps.begin(), d->deps.end(), key) != d->deps.end())
            continue;
        d->deps.push_back(key);
        dv.addDependency(key, this);
    }
    return true;
}

// -------------------------------------------------------------- pipelines ----

namespace {

VkShaderModule makeModule(Device::Impl& dv, const Shader& s)
{
    if (!s.isValid())
        return VK_NULL_HANDLE;
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = s.spirv().size() * sizeof(std::uint32_t);
    mi.pCode = s.spirv().data();
    VkShaderModule m = VK_NULL_HANDLE;
    return vkCreateShaderModule(dv.device, &mi, nullptr, &m) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

VkFormat toVertexFormat(VertexInputAttribute::Format f)
{
    using F = VertexInputAttribute;
    switch (f) {
    case F::Float4: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case F::Float3: return VK_FORMAT_R32G32B32_SFLOAT;
    case F::Float2: return VK_FORMAT_R32G32_SFLOAT;
    case F::Float: return VK_FORMAT_R32_SFLOAT;
    case F::UNormByte4: return VK_FORMAT_R8G8B8A8_UNORM;
    case F::UNormByte2: return VK_FORMAT_R8G8_UNORM;
    case F::UNormByte: return VK_FORMAT_R8_UNORM;
    case F::UInt4: return VK_FORMAT_R32G32B32A32_UINT;
    case F::UInt3: return VK_FORMAT_R32G32B32_UINT;
    case F::UInt2: return VK_FORMAT_R32G32_UINT;
    case F::UInt: return VK_FORMAT_R32_UINT;
    case F::SInt4: return VK_FORMAT_R32G32B32A32_SINT;
    case F::SInt3: return VK_FORMAT_R32G32B32_SINT;
    case F::SInt2: return VK_FORMAT_R32G32_SINT;
    case F::SInt: return VK_FORMAT_R32_SINT;
    }
    return VK_FORMAT_R32G32B32A32_SFLOAT;
}

VkBlendFactor toFactor(GraphicsPipeline::BlendFactor f)
{
    using B = GraphicsPipeline;
    switch (f) {
    case B::Zero: return VK_BLEND_FACTOR_ZERO;
    case B::One: return VK_BLEND_FACTOR_ONE;
    case B::SrcColor: return VK_BLEND_FACTOR_SRC_COLOR;
    case B::OneMinusSrcColor: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case B::DstColor: return VK_BLEND_FACTOR_DST_COLOR;
    case B::OneMinusDstColor: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case B::SrcAlpha: return VK_BLEND_FACTOR_SRC_ALPHA;
    case B::OneMinusSrcAlpha: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case B::DstAlpha: return VK_BLEND_FACTOR_DST_ALPHA;
    case B::OneMinusDstAlpha: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case B::ConstantColor: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case B::OneMinusConstantColor: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    case B::ConstantAlpha: return VK_BLEND_FACTOR_CONSTANT_ALPHA;
    case B::OneMinusConstantAlpha: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
    case B::SrcAlphaSaturate: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    }
    return VK_BLEND_FACTOR_ONE;
}

VkBlendOp toOp(GraphicsPipeline::BlendOp o)
{
    using B = GraphicsPipeline;
    switch (o) {
    case B::Add: return VK_BLEND_OP_ADD;
    case B::Subtract: return VK_BLEND_OP_SUBTRACT;
    case B::ReverseSubtract: return VK_BLEND_OP_REVERSE_SUBTRACT;
    case B::Min: return VK_BLEND_OP_MIN;
    case B::Max: return VK_BLEND_OP_MAX;
    }
    return VK_BLEND_OP_ADD;
}

VkCompareOp toCompare(GraphicsPipeline::CompareOp o)
{
    using C = GraphicsPipeline;
    switch (o) {
    case C::Never: return VK_COMPARE_OP_NEVER;
    case C::Less: return VK_COMPARE_OP_LESS;
    case C::Equal: return VK_COMPARE_OP_EQUAL;
    case C::LessOrEqual: return VK_COMPARE_OP_LESS_OR_EQUAL;
    case C::Greater: return VK_COMPARE_OP_GREATER;
    case C::NotEqual: return VK_COMPARE_OP_NOT_EQUAL;
    case C::GreaterOrEqual: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    case C::Always: return VK_COMPARE_OP_ALWAYS;
    }
    return VK_COMPARE_OP_LESS;
}

VkPrimitiveTopology toTopology(GraphicsPipeline::Topology t)
{
    using T = GraphicsPipeline;
    switch (t) {
    case T::Triangles: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    case T::TriangleStrip: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    case T::TriangleFan: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
    case T::Lines: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case T::LineStrip: return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
    case T::Points: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
    }
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

} // namespace

GraphicsPipeline::GraphicsPipeline(Device* dev) : Resource(dev), d(std::make_unique<Impl>()) {}

GraphicsPipeline::~GraphicsPipeline()
{
    destroy();
    unlink(this, m_srb);
    unlink(this, m_rp);
}

void GraphicsPipeline::setShaderResourceBindings(ShaderResourceBindings* srb)
{
    relink(this, m_srb, srb);
    m_srb = srb;
}

void GraphicsPipeline::setRenderPassDescriptor(RenderPassDescriptor* rp)
{
    relink(this, m_rp, rp);
    m_rp = rp;
}

void GraphicsPipeline::dependencyReleased(const Resource* key, bool deleted)
{
    // Only deletion matters: a recreated SRB keeps its address and pipeline layout.
    if (!deleted)
        return;
    if (static_cast<const Resource*>(d->srb) == key)
        d->srb = nullptr;
    if (static_cast<const Resource*>(m_srb) == key)
        m_srb = nullptr;
    if (static_cast<const Resource*>(m_rp) == key)
        m_rp = nullptr;
}

void GraphicsPipeline::destroy()
{
    if (!device())
        return;
    auto& dv = dev(*this);

    if (d->pipeline)
        dv.retire([dvp = &dv, p = d->pipeline] { vkDestroyPipeline(dvp->device, p, nullptr); });
    *d = {};
}

bool GraphicsPipeline::create()
{
    if (!device() || !m_srb || !m_srb->impl()->pipelineLayout || !m_rp || !m_rp->impl()->renderPass)
        return false;
    destroy();
    auto& dv = dev(*this);

    std::vector<VkPipelineShaderStageCreateInfo> stages;
    std::vector<VkShaderModule> modules;
    auto cleanup = [&] {
        for (auto m : modules)
            vkDestroyShaderModule(dv.device, m, nullptr);
    };
    for (const auto& s : m_stages) {
        VkShaderModule m = makeModule(dv, s.shader);
        if (!m) {
            cleanup();
            return false;
        }
        modules.push_back(m);
        VkPipelineShaderStageCreateInfo si{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
        si.stage = s.type == ShaderStage::Vertex ? VK_SHADER_STAGE_VERTEX_BIT
                   : s.type == ShaderStage::Fragment ? VK_SHADER_STAGE_FRAGMENT_BIT
                                                      : VK_SHADER_STAGE_COMPUTE_BIT;
        si.module = m;
        si.pName = s.entryPoint.c_str();
        stages.push_back(si);
    }

    std::vector<VkVertexInputBindingDescription> vb;
    std::vector<VkVertexInputAttributeDescription> va;
    for (std::size_t i = 0; i < m_layout.bindings().size(); ++i) {
        const auto& b = m_layout.bindings()[i];
        vb.push_back({static_cast<std::uint32_t>(i), b.stride,
                      b.classification == VertexInputBinding::PerInstance ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX});
    }
    for (const auto& a : m_layout.attributes())
        va.push_back({static_cast<std::uint32_t>(a.location), static_cast<std::uint32_t>(a.binding), toVertexFormat(a.format), a.offset});
    VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    vi.vertexBindingDescriptionCount = static_cast<std::uint32_t>(vb.size());
    vi.pVertexBindingDescriptions = vb.data();
    vi.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(va.size());
    vi.pVertexAttributeDescriptions = va.data();

    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = toTopology(m_topology);

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = m_polygon == Line ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rs.cullMode = m_cull == Back ? VK_CULL_MODE_BACK_BIT : m_cull == Front ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE;
    rs.frontFace = m_front == CCW ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = dv.enabledFeatures.wideLines ? m_lineWidth : 1.0f;
    rs.depthBiasEnable = (m_biasConstant != 0.0f || m_biasSlope != 0.0f) ? VK_TRUE : VK_FALSE;
    rs.depthBiasConstantFactor = m_biasConstant;
    rs.depthBiasSlopeFactor = m_biasSlope;

    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = toSampleCount(m_samples);

    const auto& rpi = *m_rp->impl();
    VkPipelineDepthStencilStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    const bool hasDepth = rpi.depthFormat != VK_FORMAT_UNDEFINED;
    ds.depthTestEnable = hasDepth && m_depthTest;
    ds.depthWriteEnable = hasDepth && m_depthWrite;
    ds.depthCompareOp = toCompare(m_depthOp);

    std::vector<VkPipelineColorBlendAttachmentState> blends(rpi.colorFormats.size());
    for (std::size_t i = 0; i < blends.size(); ++i) {
        const TargetBlend tb = i < m_blends.size() ? m_blends[i] : TargetBlend{};
        auto& b = blends[i];
        b.blendEnable = tb.enable;
        b.srcColorBlendFactor = toFactor(tb.srcColor);
        b.dstColorBlendFactor = toFactor(tb.dstColor);
        b.colorBlendOp = toOp(tb.opColor);
        b.srcAlphaBlendFactor = toFactor(tb.srcAlpha);
        b.dstAlphaBlendFactor = toFactor(tb.dstAlpha);
        b.alphaBlendOp = toOp(tb.opAlpha);
        b.colorWriteMask = ((tb.colorWrite & R) ? VK_COLOR_COMPONENT_R_BIT : 0) | ((tb.colorWrite & G) ? VK_COLOR_COMPONENT_G_BIT : 0) |
                           ((tb.colorWrite & B) ? VK_COLOR_COMPONENT_B_BIT : 0) | ((tb.colorWrite & A) ? VK_COLOR_COMPONENT_A_BIT : 0);
    }
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = static_cast<std::uint32_t>(blends.size());
    cb.pAttachments = blends.data();

    const VkDynamicState dynStates[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dynStates;

    VkGraphicsPipelineCreateInfo pi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pi.stageCount = static_cast<std::uint32_t>(stages.size());
    pi.pStages = stages.data();
    pi.pVertexInputState = &vi;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vp;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy;
    pi.layout = m_srb->impl()->pipelineLayout;
    pi.renderPass = rpi.renderPass;
    const VkResult r = vkCreateGraphicsPipelines(dv.device, dv.pipelineCache, 1, &pi, nullptr, &d->pipeline);
    cleanup();
    d->layout = pi.layout;
    d->srb = m_srb;

    return r == VK_SUCCESS;
}

ComputePipeline::ComputePipeline(Device* dev) : Resource(dev), d(std::make_unique<Impl>()) {}

ComputePipeline::~ComputePipeline()
{
    destroy();
    unlink(this, m_srb);
}

void ComputePipeline::setShaderResourceBindings(ShaderResourceBindings* srb)
{
    relink(this, m_srb, srb);
    m_srb = srb;
}

void ComputePipeline::dependencyReleased(const Resource* key, bool deleted)
{
    // Only deletion matters: a recreated SRB keeps its address and pipeline layout.
    if (!deleted)
        return;
    if (static_cast<const Resource*>(d->srb) == key)
        d->srb = nullptr;
    if (static_cast<const Resource*>(m_srb) == key)
        m_srb = nullptr;
}

void ComputePipeline::destroy()
{
    if (!device())
        return;
    auto& dv = dev(*this);

    if (d->pipeline)
        dv.retire([dvp = &dv, p = d->pipeline] { vkDestroyPipeline(dvp->device, p, nullptr); });
    *d = {};
}

bool ComputePipeline::create()
{
    if (!device() || !m_srb || !m_srb->impl()->pipelineLayout)
        return false;
    destroy();
    auto& dv = dev(*this);
    VkShaderModule m = makeModule(dv, m_stage.shader);
    if (!m)
        return false;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
    ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    ci.stage.module = m;
    ci.stage.pName = m_stage.entryPoint.c_str();
    ci.layout = m_srb->impl()->pipelineLayout;
    const VkResult r = vkCreateComputePipelines(dv.device, dv.pipelineCache, 1, &ci, nullptr, &d->pipeline);
    vkDestroyShaderModule(dv.device, m, nullptr);
    d->layout = ci.layout;
    d->srb = m_srb;
    return r == VK_SUCCESS;
}

} // namespace mvx::rhi
