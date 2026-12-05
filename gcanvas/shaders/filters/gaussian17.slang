import gcanvas_parameters;

// Same associated-alpha contract as Gaussian5, with a bounded physical
// footprint of eight texels per axis. Zero weights do not reduce the
// declared worst-case sampling/work budget.
float4 sampleTransparent(float2 uv)
{
    float4 rgba = sourceImage.SampleLevel(sourceSampler, uv, 0.0);
    bool inside = all(uv >= float2(0.0, 0.0)) && all(uv < float2(1.0, 1.0));
    return inside ? rgba : float4(0.0, 0.0, 0.0, 0.0);
}

[shader("fragment")]
float4 fragmentMain(float2 uv : TEXCOORD0) : SV_Target0
{
    float2 d = materialParams.texel_step;
    float4 a = materialParams.weights_1_4;
    float4 b = materialParams.weights_5_8;
    return sampleTransparent(uv) * materialParams.center_weight
         + (sampleTransparent(uv - d) + sampleTransparent(uv + d)) * a.x
         + (sampleTransparent(uv - 2.0 * d) + sampleTransparent(uv + 2.0 * d)) * a.y
         + (sampleTransparent(uv - 3.0 * d) + sampleTransparent(uv + 3.0 * d)) * a.z
         + (sampleTransparent(uv - 4.0 * d) + sampleTransparent(uv + 4.0 * d)) * a.w
         + (sampleTransparent(uv - 5.0 * d) + sampleTransparent(uv + 5.0 * d)) * b.x
         + (sampleTransparent(uv - 6.0 * d) + sampleTransparent(uv + 6.0 * d)) * b.y
         + (sampleTransparent(uv - 7.0 * d) + sampleTransparent(uv + 7.0 * d)) * b.z
         + (sampleTransparent(uv - 8.0 * d) + sampleTransparent(uv + 8.0 * d)) * b.w;
}
