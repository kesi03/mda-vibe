/* mda ePiano, ported from mdaEPiano.cpp by Paul Kellett (MIT license).
 *
 * The 422,418-sample ROM, 33 keygroups, integer step playback, three samples
 * per velocity, overdrive, treble shelf and panning/tremolo LFO are preserved.
 * The original constructor's loop crossfades are already baked into
 * mda_epiano_data.c. VIBE's host rate replaces 44100 and vd_* replaces libc.
 *
 * SPDX-License-Identifier: Apache-2.0 (port); original DSP MIT, see
 * LICENSE-MDA.txt.
 */
#include <stdint.h>
#include "mda_engine.h"
#include "mda_math.h"

#define MDA_EPIANO_VOICES 32
#define MDA_EPIANO_SILENCE 0.0001f
#define MDA_EPIANO_SAMPLES 422418

extern const int16_t mda_epiano_samples[MDA_EPIANO_SAMPLES];

typedef struct {
  int root, high, pos, end, loop;
} mda_ekeygroup;

typedef struct {
  int delta, frac, pos, end, loop;
  float env, dec;
  float f0, f1, ff;
  float outl, outr;
  int note;
} mda_evoice;

static const mda_ekeygroup EGRP[34] = {
  { 36,  39,      0,   8476, 4400 }, { 0, 0,   8477,  16248, 4903 },
  { 0, 0,      16249,  34565, 6398 }, { 43, 45, 34566,  41384, 3938 },
  { 0, 0,      41385,  45760, 1633 }, { 0, 0,  45761,  65211, 5245 },
  { 48, 51,    65212,  72897, 2937 }, { 0, 0,  72898,  78626, 2203 },
  { 0, 0,      78627, 100387, 6368 }, { 55, 57,100388, 116297,10452 },
  { 0, 0,     116298, 127661, 5217 }, { 0, 0, 127662, 144113, 3099 },
  { 60, 63,   144114, 152863, 4284 }, { 0, 0, 152864, 173107, 3916 },
  { 0, 0,     173108, 192734, 2937 }, { 67, 69,192735, 204598, 4732 },
  { 0, 0,     204599, 218995, 4733 }, { 0, 0, 218996, 233801, 2285 },
  { 72, 75,   233802, 248011, 4098 }, { 0, 0, 248012, 265287, 4099 },
  { 0, 0,     265288, 282255, 3609 }, { 79, 81,282256, 293776, 2446 },
  { 0, 0,     293777, 312566, 6278 }, { 0, 0, 312567, 330200, 2283 },
  { 84, 87,   330201, 348889, 2689 }, { 0, 0, 348890, 365675, 4370 },
  { 0, 0,     365676, 383661, 5225 }, { 91, 93,383662, 393372, 2811 },
  { 0, 0,     383662, 393372, 2811 }, { 0, 0, 393373, 406045, 4522 },
  { 96,999,   406046, 414486, 2306 }, { 0, 0, 406046, 414486, 2306 },
  { 0, 0,     414487, 422408, 2169 }
};

static mda_evoice VOICE[MDA_EPIANO_VOICES];
static mda_epiano_ctrl CURRENT;
static float EPI_SR = 48000.0f, IFS = 1.0f / 48000.0f;
static float size_f, treb, tfrq, lmod, rmod, dlfo, velsens;
static float width, fine, random_tune, overdrive, volume = 0.2f;
static float lfo0, lfo1, tl, tr;
static int poly, size_i, sustain;
static volatile int sus_cmd, mod_x1000, vol_x1000;

static int poly_of(float p)
{
  int n = 1 + (int)(31.9f * vd_clamp(p, 0.0f, 1.0f));
  return n < 1 ? 1 : (n > MDA_EPIANO_VOICES ? MDA_EPIANO_VOICES : n);
}

