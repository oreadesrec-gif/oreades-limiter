#include "Fft.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace limiter
{
Fft::Fft (int size) : n (size), cosTable ((size_t) size), sinTable ((size_t) size),
                      scratchRe ((size_t) size), scratchIm ((size_t) size)
{
    const double step = -2.0 * 3.14159265358979323846 / size;
    for (int i = 0; i < size; ++i)
    {
        cosTable[(size_t) i] = (float) std::cos (step * i);
        sinTable[(size_t) i] = (float) std::sin (step * i);
    }
}

void Fft::forward (float* re, float* im) noexcept
{
    float *xr = re, *xi = im, *yr = scratchRe.data(), *yi = scratchIm.data();
    int len = n, stride = 1;

    while (len >= 4)
    {
        const int q = len / 4;
        for (int p = 0; p < q; ++p)
        {
            const int t = p * stride;
            const float c1 = cosTable[(size_t) t],       s1 = sinTable[(size_t) t];
            const float c2 = cosTable[(size_t) (2 * t)], s2 = sinTable[(size_t) (2 * t)];
            const float c3 = cosTable[(size_t) (3 * t)], s3 = sinTable[(size_t) (3 * t)];
            const float *__restrict ar = xr + stride * p, *__restrict ai = xi + stride * p;
            const float *__restrict br = ar + stride * q, *__restrict bi = ai + stride * q;
            const float *__restrict cr = br + stride * q, *__restrict ci = bi + stride * q;
            const float *__restrict dr = cr + stride * q, *__restrict di = ci + stride * q;
            float *__restrict o0r = yr + stride * 4 * p, *__restrict o0i = yi + stride * 4 * p;
            float *__restrict o1r = o0r + stride, *__restrict o1i = o0i + stride;
            float *__restrict o2r = o1r + stride, *__restrict o2i = o1i + stride;
            float *__restrict o3r = o2r + stride, *__restrict o3i = o2i + stride;

            for (int k = 0; k < stride; ++k)
            {
                const float sacR = ar[k] + cr[k], sacI = ai[k] + ci[k];
                const float dacR = ar[k] - cr[k], dacI = ai[k] - ci[k];
                const float sbdR = br[k] + dr[k], sbdI = bi[k] + di[k];
                const float jR = bi[k] - di[k],   jI = dr[k] - br[k];   // -i (b - d)
                o0r[k] = sacR + sbdR;
                o0i[k] = sacI + sbdI;
                const float uR = dacR + jR, uI = dacI + jI;
                const float vR = sacR - sbdR, vI = sacI - sbdI;
                const float wR = dacR - jR, wI = dacI - jI;
                o1r[k] = uR * c1 - uI * s1;  o1i[k] = uR * s1 + uI * c1;
                o2r[k] = vR * c2 - vI * s2;  o2i[k] = vR * s2 + vI * c2;
                o3r[k] = wR * c3 - wI * s3;  o3i[k] = wR * s3 + wI * c3;
            }
        }
        std::swap (xr, yr);
        std::swap (xi, yi);
        len /= 4;
        stride *= 4;
    }

    if (len == 2)
    {
        for (int k = 0; k < stride; ++k)
        {
            const float ar = xr[k], ai = xi[k], br = xr[k + stride], bi = xi[k + stride];
            yr[k] = ar + br;          yi[k] = ai + bi;
            yr[k + stride] = ar - br; yi[k + stride] = ai - bi;
        }
        std::swap (xr, yr);
        std::swap (xi, yi);
    }

    if (xr != re)
    {
        std::copy (xr, xr + n, re);
        std::copy (xi, xi + n, im);
    }
}
}
