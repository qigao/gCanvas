#include "gcanvas/backends/webgpu.hpp"

#include "canvas_shader.hpp"
#include "image_webgpu.hpp"
#include "layer_region_plan.hpp"
#include "path_tessellator.hpp"
#include "resources.hpp"
#include "text_glyph_layout.hpp"
#include "utf8.hpp"

#include <emscripten/html5.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace gcanvas::webgpu
{
namespace
{
constexpr auto stencil_format = wgpu::TextureFormat::Stencil8;
constexpr auto layer_format = wgpu::TextureFormat::RGBA8Unorm;
constexpr std::uint32_t msaa_sample_count = 4;
constexpr std::size_t max_layer_depth = 16;
constexpr std::uint32_t path_bit = 1;
constexpr std::uint32_t clip_bit = 2;
constexpr std::array<float, 4> full_uv{0, 0, 1, 1};
constexpr std::uint8_t white_pixel[] = {255, 255, 255, 255};

enum class Pipeline
{
    Paint,
    PaintClip,
    PaintPath,
    PaintPathClip,
    InvertPath,
    SetPath,
    ClearPath,
    WriteClip,
    Composite,
    CompositeClip,
    Count
};

struct Quad
{
    std::array<float, 4> top;
    std::array<float, 4> bottom;
    std::array<float, 4> uv;
    std::array<float, 4> color;
    std::array<float, 4> radii{};
    std::array<float, 4> shape{};  // logical width, height, stroke width and shape
    std::array<float, 4> effect{}; // tint mode or inset spread, blur, inset offset
};

struct Draw
{
    Pipeline pipeline;
    std::uint32_t reference;
    LayerPixelRect scissor;
    const WebGpuImage *image;
    std::uint32_t first;
    std::uint32_t count;
};

struct RenderPass
{
    std::size_t depth;
    std::size_t first_draw;
    bool clear;
};

struct LayerScope
{
    LayerPixelRect parent_scissor;
    bool parent_convex;
    float opacity;
};

struct LayerTarget
{
    wgpu::TextureView color;
    wgpu::TextureView msaa_color;
    wgpu::TextureView stencil;
    wgpu::BindGroup binding;
};

struct ReadbackRequest
{
    // Emdawnwebgpu destroys the device when the last external device handle is dropped.
    wgpu::Instance instance;
    wgpu::Device device;
    PixelReadback result;
};

bool is_composite(Pipeline pipeline)
{
    return pipeline == Pipeline::Composite || pipeline == Pipeline::CompositeClip;
}

std::array<float, 4> repeated_radius(float radius)
{
    return {radius, radius, radius, radius};
}

color with_alpha(color base, float alpha)
{
    return color(base.rf(), base.gf(), base.bf(), alpha);
}

std::array<float, 4> source_uv(const Image &image, float x, float y, float width, float height)
{
    if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(x + width) ||
        !std::isfinite(y + height))
        throw std::invalid_argument("gCanvas WebGPU image source rectangle must be finite");
    return {x / image.get_width(), y / image.get_height(), (x + width) / image.get_width(),
            (y + height) / image.get_height()};
}

class WebGpuContext final : public Context
{
  public:
    explicit WebGpuContext(const CreateInfo &info);
    ~WebGpuContext() override;

    Backend backend() const noexcept override
    {
        return Backend::WebGPU;
    }
    void stroke_rect(float x, float y, float w, float h) override;
    void stroke_rounded_rect(float x, float y, float w, float h, float radius) override;
    void stroke_rounded_rect(float x, float y, float w, float h, float nw, float ne, float se,
                             float sw) override;
    void stroke_circle(float x, float y, float radius) override;
    void stroke_ellipse(float x, float y, float rx, float ry) override;
    void fill_rect(float x, float y, float w, float h) override;
    void fill_rounded_rect(float x, float y, float w, float h, float radius) override;
    void fill_rounded_rect(float x, float y, float w, float h, float nw, float ne, float se,
                           float sw) override;
    void fill_circle(float x, float y, float radius) override;
    void fill_ellipse(float x, float y, float rx, float ry) override;

    void draw_text(float x, float y, std::string text) override;
    void draw_text(float x, float y, std::u32string text) override;
    void draw_text(float x, float y, std::string text, const Transform &transform) override;
    void draw_text(float x, float y, std::u32string text, const Transform &transform) override;
    void draw_image(float x, float y, float w, float h, Image &image, bool tint) override;
    void draw_image(float x, float y, float w, float h, Image &image, const Transform &transform,
                    bool tint) override;
    void draw_image(float x, float y, float w, float h, Image &image, float sx, float sy, float sw,
                    float sh, bool tint) override;
    void draw_rounded_image(float x, float y, float w, float h, Image &image, float radius,
                            bool tint) override;
    void draw_rounded_image(float x, float y, float w, float h, Image &image, float nw, float ne,
                            float se, float sw, bool tint) override;
    void draw_rounded_image(float x, float y, float w, float h, Image &image, float nw, float ne,
                            float se, float sw, float sx, float sy, float source_w, float source_h,
                            bool tint) override;

    void draw_circle_shadow(float x, float y, float radius, float blur) override;
    void draw_rect_shadow(float x, float y, float w, float h, float blur) override;
    void draw_rounded_rect_shadow(float x, float y, float w, float h, float radius,
                                  float blur) override;
    void draw_rounded_rect_shadow(float x, float y, float w, float h, float nw, float ne, float se,
                                  float sw, float blur) override;

    void set_clear_color(color value) override
    {
        _clear_color = value;
    }
    void set_rect_mask(float x, float y, float w, float h) override;
    void set_convex_mask(const std::vector<vec2> &vertices) override;
    void remove_rect_mask() override;
    LayerLimits layer_limits() const noexcept override;
    void begin_layer(float opacity) override;
    void end_layer() override;
    void draw_frame() override;
    void present_frame() override
    {
        frame_texture_ = nullptr;
    }
    std::vector<std::uint8_t> read_pixels() override;
    void read_pixels_async(std::function<void(PixelReadback)> completion);
    void resize_context(int width, int height) override;
    void set_vsync(bool enabled) override;

    Image &create_image(const std::string &file_path, ImageConfig config) override;
    Image &create_image(int w, int h, int components, const unsigned char *data, std::size_t size,
                        ImageConfig config) override;
    Font &create_font(const std::string &file_path) override;
    Font &create_font(const unsigned char *data, std::size_t size) override;

  private:
    void register_image(Image *image) override;
    void register_font(Font *font) override;
    void update_image(Image *image) override
    {
        register_image(image);
    }
    void prepare() override;
    void submit_path_geometry(const detail::PathGeometry &geometry) override;
    void draw_tessellated_path_blur(const Path &path, const Paint &paint, float line_width,
                                    const ShadowKernel &kernel, float source_alpha,
                                    const Transform &transform) override;
    void draw_text_alpha_mask(float x, float y, std::u32string text, float erosion,
                              const Transform &transform) override;
    void draw_image_alpha_mask(float x, float y, float w, float h, Image &image, float erosion,
                               const Transform &transform) override;
    void draw_tessellated_path_eroded_shadow(const Path &, float, const ShadowKernel &,
                                             const Transform &) override;
    void draw_tessellated_path_inset_shadow(const Path &, float, float, float, const ShadowKernel &,
                                            float, const Transform &) override;
    void draw_text_inset_alpha_mask(float, float, std::u32string, float, float, float,
                                    const Transform &) override;
    void draw_image_inset_alpha_mask(float, float, float, float, Image &, float, float, float,
                                     const Transform &) override;
    void draw_inset_shadow(const InsetShadow &shadow) override;

    void create_pipelines(TargetAlphaMode alpha);
    void prepare_layer_targets();
    void encode_pass(const wgpu::CommandEncoder &encoder, const wgpu::TextureView &canvas,
                     RenderPass segment, std::size_t last_draw);
    void shape(float x, float y, float w, float h, std::array<float, 4> radii, color value,
               bool ellipse, float stroke, float blur = 0);
    void image_quad(float x, float y, float w, float h, Image &image, const Transform &transform,
                    std::array<float, 4> uv, float tint_mode, std::array<float, 4> radii = {});
    void text_quads(float x, float y, const std::u32string &text, const Transform &transform,
                    bool mask);
    void path_geometry(const detail::PathGeometry &geometry, float opacity);
    ImageQuad device_quad(const detail::MeshQuad &mesh) const;
    Quad make_quad(const ImageQuad &geometry, color value = color(255, 255, 255),
                   std::array<float, 4> uv = full_uv) const;
    void ensure_quad_capacity(std::size_t count) const;
    void record(Quad quad, Pipeline pipeline, std::uint32_t reference,
                const WebGpuImage *image = nullptr);
    void paint(Quad quad, const WebGpuImage *image = nullptr);
    void discard_draws() noexcept;
    LayerPixelRect full_rect() const
    {
        return {0, 0, _width, _height};
    }

    std::string selector_;
    wgpu::Instance instance_;
    wgpu::Device device_;
    wgpu::Surface surface_;
    wgpu::TextureFormat format_ = wgpu::TextureFormat::Undefined;
    wgpu::TextureView msaa_color_;
    wgpu::TextureView stencil_;
    wgpu::Texture frame_texture_;
    wgpu::BindGroupLayout textures_;
    wgpu::Limits limits_;
    wgpu::Buffer instances_;
    std::uint64_t instance_bytes_ = 0;
    using Pipelines = std::array<wgpu::RenderPipeline, static_cast<std::size_t>(Pipeline::Count)>;
    Pipelines canvas_pipelines_;
    Pipelines layer_pipelines_;
    WebGpuImage white_{1, 1, 4, white_pixel, sizeof(white_pixel), {}};
    std::vector<Quad> quads_;
    std::vector<Draw> draws_;
    std::vector<RenderPass> passes_;
    std::array<LayerScope, max_layer_depth> layers_{};
    std::vector<LayerTarget> layer_targets_;
    std::size_t layer_depth_ = 0;
    std::size_t layer_count_ = 0;
    std::size_t layer_peak_ = 0;
    LayerPixelRect scissor_{};
    bool convex_clip_ = false;
    std::weak_ptr<ReadbackRequest> pending_readback_;
};

WebGpuContext::WebGpuContext(const CreateInfo &info)
    : Context(info.metrics, info.resource_limits),
      selector_(info.canvas_selector ? info.canvas_selector : ""), instance_(info.instance),
      device_(info.device)
{
    if (!info.instance || !info.adapter || !device_ || selector_.empty())
        throw std::invalid_argument("gCanvas WebGPU requires an instance, adapter, device "
                                    "and HTML canvas selector");
    int width = 0;
    int height = 0;
    if (emscripten_get_canvas_element_size(selector_.c_str(), &width, &height) !=
        EMSCRIPTEN_RESULT_SUCCESS)
        throw std::invalid_argument("gCanvas WebGPU could not find the HTML canvas");
    if (device_.GetLimits(&limits_) != wgpu::Status::Success)
        throw std::runtime_error("gCanvas WebGPU could not query device limits");

    wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector canvas{};
    canvas.selector = selector_.c_str();
    wgpu::SurfaceDescriptor surface{};
    surface.nextInChain = &canvas;
    surface_ = info.instance.CreateSurface(&surface);
    wgpu::SurfaceCapabilities capabilities{};
    if (!surface_ ||
        surface_.GetCapabilities(info.adapter, &capabilities) != wgpu::Status::Success ||
        capabilities.formatCount == 0)
        throw std::runtime_error("gCanvas WebGPU canvas surface is unavailable");
    format_ = capabilities.formats[0];

    create_pipelines(info.target_alpha);
    register_image(&white_);
    prepare();
    resize_context(width, height);
}

WebGpuContext::~WebGpuContext()
{
    surface_.Unconfigure();
    release_owned_resources();
}

void WebGpuContext::create_pipelines(TargetAlphaMode alpha)
{
    wgpu::BindGroupLayoutEntry bindings[2]{};
    bindings[0].visibility = wgpu::ShaderStage::Fragment;
    bindings[0].texture.sampleType = wgpu::TextureSampleType::Float;
    bindings[0].texture.viewDimension = wgpu::TextureViewDimension::e2D;
    bindings[1].binding = 1;
    bindings[1].visibility = wgpu::ShaderStage::Fragment;
    bindings[1].sampler.type = wgpu::SamplerBindingType::Filtering;
    wgpu::BindGroupLayoutDescriptor bind_group{};
    bind_group.entryCount = 2;
    bind_group.entries = bindings;
    textures_ = device_.CreateBindGroupLayout(&bind_group);

    wgpu::PipelineLayoutDescriptor layout_descriptor{};
    layout_descriptor.bindGroupLayoutCount = 1;
    layout_descriptor.bindGroupLayouts = &textures_;
    const auto layout = device_.CreatePipelineLayout(&layout_descriptor);
    wgpu::ShaderSourceWGSL source{};
    source.code = canvas_shader;
    wgpu::ShaderModuleDescriptor shader_descriptor{};
    shader_descriptor.nextInChain = &source;
    const auto shader = device_.CreateShaderModule(&shader_descriptor);

    constexpr std::array<std::size_t, 7> offsets{
        offsetof(Quad, top),   offsetof(Quad, bottom), offsetof(Quad, uv),    offsetof(Quad, color),
        offsetof(Quad, radii), offsetof(Quad, shape),  offsetof(Quad, effect)};
    std::array<wgpu::VertexAttribute, offsets.size()> attributes{};
    for (std::size_t index = 0; index < attributes.size(); ++index)
    {
        attributes[index].format = wgpu::VertexFormat::Float32x4;
        attributes[index].offset = offsets[index];
        attributes[index].shaderLocation = static_cast<std::uint32_t>(index);
    }
    wgpu::VertexBufferLayout instance_layout{};
    instance_layout.arrayStride = sizeof(Quad);
    instance_layout.stepMode = wgpu::VertexStepMode::Instance;
    instance_layout.attributeCount = attributes.size();
    instance_layout.attributes = attributes.data();

    const auto create = [&](Pipelines &pipelines, wgpu::TextureFormat format,
                            TargetAlphaMode alpha_mode, Pipeline kind, std::uint32_t read_mask,
                            std::uint32_t write_mask, wgpu::StencilOperation operation) {
        const bool composite = is_composite(kind);
        wgpu::BlendState blend{};
        blend.color.srcFactor = composite ? wgpu::BlendFactor::One : wgpu::BlendFactor::SrcAlpha;
        blend.color.dstFactor = wgpu::BlendFactor::OneMinusSrcAlpha;
        blend.alpha.srcFactor = wgpu::BlendFactor::One;
        blend.alpha.dstFactor = alpha_mode == TargetAlphaMode::CanvasAdditive
                                    ? wgpu::BlendFactor::One
                                    : wgpu::BlendFactor::OneMinusSrcAlpha;
        wgpu::ColorTargetState target{};
        target.format = format;
        target.writeMask = write_mask ? wgpu::ColorWriteMask::None : wgpu::ColorWriteMask::All;
        if (!write_mask)
            target.blend = &blend;
        wgpu::FragmentState fragment{};
        fragment.module = shader;
        fragment.entryPoint =
            write_mask ? "stencil_main" : (composite ? "composite_main" : "fragment_main");
        fragment.targetCount = 1;
        fragment.targets = &target;

        wgpu::DepthStencilState stencil{};
        stencil.format = stencil_format;
        stencil.depthWriteEnabled = wgpu::OptionalBool::False;
        stencil.stencilReadMask = read_mask;
        stencil.stencilWriteMask = write_mask;
        stencil.stencilFront.compare =
            read_mask ? wgpu::CompareFunction::Equal : wgpu::CompareFunction::Always;
        stencil.stencilFront.passOp = operation;
        stencil.stencilBack = stencil.stencilFront;

        wgpu::RenderPipelineDescriptor pipeline{};
        pipeline.layout = layout;
        pipeline.vertex.module = shader;
        pipeline.vertex.entryPoint = "vertex_main";
        pipeline.vertex.bufferCount = 1;
        pipeline.vertex.buffers = &instance_layout;
        pipeline.fragment = &fragment;
        pipeline.depthStencil = &stencil;
        pipeline.multisample.count = msaa_sample_count;
        pipelines[static_cast<std::size_t>(kind)] = device_.CreateRenderPipeline(&pipeline);
    };
    const auto create_set = [&](Pipelines &pipelines, wgpu::TextureFormat format,
                                TargetAlphaMode alpha_mode) {
        using Op = wgpu::StencilOperation;
        const auto add = [&](Pipeline kind, std::uint32_t read, std::uint32_t write, Op operation) {
            create(pipelines, format, alpha_mode, kind, read, write, operation);
        };
        add(Pipeline::Paint, 0, 0, Op::Keep);
        add(Pipeline::PaintClip, clip_bit, 0, Op::Keep);
        add(Pipeline::PaintPath, path_bit, 0, Op::Keep);
        add(Pipeline::PaintPathClip, path_bit | clip_bit, 0, Op::Keep);
        add(Pipeline::InvertPath, 0, path_bit, Op::Invert);
        add(Pipeline::SetPath, 0, path_bit, Op::Replace);
        add(Pipeline::ClearPath, 0, path_bit, Op::Zero);
        add(Pipeline::WriteClip, 0, clip_bit, Op::Replace);
        add(Pipeline::Composite, 0, 0, Op::Keep);
        add(Pipeline::CompositeClip, clip_bit, 0, Op::Keep);
    };
    create_set(canvas_pipelines_, format_, alpha);
    if (format_ == layer_format && alpha == TargetAlphaMode::PremultipliedSourceOver)
        layer_pipelines_ = canvas_pipelines_;
    else if (layer_limits().max_depth != 0)
        create_set(layer_pipelines_, layer_format, TargetAlphaMode::PremultipliedSourceOver);
}

void WebGpuContext::resize_context(int width, int height)
{
    if (width <= 0 || height <= 0 ||
        static_cast<std::uint32_t>(width) > limits_.maxTextureDimension2D ||
        static_cast<std::uint32_t>(height) > limits_.maxTextureDimension2D)
        throw std::invalid_argument("gCanvas WebGPU canvas size is outside device limits");
    if (stencil_ && width == _width && height == _height)
        return;
    if (layer_count_ != 0 || (frame_texture_ && !layer_targets_.empty()))
        throw std::logic_error("Cannot resize with a recorded or open layer frame");
    wgpu::TextureDescriptor msaa_color_desc{};
    msaa_color_desc.format = format_;
    msaa_color_desc.size = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
                            1};
    msaa_color_desc.sampleCount = msaa_sample_count;
    msaa_color_desc.usage = wgpu::TextureUsage::RenderAttachment;
    auto msaa_color_view = device_.CreateTexture(&msaa_color_desc).CreateView();

    wgpu::TextureDescriptor stencil{};
    stencil.format = stencil_format;
    stencil.size = msaa_color_desc.size;
    stencil.sampleCount = msaa_sample_count;
    stencil.usage = wgpu::TextureUsage::RenderAttachment;
    auto view = device_.CreateTexture(&stencil).CreateView();
    if (emscripten_set_canvas_element_size(selector_.c_str(), width, height) !=
        EMSCRIPTEN_RESULT_SUCCESS)
        throw std::runtime_error("gCanvas WebGPU could not resize the HTML canvas");
    wgpu::SurfaceConfiguration configuration{};
    configuration.device = device_;
    configuration.format = format_;
    configuration.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
    configuration.width = stencil.size.width;
    configuration.height = stencil.size.height;
    configuration.alphaMode = wgpu::CompositeAlphaMode::Premultiplied;
    surface_.Configure(&configuration);
    msaa_color_ = std::move(msaa_color_view);
    stencil_ = std::move(view);
    frame_texture_ = nullptr;
    layer_targets_.clear();
    _width = width;
    _height = height;
    discard_draws();
}

