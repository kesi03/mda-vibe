/* mda Vocoder for the VIBE rack.  Port of Paul Kellett's mdaVocoder.cpp:
 * 8/16-band second-order resonator bank, half-rate envelope analysis and HF
 * through path.  No heap, no libc maths, no host calls in the audio flow.
 *
 * DSP: Copyright (c) 1999-2000 Paul Kellett, MIT license.
 * Port and VIBE integration: Apache-2.0. See LICENSE-MDA.txt.
 */
#include "mda_fx.h"
#include "mda_math.h"

#define VOC_NBANDS 16

typedef struct {
  float gain, thru, high;
  float fzip, kout;
  int kval, nbnd;
  float f[VOC_NBANDS][13];
} voc_state;

static voc_state vs;
static float vp[8];
static float voc_sr = 48000.0f;

static const float *voc_band_freqs(int bands)
{
  static const float f8[8] = { 0.0f, 3000.0f, 2200.0f, 1500.0f,
                               1080.0f, 700.0f, 390.0f, 190.0f };
  static const float f16[16] = { 0.0f, 5000.0f, 4000.0f, 3250.0f,
                                 2750.0f, 2300.0f, 2000.0f, 1750.0f,
                                 1500.0f, 1250.0f, 1000.0f, 750.0f,
                                 540.0f, 350.0f, 195.0f, 95.0f };
  return bands == 8 ? f8 : f16;
}

static void voc_recompute(float sr)
{
  const float *freqs;
  const int nb = vp[7] < 0.5f ? 8 : VOC_NBANDS;
  float rr, sh, w, rate0, band_rr;
  int i;

  vs.nbnd = nb;
  vs.gain = mda_pow10(2.0f * vp[1] - 3.0f * vp[5] - 2.0f);
  vs.thru = mda_pow10(0.5f + 2.0f * vp[1]);
  vs.high = vp[3] * vp[3] * vp[3] * vs.thru;
  vs.thru *= vp[2] * vp[2] * vp[2];

  freqs = voc_band_freqs(nb);
  if (vp[4] < 0.05f) {
    for (i = 0; i < nb; i++) vs.f[i][12] = 0.0f;
  } else {
    rate0 = mda_pow10(-1.7f - 2.7f * vp[4]);
    band_rr = 0.022f / (float)nb;
    for (i = 1; i < nb; i++) {
      float r = 0.025f - band_rr * (float)i;
      vs.f[i][12] = r < rate0 ? r : rate0;
    }
    vs.f[0][12] = 0.5f * rate0;
  }

  rr = 1.0f - mda_pow10(-1.0f - 1.2f * vp[5]);
  if (rr < 0.0f) rr = 0.0f;
  if (rr > 0.99f) rr = 0.99f;
  sh = vd_exp2(3.0f * vp[6] - 1.0f);

  for (i = 1; i < nb; i++) {
    float fc = freqs[i] * sh;
    /* th = acos(2*rr*cos(w)/(1+rr*rr)); a0 = 2*rr*cos(th).  The identity
     * below avoids an acos() import while giving the same coefficient. */
    w = MDA_TAU * fc / sr;
    vs.f[i][0] = 4.0f * rr * rr * vd_sin(w * (1.0f / MDA_TAU) + 0.25f) / (1.0f + rr * rr);
    vs.f[i][1] = -rr * rr;
    fc *= 0.96f;
    w = MDA_TAU * fc / sr;
    vs.f[i][2] = 4.0f * rr * rr * vd_sin(w * (1.0f / MDA_TAU) + 0.25f) / (1.0f + rr * rr);
  }
}

void mda_vocoder_init(float sample_rate)
{
  voc_sr = sample_rate > 1000.0f ? sample_rate : 48000.0f;
  vp[0] = 0.33f;
  vp[1] = 0.50f;
  vp[2] = 0.40f;
  vp[3] = 0.40f;
  vp[4] = 0.16f;
  vp[5] = 0.55f;
  vp[6] = 0.6667f;
  vp[7] = 0.33f;
  voc_recompute(voc_sr);
  mda_vocoder_reset();
}

