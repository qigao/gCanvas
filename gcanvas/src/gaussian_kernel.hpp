#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace gcanvas::detail
{

// Host-side semantic kernel for the offline Gaussian17 asset. The shader
// always samples the full bounded footprint. Radius controls nonzero weights,
// not the work/halo reservation. No target or resource ownership here.
inline constexpr int kGaussian17MaxRadius = 8;
using Gaussian17Weights = std::array<float, kGaussian17MaxRadius + 1>;

// Physical-pixel radius and sigma. Reject invalid source values before
// publication. Radius zero is identity; sigma still obeys the same domain.
inline bool make_gaussian17_weights(int radius, double sigma,
                                    Gaussian17Weights& output) noexcept
{
    if (radius < 0 || radius > kGaussian17MaxRadius ||
        !std::isfinite(sigma) || sigma < 0.25 || sigma > 8.0)
        return false;

    std::array<double, kGaussian17MaxRadius + 1> raw{};
    raw[0] = 1.0;
    double total = raw[0];
    for (int i = 1; i <= radius; ++i)
    {
        const double x = static_cast<double>(i) / sigma;
        raw[static_cast<std::size_t>(i)] = std::exp(-0.5 * x * x);
        total += 2.0 * raw[static_cast<std::size_t>(i)];
    }
    Gaussian17Weights candidate{};
    for (int i = 0; i <= radius; ++i)
        candidate[static_cast<std::size_t>(i)] =
            static_cast<float>(raw[static_cast<std::size_t>(i)] / total);
    output = candidate;
    return true;
}

} // namespace gcanvas::detail