void WebGpuContext::draw_frame()
{
    if (layer_depth_ != 0)
        throw std::logic_error("Cannot draw an unbalanced layer scope");
    if (frame_texture_)
        return;
    prepare_layer_targets();
    wgpu::SurfaceTexture target{};
    surface_.GetCurrentTexture(&target);
    if (target.status != wgpu::SurfaceGetCurrentTextureStatus::SuccessOptimal &&
        target.status != wgpu::SurfaceGetCurrentTextureStatus::SuccessSuboptimal)
        throw std::runtime_error("gCanvas WebGPU could not acquire the canvas texture");

    const auto queue = device_.GetQueue();
    if (!quads_.empty())
    {
        const auto bytes = std::uint64_t(quads_.size()) * sizeof(Quad);
        if (bytes > instance_bytes_)
        {
            wgpu::BufferDescriptor descriptor{};
            descriptor.usage = wgpu::BufferUsage::Vertex | wgpu::BufferUsage::CopyDst;
            descriptor.size = std::max(bytes, std::min(instance_bytes_ * 2, limits_.maxBufferSize));
            instances_ = device_.CreateBuffer(&descriptor);
            instance_bytes_ = descriptor.size;
        }
        queue.WriteBuffer(instances_, 0, quads_.data(), bytes);
    }

    const auto encoder = device_.CreateCommandEncoder();
    const auto canvas = target.texture.CreateView();
    RenderPass segment{0, 0, true};
    for (const auto &next : passes_)
    {
        encode_pass(encoder, canvas, segment, next.first_draw);
        segment = next;
    }
    encode_pass(encoder, canvas, segment, draws_.size());
    const auto command = encoder.Finish();
    queue.Submit(1, &command);
    frame_texture_ = std::move(target.texture);
    discard_draws();
}

