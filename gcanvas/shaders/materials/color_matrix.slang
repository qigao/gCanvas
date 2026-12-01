import gcanvas_parameters;

[shader("fragment")]
float4 fragmentMain(float2 uv : TEXCOORD0) : SV_Target0
{
    float4 sampled = sourceImage.Sample(sourceSampler, uv);
    return saturate(mul(materialParams.matrix, sampled) + materialParams.bias);
}
