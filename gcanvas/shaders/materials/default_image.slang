import gcanvas_parameters;

[shader("fragment")]
float4 fragmentMain(float2 uv : TEXCOORD0) : SV_Target0
{
    return sourceImage.Sample(sourceSampler, uv) * materialParams.tint;
}
