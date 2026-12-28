// The sharpen-only filter of AMD FidelityFX Contrast Adaptive Sharpening 1.20190610, rewritten for vectors, with
// the options CAS_BETTER_DIAGONALS and CAS_GO_SLOWER.
//
// Copyright (c) 2017-2019 Advanced Micro Devices, Inc. All rights reserved.
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
// documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
// rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to
// permit persons to whom the Software is furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or substantial portions of
// the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO
// THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
// CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
// IN THE SOFTWARE.

// Neighbours in linear light from 0 to 1:
//   a b c
//   d e f
//   g h i
// peak is the weight of b, d, f and h where the contrast allows the most sharpening, from 0 to -1/5
vec3 casFilter(vec3 a, vec3 b, vec3 c, vec3 d, vec3 e, vec3 f, vec3 g, vec3 h, vec3 i, float peak) {
  // Soft minimum and maximum, twice as large as they are
  vec3 mn = min(min(min(d, e), min(f, b)), h);
  mn += min(min(mn, min(a, c)), min(g, i));

  vec3 mx = max(max(max(d, e), max(f, b)), h);
  mx += max(max(mx, max(a, c)), max(g, i));

  // Distance to the signal's limits against the maximum: strong edges are sharpened less
  vec3 amp = clamp(min(mn, 2.0 - mx) / max(mx, 1.0e-5), 0.0, 1.0);

  // As in CAS, green alone sets the weight
  float w = sqrt(amp.g) * peak;

  return clamp(((b + d + f + h) * w + e) / (1.0 + 4.0 * w), 0.0, 1.0);
}
