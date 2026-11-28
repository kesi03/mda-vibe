/* mda subSynth, ported from mdaSubSynth.cpp by Paul Kellett (MIT license).
 *
 * A stereo effect rather than a voice: low-pass tracking of the input drives a
 * saturating/subharmonic generator (distort, divide, invert or keyed sine),
 * then a second low-pass and a dry/wet mix. All state is fixed and audio-flow
 * only; vd_* replaces pow/sin and the host rate replaces 44100.
 *
 * SPDX-License-Identifier: Apache-2.0 (port); original DSP MIT, see
 * LICENSE-MDA.txt.
 */
#include "mda_engine.h"
#include "mda_math.h"

static mda_sub_ctrl CURRENT;
static float SUB_SR = 48000.0f;
static float filt1, filt2, filt3, filt4, filti, filto;
static float thr, rls, dry, wet, dvd, phs, osc, env, phi, dphi;
static int typ;

static void update(const mda_sub_ctrl *p)
{
  dvd = 1.0f;
  phs = 1.0f;
  osc = 0.0f;
  typ = (int)(3.5f * vd_clamp(p->type, 0.0f, 1.0f));
  if (typ > 3) typ = 3;
  filti = (typ == 3) ? 0.018f : vd_pow(10.0f, -3.0f + 2.0f * p->tune);
  filto = 1.0f - filti;
  wet = vd_clamp(p->level, 0.0f, 1.0f);
  dry = vd_clamp(p->dry, 0.0f, 1.0f);
  thr = vd_pow(10.0f, -3.0f + 3.0f * p->thresh);
  rls = 1.0f - vd_pow(10.0f, -2.0f - 3.0f * p->release);
  dphi = 0.456159f * vd_pow(10.0f, -2.5f + 1.5f * p->tune);
}

void mda_sub_init(float sr)
{
  SUB_SR = sr > 1000.0f ? sr : 48000.0f;
  mda_sub_reset();
}

void mda_sub_reset(void)
{
  filt1 = filt2 = filt3 = filt4 = 0.0f;
  filti = filto = 0.0f;
  thr = 0.001f;
  rls = 0.9f;
  dry = 1.0f;
  wet = 0.0f;
  dvd = 1.0f;
  phs = 1.0f;
  osc = 0.0f;
  env = 0.0f;
  phi = 0.0f;
  dphi = 0.0f;
  typ = 0;
  update(&CURRENT);
}

void mda_sub_set_ctrl(const mda_sub_ctrl *c)
{
  if (!c) return;
  CURRENT = *c;
  update(&CURRENT);
}

void mda_sub_note_on(int note, int vel) { (void)note; (void)vel; }
void mda_sub_note_off(int note) { (void)note; }
void mda_sub_all_off(void)
{
  filt1 = filt2 = filt3 = filt4 = 0.0f;
  env = 0.0f;
  dvd = 1.0f;
  phs = 1.0f;
}

int mda_sub_voices(void) { return 0; }

void mda_sub_render(float *out_l, float *out_r, int n, const mda_sub_ctrl *c)
{
  int i;
  float a, b, f1, f2, f3, f4, fi, fo, th, rl, dv, ph, en, phii, dp, sub;

  if (c) { CURRENT = *c; update(&CURRENT); }
  if (!out_l || !out_r || n <= 0) return;

  f1 = filt1; f2 = filt2; f3 = filt3; f4 = filt4;
  fi = filti; fo = filto; th = thr; rl = rls;
  dv = dvd; ph = phs; en = env; phii = phi; dp = dphi;

  for (i = 0; i < n; i++) {
    a = out_l[i];
    b = out_r[i];

    f1 = fo * f1 + fi * (a + b);
    f2 = fo * f2 + fi * f1;

    sub = f2 > th ? 1.0f : (f2 < -th ? -1.0f : 0.0f);
    if (sub * dv < 0.0f) {
      dv = -dv;
      if (dv < 0.0f) ph = -ph;
    }

    if (typ == 1) sub = ph * sub;
    else if (typ == 2) sub = ph * f2 * 2.0f;
    else if (typ == 3) {
      if (f2 > th) en = 1.0f;
      else en *= rl;
      sub = en * vd_sin(phii * (1.0f / VD_TAU));
      phii += dp;
      if (phii >= VD_TAU) phii -= VD_TAU;
    }

    f3 = fo * f3 + fi * sub;
    f4 = fo * f4 + fi * f3;
    out_l[i] = a * dry + f4 * wet;
    out_r[i] = b * dry + f4 * wet;
  }

  filt1 = vd_absf(f1) < 1.0e-10f ? 0.0f : f1;
  filt2 = vd_absf(f2) < 1.0e-10f ? 0.0f : f2;
  filt3 = vd_absf(f3) < 1.0e-10f ? 0.0f : f3;
  filt4 = vd_absf(f4) < 1.0e-10f ? 0.0f : f4;
  dvd = dv; phs = ph; osc = 0.0f; env = en; phi = phii;
}
