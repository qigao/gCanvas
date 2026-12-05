import gcanvas_parameters;

// Pixel centers, nearest single-level sampling, physical one-texel axis
// step. Associated RGBA is filtered without unassociation or blending.
float4 sampleTransparent(float2 uv)
{
    float4 rgba = sourceImage.SampleLevel(sourceSampler, uv, 0.0);
    bool inside = all(uv >= float2(0.0, 0.0)) && all(uv < float2(1.0, 1.0));
    return inside ? rgba : float4(0.0, 0.0, 0.0, 0.0);
}

[shader("fragment")]
float4 fragmentMain(float2 uv : TEXCOORD0) : SV_Target0
{
    // Discrete Gaussian sigma 1 pixel, truncated at radius 2. Do not
    // renormalize the weights at transparent source boundaries.
    float2 d = materialParams.texel_step;
    return sampleTransparent(uv) * 0.4026199469
         + (sampleTransparent(uv - d) + sampleTransparent(uv + d)) * 0.2442013420
         + (sampleTransparent(uv - 2.0 * d) + sampleTransparent(uv + 2.0 * d)) * 0.0544886845;
}