static void update(const mda_epiano_ctrl *p)
{
  float mod = p->modulation + p->modulation - 1.0f;
  IFS = 1.0f / EPI_SR;
  size_i = (int)(12.0f * p->hardness - 6.0f);
  size_f = (float)size_i;
  treb = 4.0f * p->treble * p->treble - 1.0f;
  tfrq = 1.0f - mda_exp(-IFS * (p->treble > 0.5f ? 14000.0f : 5000.0f));
  rmod = mod;
  lmod = mod;
  if (p->modulation < 0.5f) rmod = -rmod;
  dlfo = 6.283f * IFS * mda_exp(6.22f * p->lfo_rate - 2.61f);
  velsens = 1.0f + p->vel_sens + p->vel_sens;
  if (p->vel_sens < 0.25f) velsens -= 0.75f - 3.0f * p->vel_sens;
  width = 0.03f * p->stereo;
  poly = poly_of(p->poly);
  fine = p->fine - 0.5f;
  random_tune = 0.077f * p->random * p->random;
  overdrive = 1.8f * p->drive;
  {
    int v = __atomic_load_n(&vol_x1000, __ATOMIC_ACQUIRE);
    if (v > 0) volume = (float)v * 0.001f;
    else volume = 0.2f;
  }
  {
    int m = __atomic_load_n(&mod_x1000, __ATOMIC_ACQUIRE);
    if (m > 50) {
      float w = (float)m * 0.0000078f;
      lmod = w;
      rmod = p->modulation < 0.5f ? -w : w;
    }
  }
  {
    int s = __atomic_load_n(&sus_cmd, __ATOMIC_ACQUIRE) ? 1 : 0;
    if (sustain && !s) mda_epiano_note_off(128);
    sustain = s;
  }
}

void mda_epiano_init(float sr)
{
  int i;
  EPI_SR = sr > 1000.0f ? sr : 48000.0f;
  IFS = 1.0f / EPI_SR;
  for (i = 0; i < MDA_EPIANO_VOICES; i++) {
    VOICE[i].env = 0.0f;
    VOICE[i].dec = 0.99f;
    VOICE[i].note = -1;
    VOICE[i].pos = 0;
    VOICE[i].end = 0;
    VOICE[i].loop = 1;
  }
  lfo0 = 0.0f;
  lfo1 = 1.0f;
  tl = tr = 0.0f;
  sustain = 0;
  __atomic_store_n(&sus_cmd, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&mod_x1000, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&vol_x1000, 0, __ATOMIC_RELEASE);
}

void mda_epiano_reset(void)
{
  mda_epiano_init(EPI_SR);
}

void mda_epiano_set_ctrl(const mda_epiano_ctrl *c)
{
  if (!c) return;
  CURRENT = *c;
  update(&CURRENT);
}

void mda_epiano_set_sustain(int on)
{
  __atomic_store_n(&sus_cmd, on ? 1 : 0, __ATOMIC_RELEASE);
}

void mda_epiano_set_cc(int cc, int val)
{
  if (cc == 1)
    __atomic_store_n(&mod_x1000, (int)(vd_clamp((float)val, 0.0f, 127.0f) * 1000.0f), __ATOMIC_RELEASE);
  else if (cc == 7)
    __atomic_store_n(&vol_x1000, (int)(0.00002f * (float)val * (float)val * 1000.0f), __ATOMIC_RELEASE);
  else if (cc == 64 || cc == 66)
    mda_epiano_set_sustain(val >= 64);
}

void mda_epiano_all_off(void)
{
  int i;
  for (i = 0; i < MDA_EPIANO_VOICES; i++) {
    if (VOICE[i].env > MDA_EPIANO_SILENCE) VOICE[i].dec = 0.99f;
    VOICE[i].note = -1;
  }
  sustain = 0;
  __atomic_store_n(&sus_cmd, 0, __ATOMIC_RELEASE);
  tl = tr = 0.0f;
}

void mda_epiano_note_off(int note)
{
  int i;
  for (i = 0; i < MDA_EPIANO_VOICES; i++) {
    if (VOICE[i].note != note || VOICE[i].env <= MDA_EPIANO_SILENCE) continue;
    if (!sustain) {
      float r = mda_exp(6.0f + 0.01f * (float)note - 5.0f * CURRENT.release);
      VOICE[i].dec = mda_decay_coef(r, EPI_SR);
      VOICE[i].note = -1;
    } else {
      VOICE[i].note = 128;
    }
  }
}

