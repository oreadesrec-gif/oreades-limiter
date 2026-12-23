#pragma once
#include <algorithm>
#include <vector>

namespace limiter
{
/** Circular buffer written twice, so any window can be read in one piece. */
struct Ring
{
    std::vector<float> data;
    int size = 0;
    void prepare (int s) { size = s; data.assign ((size_t) s * 2, 0.0f); }
    void clear() noexcept { std::fill (data.begin(), data.end(), 0.0f); }
    void write (int pos, float v) noexcept { data[(size_t) pos] = data[(size_t) (pos + size)] = v; }
    /** Points at the sample written `age` samples ago (0 = just now), with at least `age` valid after it. */
    const float* at (int pos, int age) const noexcept { int p = pos - age; if (p < 0) p += size; return data.data() + p; }
};
}