void WebGpuContext::encode_pass(const wgpu::CommandEncoder &encoder,
                                const wgpu::TextureView &canvas, RenderPass segment,
                                std::size_t last_draw)
{
    if (!segment.clear && segment.first_draw == last_draw)
        return;
    const bool canvas_target = segment.depth == 0;
    const auto *layer = canvas_target ? nullptr : &layer_targets_[segment.depth - 1];
    const auto &pipelines = canvas_target ? canvas_pipelines_ : layer_pipelines_;
    wgpu::RenderPassColorAttachment color_attachment{};
    color_attachment.view = canvas_target ? msaa_color_ : layer->msaa_color;
    color_attachment.resolveTarget = canvas_target ? canvas : layer->color;
    color_attachment.loadOp = segment.clear ? wgpu::LoadOp::Clear : wgpu::LoadOp::Load;
    color_attachment.storeOp =
        passes_.empty() ? wgpu::StoreOp::Discard : wgpu::StoreOp::Store;
    color_attachment.clearValue = {0, 0, 0, 0};
    if (canvas_target && segment.clear)
    {
        const float alpha = _clear_color.af();
        color_attachment.clearValue = {_clear_color.rf() * alpha, _clear_color.gf() * alpha,
                                       _clear_color.bf() * alpha, alpha};
    }
    wgpu::RenderPassDepthStencilAttachment stencil_attachment{};
    stencil_attachment.view = canvas_target ? stencil_ : layer->stencil;
    stencil_attachment.depthClearValue = 1.0f;
    stencil_attachment.stencilLoadOp = color_attachment.loadOp;
    stencil_attachment.stencilStoreOp =
        passes_.empty() ? wgpu::StoreOp::Discard : wgpu::StoreOp::Store;
    wgpu::RenderPassDescriptor descriptor{};
    descriptor.colorAttachmentCount = 1;
    descriptor.colorAttachments = &color_attachment;
    descriptor.depthStencilAttachment = &stencil_attachment;

    const auto pass = encoder.BeginRenderPass(&descriptor);
    if (segment.first_draw != last_draw)
        pass.SetVertexBuffer(0, instances_);
    for (std::size_t index = segment.first_draw; index < last_draw; ++index)
    {
        const auto &draw = draws_[index];
        pass.SetPipeline(pipelines[static_cast<std::size_t>(draw.pipeline)]);
        pass.SetStencilReference(draw.reference);
        pass.SetScissorRect(draw.scissor.x0, draw.scissor.y0, draw.scissor.x1 - draw.scissor.x0,
                            draw.scissor.y1 - draw.scissor.y0);
        if (is_composite(draw.pipeline))
            pass.SetBindGroup(0, layer_targets_[segment.depth].binding);
        else
            pass.SetBindGroup(0, draw.image ? draw.image->binding() : white_.binding());
        pass.Draw(6, draw.count, 0, draw.first);
    }
    pass.End();
}

