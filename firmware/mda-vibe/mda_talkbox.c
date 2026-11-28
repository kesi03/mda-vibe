/* mda Talkbox for the VIBE rack.  Port of Paul Kellett's mdaTalkBox.cpp:
 * 50%-overlap Hanning analysis, autocorrelation LPC and a lattice vocoder,
 * all in fixed arrays.  No heap, no libc maths, no host calls in audio.
 *
 * DSP: Copyright (c) 1999-2000 Paul Kellett, MIT license.
 * Port and VIBE integration: Apache-2.0. See LICENSE-MDA.txt.
 */
#include "mda_fx.h"
#include "mda_math.h"

#define TB_BUF_MAX 1600
#define TB_ORD_MAX 50

static float tb_buf0[TB_BUF_MAX], tb_buf1[TB_BUF_MAX];
static float tb_window[TB_BUF_MAX];
static float tb_car0[TB_BUF_MAX], tb_car1[TB_BUF_MAX];

static float tb_sr = 48000.0f;
static float tb_emphasis, tb_fx;
static float tb_wet, tb_dry;
static int tb_K, tb_N, tb_O, tb_pos;
static float tb_d0, tb_d1, tb_d2, tb_d3, tb_d4;
static float tb_u0, tb_u1, tb_u2, tb_u3, tb_u4;
static float tb_param[4];

static void tb_durbin(const float *r, int p, float *k, float *g)
{
  float a[TB_ORD_MAX], at[TB_ORD_MAX];
  float e = r[0];
  int i, j;

  for (i = 0; i <= p; i++) a[i] = at[i] = 0.0f;
  for (i = 1; i <= p; i++) {
    k[i] = -r[i];
    for (j = 1; j < i; j++) {
      at[j] = a[j];
      k[i] -= a[j] * r[i - j];
    }
    if (vd_absf(e) < 1.0e-20f) { e = 0.0f; break; }
    k[i] /= e;
    a[i] = k[i];
    for (j = 1; j < i; j++) a[j] = at[j] + k[i] * at[i - j];
    e *= 1.0f - k[i] * k[i];
  }
  if (e < 1.0e-20f) e = 0.0f;
  *g = vd_sqrt(e);
}

static void tb_lpc(float *buf, const float *car, int n, int o)
{
  float z[TB_ORD_MAX], r[TB_ORD_MAX], k[TB_ORD_MAX], g, x;
  int i, j, nn = n;

  for (j = 0; j <= o; j++, nn--) {
    z[j] = r[j] = 0.0f;
    for (i = 0; i < nn; i++) r[j] += buf[i] * buf[i + j];
  }
  r[0] *= 1.001f;
  if (r[0] < 0.00001f) {
    for (i = 0; i < n; i++) buf[i] = 0.0f;
    return;
  }

  tb_durbin(r, o, k, &g);
  for (i = 0; i <= o; i++) {
    if (k[i] > 0.995f) k[i] = 0.995f;
    else if (k[i] < -0.995f) k[i] = -0.995f;
  }

  for (i = 0; i < n; i++) {
    x = g * car[i];
    for (j = o; j > 0; j--) {
      x -= k[j] * z[j - 1];
      z[j] = z[j - 1] + k[j] * x;
    }
    buf[i] = z[0] = x;
  }
}

static void tb_recompute(void)
{
  int n, i;
  float fs = tb_sr;

  if (fs < 8000.0f) fs = 8000.0f;
  if (fs > 96000.0f) fs = 96000.0f;

  n = (int)(0.01633f * fs);
  if (n > TB_BUF_MAX) n = TB_BUF_MAX;
  if (n < 32) n = 32;

  tb_O = (int)((0.0001f + 0.0004f * tb_param[3]) * fs);
  if (tb_O < 1) tb_O = 1;
  if (tb_O >= TB_ORD_MAX) tb_O = TB_ORD_MAX - 1;

  if (n != tb_N) {
    float dp = MDA_TAU / (float)n, p = 0.0f;
    tb_N = n;
    for (i = 0; i < n; i++) {
      tb_window[i] = 0.5f - 0.5f * vd_sin(p * (1.0f / MDA_TAU) + 0.25f);
      p += dp;
    }
  }

  tb_wet = 0.5f * tb_param[0] * tb_param[0];
  tb_dry = 2.0f * tb_param[1] * tb_param[1];
}

