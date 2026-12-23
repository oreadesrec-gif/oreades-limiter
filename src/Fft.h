#pragma once
#include <vector>

namespace limiter
{
/** Out-of-place complex FFT (Stockham, radix 4 with one radix-2 pass when needed).
    Power-of-two sizes, split real/imaginary, no scaling. */
class Fft
{
public:
    explicit Fft (int size);
    int size() const noexcept { return n; }

    /** In place from the caller's point of view; uses internal scratch, so not thread-safe. */
    void forward (float* re, float* im) noexcept;
    /** Unscaled inverse: forward then inverse multiplies by size(). */
    void inverse (float* re, float* im) noexcept { forward (im, re); }

private:
    int n;
    std::vector<float> cosTable, sinTable, scratchRe, scratchIm;
};
}