void mda_epiano_note_on(int note, int vel)
{
  mda_evoice *v;
  int i, k = 0, group, vl = 0, count = 0;
  float l, d, pn, outr;

  if (vel <= 0) { mda_epiano_note_off(note); return; }
  note = vd_clamp(note, 0, 127);

  {
    float quiet = 99.0f;
    for (i = 0; i < MDA_EPIANO_VOICES; i++) {
      if (VOICE[i].env > MDA_EPIANO_SILENCE) count++;
      if (VOICE[i].env < quiet) { quiet = VOICE[i].env; vl = i; }
    }
  }
  if (count < poly) {
    for (i = 0; i < MDA_EPIANO_VOICES; i++)
      if (VOICE[i].env <= MDA_EPIANO_SILENCE) { vl = i; break; }
  }
  v = &VOICE[vl];
  v->f0 = v->f1 = 0.0f;

  k = (note - 60) * (note - 60);
  /* mdaEPiano keeps its stretch term at zero: parameter 11 is overdrive.
   * The ROM groups and 32 kHz playback rate carry the pitch here. */
  l = fine + random_tune * ((float)(k % 13) - 6.5f);
  group = 0;
  while (group < 32 && (float)note > (float)EGRP[group].high + size_f) group += 3;
  l += (float)(note - EGRP[group].root);
  l = 32000.0f * IFS * mda_exp(0.05776226505f * l);
  v->delta = (int)(65536.0f * l);
  v->frac = 0;

  if (vel > 48) group++;
  if (vel > 80) group++;
  if (group > 32) group = 32;
  v->pos = EGRP[group].pos;
  v->end = EGRP[group].end - 1;
  v->loop = EGRP[group].loop;

  v->env = (3.0f + 2.0f * velsens) * vd_pow(0.0078f * (float)vel, velsens);
  if (note > 60) v->env *= mda_exp(0.01f * (60.0f - (float)note));

  l = 50.0f + CURRENT.modulation * CURRENT.modulation * 160.0f;
  if (l < 55.0f + 0.4f * (float)note) l = 55.0f + 0.4f * (float)note;
  if (l > 210.0f) l = 210.0f;
  v->ff = l * l * IFS;

  v->note = note;
  pn = vd_clamp((float)note, 12.0f, 108.0f);
  outr = volume + volume * width * (pn - 60.0f);
  v->outr = outr;
  v->outl = volume + volume - outr;

  d = (float)(note < 44 ? 44 : note);
  v->dec = mda_decay_coef(mda_exp(-1.0f + 0.03f * d - 2.0f * CURRENT.decay), EPI_SR);
}

int mda_epiano_voices(void)
{
  int i, n = 0;
  for (i = 0; i < MDA_EPIANO_VOICES; i++)
    if (VOICE[i].env > MDA_EPIANO_SILENCE) n++;
  return n;
}

void mda_epiano_render(float *out_l, float *out_r, int n, const mda_epiano_ctrl *c)
{
  int i, v;
  float lmod_now, rmod_now;

  if (c) { CURRENT = *c; update(&CURRENT); }
  lmod_now = lmod;
  rmod_now = rmod;

  for (i = 0; i < n; i++) {
    float l = 0.0f, r = 0.0f;
    for (v = 0; v < MDA_EPIANO_VOICES; v++) {
      mda_evoice *vo = &VOICE[v];
      float a, b, frac, x, s;
      if (vo->env <= MDA_EPIANO_SILENCE) continue;
      vo->frac += vo->delta;
      vo->pos += vo->frac >> 16;
      vo->frac &= 0xFFFF;
      if (vo->pos > vo->end) vo->pos -= vo->loop;
      a = (float)mda_epiano_samples[vo->pos];
      b = (float)mda_epiano_samples[vo->pos + 1];
      frac = (float)vo->frac * (1.0f / 65536.0f);
      s = a + (b - a) * frac;
      x = vo->env * s * (1.0f / 32768.0f);
      vo->env *= vo->dec;
      if (x > 0.0f) {
        x -= overdrive * x * x;
        if (x < -vo->env) x = -vo->env;
      }
      l += vo->outl * x;
      r += vo->outr * x;
    }

    tl += tfrq * (l - tl);
    tr += tfrq * (r - tr);
    l += treb * (l - tl);
    r += treb * (r - tr);

    lfo0 += dlfo * lfo1;
    lfo1 -= dlfo * lfo0;
    l += l * lmod_now * lfo1;
    r += r * rmod_now * lfo1;

    if (vd_absf(l) < 1.0e-9f) l = 0.0f;
    if (vd_absf(r) < 1.0e-9f) r = 0.0f;
    out_l[i] = l;
    out_r[i] = r;
  }

  if (vd_absf(tl) < 1.0e-10f) tl = 0.0f;
  if (vd_absf(tr) < 1.0e-10f) tr = 0.0f;
}