void mda_talkbox_init(float sample_rate)
{
  tb_sr = sample_rate > 1000.0f ? sample_rate : 48000.0f;
  tb_param[0] = 0.5f;
  tb_param[1] = 0.0f;
  tb_param[2] = 0.0f;
  tb_param[3] = 1.0f;
  tb_N = 1;                         /* force the window calculation */
  tb_recompute();
  mda_talkbox_reset();
}

void mda_talkbox_reset(void)
{
  int i;
  tb_pos = tb_K = 0;
  tb_emphasis = 0.0f;
  tb_fx = 0.0f;
  tb_d0 = tb_d1 = tb_d2 = tb_d3 = tb_d4 = 0.0f;
  tb_u0 = tb_u1 = tb_u2 = tb_u3 = tb_u4 = 0.0f;
  for (i = 0; i < TB_BUF_MAX; i++) {
    tb_buf0[i] = 0.0f;
    tb_buf1[i] = 0.0f;
    tb_car0[i] = 0.0f;
    tb_car1[i] = 0.0f;
  }
}

void mda_talkbox_set_ctrl(const mda_fx_ctrl *c)
{
  if (!c) return;
  tb_param[0] = vd_clamp(c->talk_wet, 0.0f, 1.0f);
  tb_param[1] = vd_clamp(c->talk_dry, 0.0f, 1.0f);
  tb_param[2] = c->talk_swap > 0.5f ? 1.0f : 0.0f;  /* source chosen in rack */
  tb_param[3] = vd_clamp(c->talk_quality, 0.0f, 1.0f);
  tb_recompute();
}

static float tb_flush(float v)
{
  return vd_absf(v) < 1.0e-10f ? 0.0f : v;
}

void mda_talkbox_process(const float *mod, const float *car,
                         float *l, float *r, int n, const mda_fx_ctrl *c)
{
  int p0, p1;
  float e, w, o, x, dr, fx;
  float p, q;
  const float h0 = 0.3f, h1 = 0.77f;
  int i;

  if (!mod || !car || !l || !r || n <= 0) return;
  if (c) mda_talkbox_set_ctrl(c);
  p0 = tb_pos;
  p1 = (tb_pos + tb_N / 2) % tb_N;
  e = tb_emphasis;
  fx = tb_fx;

  for (i = 0; i < n; i++) {
    o = mod[i];
    x = car[i];
    dr = o;

    p = tb_d0 + h0 * x;
    tb_d0 = tb_d1;
    tb_d1 = x - h0 * p;
    q = tb_d2 + h1 * tb_d4;
    tb_d2 = tb_d3;
    tb_d3 = tb_d4 - h1 * q;
    tb_d4 = x;
    x = p + q;

    if (tb_K++) {
      tb_K = 0;
      tb_car0[p0] = tb_car1[p1] = x;
      x = o - e;
      e = o;                            /* 6 dB/oct pre-emphasis */

      w = tb_window[p0];
      fx = tb_buf0[p0] * w;
      tb_buf0[p0] = x * w;
      if (++p0 >= tb_N) { tb_lpc(tb_buf0, tb_car0, tb_N, tb_O); p0 = 0; }

      w = 1.0f - w;
      fx += tb_buf1[p1] * w;
      tb_buf1[p1] = x * w;
      if (++p1 >= tb_N) { tb_lpc(tb_buf1, tb_car1, tb_N, tb_O); p1 = 0; }
    }

    p = tb_u0 + h0 * fx;
    tb_u0 = tb_u1;
    tb_u1 = fx - h0 * p;
    q = tb_u2 + h1 * tb_u4;
    tb_u2 = tb_u3;
    tb_u3 = tb_u4 - h1 * q;
    tb_u4 = fx;
    x = p + q;

    o = tb_wet * x + tb_dry * dr;
    l[i] = o;
    r[i] = o;
  }

  tb_emphasis = e;
  tb_pos = p0;
  tb_fx = fx;
  tb_d0 = tb_flush(tb_d0);
  tb_d1 = tb_flush(tb_d1);
  tb_d2 = tb_flush(tb_d2);
  tb_d3 = tb_flush(tb_d3);
  tb_u0 = tb_flush(tb_u0);
  tb_u1 = tb_flush(tb_u1);
  tb_u2 = tb_flush(tb_u2);
  tb_u3 = tb_flush(tb_u3);
  tb_fx = tb_flush(tb_fx);
}