void WebGpuContext::discard_draws() noexcept
{
    quads_.clear();
    draws_.clear();
    passes_.clear();
    layer_depth_ = 0;
    layer_count_ = 0;
    layer_peak_ = 0;
    scissor_ = full_rect();
    convex_clip_ = false;
    reset_transient_path_resources();
}

std::vector<std::uint8_t> WebGpuContext::read_pixels()
{
    throw std::logic_error("gCanvas WebGPU does not support synchronous read_pixels()");
}

void WebGpuContext::read_pixels_async(std::function<void(PixelReadback)> completion)
{
    if (!completion)
        throw std::invalid_argument("gCanvas WebGPU readback requires a completion callback");
    if (!frame_texture_)
        throw std::logic_error("gCanvas WebGPU readback requires a submitted frame");
    if (!pending_readback_.expired())
        throw std::logic_error("gCanvas WebGPU already has a pending readback");

    constexpr std::uint64_t alignment = 256;
    const std::uint64_t row_bytes = std::uint64_t(_width) * 4;
    const auto stride = (row_bytes + alignment - 1) / alignment * alignment;
    const auto bytes = stride * _height;
    if (bytes > limits_.maxBufferSize || bytes > std::numeric_limits<std::size_t>::max() ||
        stride > std::numeric_limits<std::uint32_t>::max())
        throw std::length_error("gCanvas WebGPU readback exceeds the device buffer limit");

    auto request = std::make_shared<ReadbackRequest>();
    request->instance = instance_;
    request->device = device_;
    request->result.width = _width;
    request->result.height = _height;
    request->result.pixels.resize(static_cast<std::size_t>(row_bytes * _height));
    const bool bgra = format_ == wgpu::TextureFormat::BGRA8Unorm;

    wgpu::BufferDescriptor descriptor{};
    descriptor.size = bytes;
    descriptor.usage = wgpu::BufferUsage::CopyDst | wgpu::BufferUsage::MapRead;
    const auto buffer = device_.CreateBuffer(&descriptor);
    wgpu::TexelCopyTextureInfo source{};
    source.texture = frame_texture_;
    wgpu::TexelCopyBufferInfo destination{};
    destination.buffer = buffer;
    destination.layout.bytesPerRow = static_cast<std::uint32_t>(stride);
    destination.layout.rowsPerImage = static_cast<std::uint32_t>(_height);
    const wgpu::Extent3D extent{static_cast<std::uint32_t>(_width),
                                static_cast<std::uint32_t>(_height), 1};
    const auto encoder = device_.CreateCommandEncoder();
    encoder.CopyTextureToBuffer(&source, &destination, &extent);
    const auto command = encoder.Finish();
    device_.GetQueue().Submit(1, &command);
    pending_readback_ = request;

    buffer.MapAsync(wgpu::MapMode::Read, 0, static_cast<std::size_t>(bytes),
                    wgpu::CallbackMode::AllowSpontaneous,
                    [buffer, request = std::move(request), completion = std::move(completion), bgra,
                     row_bytes = static_cast<std::size_t>(row_bytes),
                     stride = static_cast<std::size_t>(stride)](wgpu::MapAsyncStatus status,
                                                                wgpu::StringView message) mutable {
                        auto &result = request->result;
                        const bool mapped = status == wgpu::MapAsyncStatus::Success;
                        const auto *data =
                            mapped ? static_cast<const std::uint8_t *>(buffer.GetConstMappedRange())
                                   : nullptr;
                        if (data)
                        {
                            for (int y = 0; y < result.height; ++y)
                            {
                                auto *row = result.pixels.data() + y * row_bytes;
                                std::memcpy(row, data + y * stride, row_bytes);
                                if (bgra)
                                    for (std::size_t x = 0; x < row_bytes; x += 4)
                                        std::swap(row[x], row[x + 2]);
                            }
                        }
                        else
                        {
                            result.pixels.clear();
                            result.error = std::string_view(message);
                            if (result.error.empty())
                                result.error = "gCanvas WebGPU could not map the readback buffer";
                        }
                        if (mapped)
                            buffer.Unmap();
                        auto pixels = std::move(result);
                        request.reset();
                        completion(std::move(pixels));
                    });
}

