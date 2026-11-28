/* Small math shims for the mda ports.  VIBE has no libc math: exp() becomes
 * vd_exp2(), and a cosine is a quarter-turn-shifted vd_sin(). */
#ifndef MDA_MATH_H
#define MDA_MATH_H

#include "vibe_dsp.h"

#define MDA_LOG2E 1.4426950408889634f
#define MDA_LN2   0.6931471805599453f
#define MDA_TAU   6.283185307179586f

static inline float mda_exp(float x) { return vd_exp2(x * MDA_LOG2E); }
static inline float mda_cos_turns(float phase) { return vd_sin(phase + 0.25f); }
static inline float mda_decay_coef(float rate, float sr)
{
  return vd_exp2(-rate / (sr * MDA_LN2));
}
static inline float mda_wrap_pm1(float x)
{
  while (x > 1.0f) x -= 2.0f;
  while (x < -1.0f) x += 2.0f;
  return x;
}
/* floor() for the small signed values used by the mda patches. */
static inline float mda_floor(float x)
{
  int i = (int)x;
  return (float)(i - (x < (float)i ? 1 : 0));
}
static inline float mda_pow10(float x) { return vd_pow(10.0f, x); }

#endif /* MDA_MATH_H */