void mda_vocoder_reset(void)
{
  int i, j;
  for (i = 0; i < VOC_NBANDS; i++)
    for (j = 3; j < 13; j++) vs.f[i][j] = 0.0f;
  vs.kout = 0.0f;
  vs.kval = 0;
  vs.fzip = 0.0f;
}

void mda_vocoder_set_ctrl(const mda_fx_ctrl *c)
{
  if (!c) return;
  vp[0] = c->voc_in > 0.5f ? 1.0f : 0.0f;   /* input choice is made in the rack */
  vp[1] = vd_clamp(c->voc_out, 0.0f, 1.0f);
  vp[2] = vd_clamp(c->voc_hi_thru, 0.0f, 1.0f);
  vp[3] = vd_clamp(c->voc_hi_band, 0.0f, 1.0f);
  vp[4] = vd_clamp(c->voc_env, 0.0f, 1.0f);
  vp[5] = vd_clamp(c->voc_q, 0.0f, 1.0f);
  vp[6] = vd_clamp(c->voc_mid_freq, 0.0f, 1.0f);
  vp[7] = vd_clamp(c->voc_quality, 0.0f, 1.0f);
  voc_recompute(voc_sr);
}

void mda_vocoder_process(const float *mod, const float *car,
                         float *l, float *r, int n, const mda_fx_ctrl *c)
{
  float a, b, o, aa, bb, oo, tmp;
  float g, ht, hh;
  int i, k, nb;

  if (!mod || !car || !l || !r || n <= 0) return;
  if (c) mda_vocoder_set_ctrl(c);
  g = vs.gain;
  ht = vs.thru;
  hh = vs.high;
  k = vs.kval;
  nb = vs.nbnd;
  oo = vs.kout;

  for (i = 0; i < n; i++) {
    a = mod[i];
    b = car[i];

    tmp = a - vs.f[0][7];
    vs.f[0][7] = a;
    a = tmp;
    if (tmp < 0.0f) tmp = -tmp;
    vs.f[0][11] -= vs.f[0][12] * (vs.f[0][11] - tmp);
    o = vs.f[0][11] * (ht * a + hh * (b - vs.f[0][3]));
    vs.f[0][3] = b;

    if (++k & 1) {
      oo = 0.0f;
      aa = a + vs.f[0][9] - vs.f[0][8] - vs.f[0][8];
      vs.f[0][9] = vs.f[0][8];
      vs.f[0][8] = a;
      bb = b + vs.f[0][5] - vs.f[0][4] - vs.f[0][4];
      vs.f[0][5] = vs.f[0][4];
      vs.f[0][4] = b;

      for (int band = 1; band < nb; band++) {
        tmp = vs.f[band][0] * vs.f[band][3] + vs.f[band][1] * vs.f[band][4] + bb;
        vs.f[band][4] = vs.f[band][3];
        vs.f[band][3] = tmp;
        tmp += vs.f[band][2] * vs.f[band][5] + vs.f[band][1] * vs.f[band][6];
        vs.f[band][6] = vs.f[band][5];
        vs.f[band][5] = tmp;

        tmp = vs.f[band][0] * vs.f[band][7] + vs.f[band][1] * vs.f[band][8] + aa;
        vs.f[band][8] = vs.f[band][7];
        vs.f[band][7] = tmp;
        tmp += vs.f[band][2] * vs.f[band][9] + vs.f[band][1] * vs.f[band][10];
        vs.f[band][10] = vs.f[band][9];
        vs.f[band][9] = tmp;

        if (tmp < 0.0f) tmp = -tmp;
        vs.f[band][11] -= vs.f[band][12] * (vs.f[band][11] - tmp);
        oo += vs.f[band][5] * vs.f[band][11];
      }
    }
    o += oo * g;
    l[i] = o;
    r[i] = o;
  }

  vs.kout = oo;
  vs.kval = k & 1;
  if (vd_absf(vs.f[0][11]) < 1.0e-10f) vs.f[0][11] = 0.0f;
  for (i = 1; i < nb; i++) {
    if (vd_absf(vs.f[i][3]) < 1.0e-10f || vd_absf(vs.f[i][7]) < 1.0e-10f) {
      for (k = 3; k < 12; k++) vs.f[i][k] = 0.0f;
    }
  }
  if (vd_absf(o) > 10.0f) mda_vocoder_reset();
}