void WebGpuContext::set_vsync(bool enabled)
{
    if (!enabled)
        throw std::logic_error("gCanvas WebGPU presentation timing is browser-managed");
}

Quad WebGpuContext::make_quad(const ImageQuad &geometry, color value, std::array<float, 4> uv) const
{
    return {{geometry.top_left.get_x(), geometry.top_left.get_y(), geometry.top_right.get_x(),
             geometry.top_right.get_y()},
            {geometry.bottom_left.get_x(), geometry.bottom_left.get_y(),
             geometry.bottom_right.get_x(), geometry.bottom_right.get_y()},
            uv,
            {value.rf(), value.gf(), value.bf(), value.af()}};
}

void WebGpuContext::ensure_quad_capacity(std::size_t count) const
{
    const auto maximum = std::min<std::uint64_t>(limits_.maxBufferSize / sizeof(Quad),
                                                 std::numeric_limits<std::uint32_t>::max());
    if (count > maximum - quads_.size())
        throw std::length_error("gCanvas WebGPU instance buffer limit reached");
}

void WebGpuContext::record(Quad quad, Pipeline pipeline, std::uint32_t reference,
                           const WebGpuImage *image)
{
    if (scissor_.empty())
        return;
    ensure_quad_capacity(1);
    const auto first = static_cast<std::uint32_t>(quads_.size());
    quads_.push_back(quad);
    if (!draws_.empty() && (passes_.empty() || draws_.size() > passes_.back().first_draw))
    {
        auto &last = draws_.back();
        if (last.pipeline == pipeline && last.reference == reference && last.image == image &&
            last.scissor == scissor_)
        {
            ++last.count;
            return;
        }
    }
    try
    {
        draws_.push_back({pipeline, reference, scissor_, image, first, 1});
    }
    catch (...)
    {
        quads_.pop_back();
        throw;
    }
}

void WebGpuContext::paint(Quad quad, const WebGpuImage *image)
{
    record(quad, convex_clip_ ? Pipeline::PaintClip : Pipeline::Paint, convex_clip_ ? clip_bit : 0,
           image);
}

void WebGpuContext::set_rect_mask(float x, float y, float w, float h)
{
    scissor_ = project_rect_mask(x, y, w, h);
    convex_clip_ = false;
}

void WebGpuContext::remove_rect_mask()
{
    scissor_ = full_rect();
    convex_clip_ = false;
}

void WebGpuContext::set_convex_mask(const std::vector<vec2> &vertices)
{
    validate_convex_mask(vertices);
    if (vertices.empty())
    {
        scissor_ = {};
        convex_clip_ = false;
        return;
    }
    std::vector<vec2> projected;
    projected.reserve(vertices.size());
    for (const auto point : vertices)
        projected.push_back(make_image_quad(point.get_x(), point.get_y(), 0, 0, {}).top_left);
    ensure_quad_capacity(vertices.size() - 1);
    scissor_ = full_rect();
    record(make_quad(make_device_quad(0, 0, _width, _height)), Pipeline::WriteClip, 0);
    for (std::size_t index = 1; index + 1 < projected.size(); ++index)
        record(make_quad({projected.front(),
                          projected[index],
                          projected[index + 1],
                          projected[index + 1],
                          {}}),
               Pipeline::WriteClip, clip_bit);
    convex_clip_ = true;
}

LayerLimits WebGpuContext::layer_limits() const noexcept
{
    return {std::min(max_layer_depth, _resource_limits.max_layer_depth),
            _resource_limits.max_layers_per_frame,
            _resource_limits.max_layer_pixels,
            _resource_limits.max_layer_work_pixels,
            1,
            layer_targets_.size()};
}

