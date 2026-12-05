#pragma once

#include <cstddef>
#include <cstdint>

namespace gcanvas
{

// The bounded semantic ABI selection, shared with the private pass lowering.
enum class LayerFilterAbi : std::uint8_t { Gaussian5, Gaussian17 };
inline constexpr std::size_t kMaxLayerEffectStages = 4U;

// Physical surface-space half-open bounds (top-left origin).
struct LayerPixelRect
{
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;

    constexpr bool valid() const noexcept { return x0 <= x1 && y0 <= y1; }
    constexpr bool empty() const noexcept { return x0 == x1 || y0 == y1; }
};

constexpr bool operator==(LayerPixelRect a, LayerPixelRect b) noexcept
{
    return a.x0 == b.x0 && a.y0 == b.y0 && a.x1 == b.x1 && a.y1 == b.y1;
}


#if defined(GCANVAS_ENABLE_SHADER_RUNTIME)
class ShaderAsset;

// Synchronous enqueue input, not a retained pointer. Asset must live through
// the call; Context pins its immutable identity and copies parameters.
// Gaussian5 requires radius=0/sigma=1 placeholders (its kernel is fixed).
struct LayerEffectStage
{
    LayerFilterAbi abi = LayerFilterAbi::Gaussian5;
    const ShaderAsset* asset = nullptr;
    int radius = 0;
    double sigma = 1.0;
};
#endif

} // namespace gcanvas
