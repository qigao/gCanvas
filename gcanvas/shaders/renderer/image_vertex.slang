// Renderer-owned geometry ABI: the existing uniform_rect is eight float4 slots.
// Material authors only provide fragments; both renderer storage variants keep
// the same source/crop UV and quad interpolation contract.
struct RendererRecord
{
    float4 color;
    float4 vertices0;
    float4 vertices1;
    float4 radii;
    float4 draw;
    float4 uvs;
    float4 stroke;
    float4 effects;
};

#if GCANVAS_RENDERER_VULKAN
[[vk::binding(0, 0)]] StructuredBuffer<RendererRecord> rendererRecords;
#else
[[vk::binding(0, 0)]] ConstantBuffer<RendererRecord> rendererRecord;
#endif

struct ImageVertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

[shader("vertex")]
ImageVertexOutput vertexMain(uint vertexId : SV_VulkanVertexID,
                            uint instanceId : SV_VulkanInstanceID)
{
#if GCANVAS_RENDERER_VULKAN
    RendererRecord record = rendererRecords[instanceId];
#else
    RendererRecord record = rendererRecord;
#endif
    // The renderer's index buffer is {0, 1, 2, 1, 3, 2}.
    float2 corner = float2(vertexId & 1U, (vertexId >> 1U) & 1U);
    float2 top = lerp(record.vertices0.xy, record.vertices0.zw, corner.x);
    float2 bottom = lerp(record.vertices1.xy, record.vertices1.zw, corner.x);
    float2 position = lerp(top, bottom, corner.y);
#if !GCANVAS_RENDERER_VULKAN
    position.y = -position.y;
#endif
    ImageVertexOutput output;
    output.position = float4(position, 0.0, 1.0);
    output.uv = lerp(record.uvs.xy, record.uvs.zw, corner);
    return output;
}