void WebGpuContext::begin_layer(float opacity)
{
    if (!std::isfinite(opacity) || opacity < 0 || opacity > 1)
        throw std::invalid_argument("Layer opacity must be finite and in [0,1]");
    if (frame_texture_)
        throw std::logic_error("Layer requires an idle target");
    const auto limits = layer_limits();
    if (layer_depth_ >= limits.max_depth)
        throw std::length_error("Layer nesting depth exceeded");
    const auto peak = std::max({layer_targets_.size(), layer_peak_, layer_depth_ + 1});
    const auto budget =
        detail::check_full_layer_budget(_width, _height, peak, false, 1, layer_count_, 1,
                                        limits.max_pixels, limits.max_work_pixels);
    if (budget == detail::LayerFrameBudget::Target || budget == detail::LayerFrameBudget::Retained)
        throw std::length_error("Layer target pixel budget exceeded");
    if (layer_count_ >= limits.max_count || budget == detail::LayerFrameBudget::Work)
        throw std::length_error("Layer frame work budget exceeded");

    passes_.push_back({layer_depth_ + 1, draws_.size(), true});
    layers_[layer_depth_++] = {scissor_, convex_clip_, opacity};
    ++layer_count_;
    layer_peak_ = std::max(layer_peak_, layer_depth_);
    remove_rect_mask();
}

void WebGpuContext::end_layer()
{
    if (layer_depth_ == 0 || frame_texture_)
        throw std::logic_error("No open layer to end");
    const auto &scope = layers_[layer_depth_ - 1];
    passes_.push_back({layer_depth_ - 1, draws_.size(), false});
    const auto child_scissor = scissor_;
    const auto child_convex = convex_clip_;
    scissor_ = scope.parent_scissor;
    convex_clip_ = scope.parent_convex;
    try
    {
        if (scope.opacity > 0)
        {
            auto quad = make_quad(make_device_quad(0, 0, _width, _height));
            quad.color[3] = scope.opacity;
            record(quad, convex_clip_ ? Pipeline::CompositeClip : Pipeline::Composite,
                   convex_clip_ ? clip_bit : 0);
        }
    }
    catch (...)
    {
        scissor_ = child_scissor;
        convex_clip_ = child_convex;
        passes_.pop_back();
        throw;
    }
    --layer_depth_;
}

void WebGpuContext::prepare_layer_targets()
{
    while (layer_targets_.size() < layer_peak_)
    {
        wgpu::TextureDescriptor descriptor{};
        descriptor.size = {static_cast<std::uint32_t>(_width), static_cast<std::uint32_t>(_height),
                           1};
        descriptor.format = layer_format;
        descriptor.usage =
            wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
        auto color = device_.CreateTexture(&descriptor).CreateView();
        descriptor.sampleCount = msaa_sample_count;
        descriptor.usage = wgpu::TextureUsage::RenderAttachment;
        auto msaa_color = device_.CreateTexture(&descriptor).CreateView();
        descriptor.format = stencil_format;
        auto stencil = device_.CreateTexture(&descriptor).CreateView();

        wgpu::BindGroupEntry entries[2]{};
        entries[0].textureView = color;
        entries[1].binding = 1;
        entries[1].sampler = device_.CreateSampler();
        wgpu::BindGroupDescriptor bind_group{};
        bind_group.layout = textures_;
        bind_group.entryCount = 2;
        bind_group.entries = entries;
        layer_targets_.push_back({std::move(color), std::move(msaa_color), std::move(stencil),
                                  device_.CreateBindGroup(&bind_group)});
    }
}

Image &WebGpuContext::create_image(const std::string &file_path, ImageConfig config)
{
    auto image = std::make_unique<WebGpuImage>(file_path, config);
    register_image(image.get());
    return own_image(std::move(image));
}

Image &WebGpuContext::create_image(int w, int h, int components, const unsigned char *data,
                                   std::size_t size, ImageConfig config)
{
    auto image = std::make_unique<WebGpuImage>(w, h, components, data, size, config);
    register_image(image.get());
    return own_image(std::move(image));
}

Font &WebGpuContext::create_font(const std::string &file_path)
{
    auto font = std::make_unique<WebGpuFont>(file_path);
    register_font(font.get());
    return own_font(std::move(font));
}

Font &WebGpuContext::create_font(const unsigned char *data, std::size_t size)
{
    auto font = std::make_unique<WebGpuFont>(data, size);
    register_font(font.get());
    return own_font(std::move(font));
}

void WebGpuContext::register_image(Image *image)
{
    static_cast<WebGpuImage *>(image)->upload(device_, textures_, limits_.maxTextureDimension2D);
}

void WebGpuContext::register_font(Font *font)
{
    register_image(&font->get_image());
    static_cast<WebGpuFont *>(font)->release_uploaded_atlas();
}

void WebGpuContext::prepare()
{
    _default_font = &create_font(default_font.data(), default_font.size());
    use_default_font();
}

void WebGpuContext::shape(float x, float y, float w, float h, std::array<float, 4> radii,
                          color value, bool ellipse, float stroke, float blur)
{
    validate_shadow_radii(radii[0], radii[1], radii[2], radii[3]);
    if (!std::isfinite(blur) || blur < 0)
        throw std::invalid_argument("gCanvas WebGPU blur radius must be non-negative");
    const auto geometry = make_image_quad(x - blur, y - blur, w + 2 * blur, h + 2 * blur, {});
    if (w < 0 || h < 0)
        throw std::invalid_argument("gCanvas WebGPU shape size must be non-negative");
    if (w == 0 || h == 0)
        return;
    auto quad = make_quad(geometry, value);
    for (float &radius : radii)
        radius = std::min(radius, std::min(w, h) * 0.5f);
    quad.radii = radii;
    quad.shape = {w, h, stroke, ellipse ? 2.0f : 1.0f};
    quad.effect[1] = blur;
    paint(quad);
}

void WebGpuContext::stroke_rect(float x, float y, float w, float h)
{
    stroke_rounded_rect(x, y, w, h, 0);
}

void WebGpuContext::stroke_rounded_rect(float x, float y, float w, float h, float radius)
{
    stroke_rounded_rect(x, y, w, h, radius, radius, radius, radius);
}

void WebGpuContext::stroke_rounded_rect(float x, float y, float w, float h, float nw, float ne,
                                        float se, float sw)
{
    if (_line_width > 0)
        shape(x, y, w, h, {nw, ne, se, sw}, _stroke_color, false, _line_width);
}

void WebGpuContext::stroke_circle(float x, float y, float radius)
{
    stroke_ellipse(x, y, radius, radius);
}

void WebGpuContext::stroke_ellipse(float x, float y, float rx, float ry)
{
    if (_line_width > 0)
        shape(x - rx, y - ry, 2 * rx, 2 * ry, {}, _stroke_color, true, _line_width);
}

void WebGpuContext::fill_rect(float x, float y, float w, float h)
{
    fill_rounded_rect(x, y, w, h, 0);
}

void WebGpuContext::fill_rounded_rect(float x, float y, float w, float h, float radius)
{
    fill_rounded_rect(x, y, w, h, radius, radius, radius, radius);
}

void WebGpuContext::fill_rounded_rect(float x, float y, float w, float h, float nw, float ne,
                                      float se, float sw)
{
    shape(x, y, w, h, {nw, ne, se, sw}, _fill_color, false, 0);
}

void WebGpuContext::fill_circle(float x, float y, float radius)
{
    fill_ellipse(x, y, radius, radius);
}

void WebGpuContext::fill_ellipse(float x, float y, float rx, float ry)
{
    shape(x - rx, y - ry, 2 * rx, 2 * ry, {}, _fill_color, true, 0);
}

void WebGpuContext::draw_circle_shadow(float x, float y, float radius, float blur)
{
    shape(x - radius, y - radius, radius * 2, radius * 2, {}, _fill_color, true, 0, blur);
}

void WebGpuContext::draw_rect_shadow(float x, float y, float w, float h, float blur)
{
    draw_rounded_rect_shadow(x, y, w, h, 0, blur);
}

void WebGpuContext::draw_rounded_rect_shadow(float x, float y, float w, float h, float radius,
                                             float blur)
{
    draw_rounded_rect_shadow(x, y, w, h, radius, radius, radius, radius, blur);
}

void WebGpuContext::draw_rounded_rect_shadow(float x, float y, float w, float h, float nw, float ne,
                                             float se, float sw, float blur)
{
    shape(x, y, w, h, {nw, ne, se, sw}, _fill_color, false, 0, blur);
}

void WebGpuContext::draw_inset_shadow(const InsetShadow &shadow)
{
    auto quad = make_quad(make_image_quad(shadow.x, shadow.y, shadow.width, shadow.height, {}),
                          _fill_color);
    quad.shape = {shadow.width, shadow.height, 0, shadow.ellipse ? 4.0f : 3.0f};
    quad.radii =
        repeated_radius(std::min(shadow.radius, std::min(shadow.width, shadow.height) * 0.5f));
    quad.effect = {shadow.spread_radius, shadow.blur_radius, shadow.offset_x, shadow.offset_y};
    paint(quad);
}

void WebGpuContext::image_quad(float x, float y, float w, float h, Image &image,
                               const Transform &transform, std::array<float, 4> uv, float tint_mode,
                               std::array<float, 4> radii)
{
    validate_resource(image);
    const auto geometry = make_image_quad(x, y, w, h, transform);
    validate_shadow_radii(radii[0], radii[1], radii[2], radii[3]);
    if (w == 0 || h == 0)
        return;
    auto quad = make_quad(geometry, _fill_color, uv);
    if (std::any_of(radii.begin(), radii.end(), [](float radius) { return radius > 0; }))
    {
        for (float &radius : radii)
            radius = std::min(radius, std::min(w, h) * 0.5f);
        quad.radii = radii;
        quad.shape = {w, h, 0, 1};
    }
    quad.effect[0] = tint_mode;
    paint(quad, &static_cast<WebGpuImage &>(image));
}

void WebGpuContext::draw_image(float x, float y, float w, float h, Image &image, bool tint)
{
    draw_image(x, y, w, h, image, Transform{}, tint);
}

void WebGpuContext::draw_image(float x, float y, float w, float h, Image &image,
                               const Transform &transform, bool tint)
{
    image_quad(x, y, w, h, image, transform, full_uv, tint ? 0.0f : 1.0f);
}

void WebGpuContext::draw_image(float x, float y, float w, float h, Image &image, float sx, float sy,
                               float sw, float sh, bool tint)
{
    image_quad(x, y, w, h, image, {}, source_uv(image, sx, sy, sw, sh), tint ? 0.0f : 1.0f);
}

void WebGpuContext::draw_rounded_image(float x, float y, float w, float h, Image &image,
                                       float radius, bool tint)
{
    draw_rounded_image(x, y, w, h, image, radius, radius, radius, radius, tint);
}

void WebGpuContext::draw_rounded_image(float x, float y, float w, float h, Image &image, float nw,
                                       float ne, float se, float sw, bool tint)
{
    image_quad(x, y, w, h, image, {}, full_uv, tint ? 0.0f : 1.0f, {nw, ne, se, sw});
}

void WebGpuContext::draw_rounded_image(float x, float y, float w, float h, Image &image, float nw,
                                       float ne, float se, float sw, float sx, float sy,
                                       float source_w, float source_h, bool tint)
{
    image_quad(x, y, w, h, image, {}, source_uv(image, sx, sy, source_w, source_h),
               tint ? 0.0f : 1.0f, {nw, ne, se, sw});
}

void WebGpuContext::draw_text(float x, float y, std::string text)
{
    draw_text(x, y, detail::decode_utf8(text));
}

void WebGpuContext::draw_text(float x, float y, std::u32string text)
{
    text_quads(x, y, text, {}, false);
}

void WebGpuContext::draw_text(float x, float y, std::string text, const Transform &transform)
{
    text_quads(x, y, detail::decode_utf8(text), transform, false);
}

void WebGpuContext::draw_text(float x, float y, std::u32string text, const Transform &transform)
{
    text_quads(x, y, text, transform, false);
}

void WebGpuContext::text_quads(float x, float y, const std::u32string &text,
                               const Transform &transform, bool mask)
{
    validate_transform(transform);
    auto &font = _font ? *_font : get_default_font();
    font.ensure_glyphs(text);
    auto &atlas = static_cast<WebGpuImage &>(font.get_image());
    if (font.has_dirty_atlas())
    {
        font.sync_atlas_image_pixels();
        atlas.upload();
        font.clear_dirty_atlas();
    }
    const float msdf_px_range = font.msdf_px_range();
    detail::visit_glyph_placements(
        font.get_characters(), font.get_line_height(), _font_size, x, y, text,
        [&](const character &glyph, float left, float top, float width, float height) {
            const float uv_w =
                glyph.atlas_size.get_x() > 0.0f ? glyph.atlas_size.get_x() : glyph.size.get_x();
            const float uv_h =
                glyph.atlas_size.get_y() > 0.0f ? glyph.atlas_size.get_y() : glyph.size.get_y();
            const auto uv = source_uv(atlas, glyph.origin.get_x(), glyph.origin.get_y(), uv_w, uv_h);
            auto quad =
                make_quad(make_image_quad(left, top, width, height, transform), _fill_color, uv);
            if (!glyph.has_color && msdf_px_range > 0.0f)
            {
                quad.effect[0] = 3.0f;
                quad.effect[1] = msdf_px_range;
            }
            else
            {
                quad.effect[0] = !mask && glyph.has_color ? 1.0f : 2.0f;
            }
            paint(quad, &atlas);
        });
}

Context::ImageQuad WebGpuContext::device_quad(const detail::MeshQuad &mesh) const
{
    const auto project = [&](std::size_t index) {
        const auto point = mesh.vertices[index];
        return vec2(point.x / _width * 2 - 1, point.y / _height * 2 - 1);
    };
    return {project(0), project(1), project(2), project(3), {}};
}

void WebGpuContext::path_geometry(const detail::PathGeometry &geometry, float opacity)
{
    if (geometry.mask_quads.empty() || scissor_.empty())
        return;
    ensure_quad_capacity(geometry.mask_quads.size() + 2);
    Image *image = geometry.paint_image;
    if (geometry.raster_paint.type() != Paint::Type::None)
    {
        image = &acquire_cached_path_paint_texture(
            geometry.raster_paint, vec2(geometry.raster_minimum.x, geometry.raster_minimum.y),
            vec2(geometry.raster_maximum.x, geometry.raster_maximum.y));
    }
    else if (!geometry.paint_pixels.empty())
    {
        image = &acquire_path_paint_texture(geometry.paint_pixels);
    }
    const auto pipeline = geometry.mask_mode == detail::PathMaskMode::EvenOdd ? Pipeline::InvertPath
                                                                              : Pipeline::SetPath;
    for (const auto &mask : geometry.mask_quads)
        record(make_quad(device_quad(mask)), pipeline, path_bit);
    const auto fill = with_alpha(geometry.solid_color, geometry.solid_color.af() * opacity);
    record(make_quad(device_quad(geometry.paint_quad), fill,
                     {geometry.paint_uv_min.x, geometry.paint_uv_min.y, geometry.paint_uv_max.x,
                      geometry.paint_uv_max.y}),
           convex_clip_ ? Pipeline::PaintPathClip : Pipeline::PaintPath,
           path_bit | (convex_clip_ ? clip_bit : 0), static_cast<WebGpuImage *>(image));
    const auto bounds = make_device_quad(geometry.mask_minimum.x, geometry.mask_minimum.y,
                                         geometry.mask_maximum.x - geometry.mask_minimum.x,
                                         geometry.mask_maximum.y - geometry.mask_minimum.y);
    record(make_quad(bounds), Pipeline::ClearPath, 0);
}

void WebGpuContext::submit_path_geometry(const detail::PathGeometry &geometry)
{
    path_geometry(geometry, 1);
}

void WebGpuContext::draw_tessellated_path_blur(const Path &path, const Paint &paint_value,
                                               float line_width, const ShadowKernel &kernel,
                                               float source_alpha, const Transform &transform)
{
    if (source_alpha <= 0 || scissor_.empty())
        return;
    const auto geometry = prepare_path_geometry(path, paint_value, line_width, transform,
                                                available_path_mesh_quads());
    if (geometry.mask_quads.empty())
        return;
    if (geometry.mask_quads.size() + 1 > _resource_limits.max_blur_commands / kernel.count)
        throw std::length_error("gCanvas WebGPU path blur command limit reached");
    ensure_quad_capacity((geometry.mask_quads.size() + 2) * kernel.count);
    auto shifted = geometry;
    for (std::size_t index = 0; index < kernel.count; ++index)
    {
        const auto &sample = kernel.samples[index];
        const float dx = sample.x * _metrics.scale_x * _metrics.dpi_scale;
        const float dy = sample.y * _metrics.scale_y * _metrics.dpi_scale;
        const auto shift = [&](detail::MeshPoint point) {
            return detail::MeshPoint{point.x + dx, point.y + dy};
        };
        const auto shift_mesh = [&](const detail::MeshQuad &input, detail::MeshQuad &output) {
            std::transform(input.vertices.begin(), input.vertices.end(), output.vertices.begin(),
                           shift);
        };
        for (std::size_t quad = 0; quad < geometry.mask_quads.size(); ++quad)
            shift_mesh(geometry.mask_quads[quad], shifted.mask_quads[quad]);
        shift_mesh(geometry.paint_quad, shifted.paint_quad);
        shifted.mask_minimum = shift(geometry.mask_minimum);
        shifted.mask_maximum = shift(geometry.mask_maximum);
        path_geometry(shifted, sample.alpha / source_alpha);
    }
}

void WebGpuContext::draw_text_alpha_mask(float x, float y, std::u32string text, float erosion,
                                         const Transform &transform)
{
    if (erosion > 0)
        throw std::logic_error("gCanvas WebGPU does not support eroded text shadows");
    text_quads(x, y, text, transform, true);
}

void WebGpuContext::draw_image_alpha_mask(float x, float y, float w, float h, Image &image,
                                          float erosion, const Transform &transform)
{
    if (erosion > 0)
        throw std::logic_error("gCanvas WebGPU does not support eroded image shadows");
    image_quad(x, y, w, h, image, transform, full_uv, 2);
}

void WebGpuContext::draw_tessellated_path_eroded_shadow(const Path &, float, const ShadowKernel &,
                                                        const Transform &)
{
    throw std::logic_error("gCanvas WebGPU does not support eroded path shadows");
}

void WebGpuContext::draw_tessellated_path_inset_shadow(const Path &, float, float, float,
                                                       const ShadowKernel &, float,
                                                       const Transform &)
{
    throw std::logic_error("gCanvas WebGPU does not support inset path shadows");
}

void WebGpuContext::draw_text_inset_alpha_mask(float, float, std::u32string, float, float, float,
                                               const Transform &)
{
    throw std::logic_error("gCanvas WebGPU does not support inset text shadows");
}

void WebGpuContext::draw_image_inset_alpha_mask(float, float, float, float, Image &, float, float,
                                                float, const Transform &)
{
    throw std::logic_error("gCanvas WebGPU does not support inset image shadows");
}
} // namespace

std::unique_ptr<Context> create_context(const CreateInfo &info)
{
    return std::make_unique<WebGpuContext>(info);
}

void read_pixels_async(Context &context, std::function<void(PixelReadback)> completion)
{
    auto *webgpu_canvas = dynamic_cast<WebGpuContext *>(&context);
    if (!webgpu_canvas)
        throw std::invalid_argument("Browser readback requires a gCanvas WebGPU context");
    webgpu_canvas->read_pixels_async(std::move(completion));
}
} // namespace gcanvas::webgpu
