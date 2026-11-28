/* mda DX10, ported from mdaDX10.cpp by Paul Kellett (MIT license).
 *
 * The two-operator sine FM voice, fifth-order waveshaper, modal envelopes,
 * velocity/key tracking, vibrato and all 32 factory programs are preserved.
 * Only the host plumbing changed: the host sample rate sets the tuning and
 * envelope coefficients, and vd_* replaces sin/cos/exp/floor.
 *
 * SPDX-License-Identifier: Apache-2.0 (port); original DSP MIT, see
 * LICENSE-MDA.txt.
 */
#include "mda_engine.h"
#include "mda_math.h"

#define MDA_DX_VOICES 8
#define MDA_DX_SILENCE 0.0003f

typedef struct {
  float env, dmod, mod0, mod1;
  float menv, mlev, mdec;
  float car, dcar, cenv, catt, cdec;
  int note;
} mda_dxvoice;

static mda_dxvoice VOICE[MDA_DX_VOICES];
static mda_dx_ctrl CURRENT;
static float DX_SR = 48000.0f;
static float tune, ratio, depth, dept2, catt, cdec, crel, mdec, mrel;
static float dlfo, rich, modmix, lfo0, lfo1, MW, vibrato;
static int K, sustain;
static volatile int dx_sus_cmd, dx_off_cmd, dx_mw_x1e7, dx_vol_x1e6, dx_pb_x1e4;

static void update(const mda_dx_ctrl *p)
{
  float ifs = 1.0f / DX_SR;
  int rati, ratf_case, octave = (int)(p->octave * 6.9f);

  tune = 8.175798915644f * ifs * vd_pow(2.0f, (float)(octave - 2));
  rati = (int)(40.1f * p->ratio_coarse * p->ratio_coarse);
  if (p->ratio_fine < 0.5f) {
    ratio = 1.570796326795f * ((float)rati + 0.2f * p->ratio_fine * p->ratio_fine);
  } else {
    ratf_case = (int)(8.9f * p->ratio_fine);
    switch (ratf_case) {
      case 4: ratio = 1.570796326795f * ((float)rati + 0.25f); break;
      case 5: ratio = 1.570796326795f * ((float)rati + 0.33333333f); break;
      case 6: ratio = 1.570796326795f * ((float)rati + 0.50f); break;
      case 7: ratio = 1.570796326795f * ((float)rati + 0.66666667f); break;
      default: ratio = 1.570796326795f * ((float)rati + 0.75f); break;
    }
  }

  depth = 0.0002f * p->mod_att * p->mod_att;
  dept2 = 0.0002f * p->mod_sus * p->mod_sus;
  vibrato = 0.001f * p->vibrato * p->vibrato;
  catt = 1.0f - mda_decay_coef(mda_exp(8.0f - 8.0f * p->att), DX_SR);
  cdec = p->dec > 0.98f ? 1.0f : mda_decay_coef(mda_exp(5.0f - 8.0f * p->dec), DX_SR);
  crel = mda_decay_coef(mda_exp(5.0f - 5.0f * p->rel), DX_SR);
  mdec = 1.0f - mda_decay_coef(mda_exp(6.0f - 7.0f * p->mod_dec), DX_SR);
  mrel = 1.0f - mda_decay_coef(mda_exp(5.0f - 8.0f * p->mod_rel), DX_SR);
  rich = 0.50f - 3.0f * p->richness * p->richness;
  modmix = 0.25f * p->through * p->through;
  dlfo = 628.3f * ifs * 25.0f * p->lfo_rate * p->lfo_rate;
}

void mda_dx_init(float sr)
{
  int i;
  DX_SR = sr > 1000.0f ? sr : 48000.0f;
  for (i = 0; i < MDA_DX_VOICES; i++) {
    VOICE[i].env = VOICE[i].cenv = 0.0f;
    VOICE[i].cdec = 0.99f;
    VOICE[i].note = -1;
    VOICE[i].car = VOICE[i].mod0 = VOICE[i].mod1 = 0.0f;
    VOICE[i].menv = VOICE[i].mlev = 0.0f;
  }
  lfo0 = 0.0f;
  lfo1 = 1.0f;
  MW = 0.0f;
  K = 0;
  sustain = 0;
  __atomic_store_n(&dx_sus_cmd, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&dx_off_cmd, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&dx_mw_x1e7, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&dx_vol_x1e6, 3500, __ATOMIC_RELEASE);
  __atomic_store_n(&dx_pb_x1e4, 10000, __ATOMIC_RELEASE);
  update(&CURRENT);
}

void mda_dx_reset(void)
{
  mda_dx_init(DX_SR);
}

void mda_dx_set_ctrl(const mda_dx_ctrl *c)
{
  if (!c) return;
  CURRENT = *c;
  update(&CURRENT);
}

void mda_dx_set_sustain(int on)
{
  __atomic_store_n(&dx_sus_cmd, on ? 1 : 0, __ATOMIC_RELEASE);
}

void mda_dx_pitch_bend(int value)
{
  float v = (float)value - 8192.0f;
  float bend = v >= 0.0f ? 1.0f + 0.000014951f * v : 1.0f + 0.000013318f * v;
  __atomic_store_n(&dx_pb_x1e4, (int)(bend * 10000.0f), __ATOMIC_RELEASE);
}

void mda_dx_set_cc(int cc, int val)
{
  if (cc == 1)
    __atomic_store_n(&dx_mw_x1e7, (int)(0.00000005f * (float)val * (float)val * 10000000.0f), __ATOMIC_RELEASE);
  else if (cc == 7)
    __atomic_store_n(&dx_vol_x1e6, (int)(0.00000035f * (float)val * (float)val * 1000000.0f), __ATOMIC_RELEASE);
  else if (cc == 64 || cc == 66)
    mda_dx_set_sustain(val >= 64);
  else if (cc > 0x7A) {
    /* The control flow only posts an atomic command: VOICE belongs to audio. */
    __atomic_store_n(&dx_off_cmd, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&dx_sus_cmd, 0, __ATOMIC_RELEASE);
  }
}

void mda_dx_all_off(void)
{
  int i;
  for (i = 0; i < MDA_DX_VOICES; i++) {
    VOICE[i].env = VOICE[i].cenv = 0.0f;
    VOICE[i].menv = VOICE[i].mlev = 0.0f;
    VOICE[i].cdec = 0.99f;
    VOICE[i].note = -1;
  }
  sustain = 0;
  __atomic_store_n(&dx_sus_cmd, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&dx_off_cmd, 0, __ATOMIC_RELEASE);
}

void mda_dx_note_off(int note)
{
  int i;
  for (i = 0; i < MDA_DX_VOICES; i++) {
    if (VOICE[i].note != note || VOICE[i].env <= MDA_DX_SILENCE) continue;
    if (!sustain) {
      VOICE[i].cdec = crel;
      VOICE[i].env = VOICE[i].cenv;
      VOICE[i].catt = 1.0f;
      VOICE[i].mlev = 0.0f;
      VOICE[i].mdec = mrel;
      VOICE[i].note = -1;
    } else {
      VOICE[i].note = 128;
    }
  }
}

void mda_dx_note_on(int note, int vel)
{
  mda_dxvoice *v;
  float l, bend, volume;
  int i, vl = 0;
  float quiet = 1.0f;

  if (vel <= 0) { mda_dx_note_off(note); return; }
  note = vd_clamp(note, 0, 127);
  for (i = 0; i < MDA_DX_VOICES; i++)
    if (VOICE[i].env < quiet) { quiet = VOICE[i].env; vl = i; }
  v = &VOICE[vl];

  l = mda_exp(0.05776226505f * ((float)note + CURRENT.fine + CURRENT.fine - 1.0f));
  bend = (float)__atomic_load_n(&dx_pb_x1e4, __ATOMIC_ACQUIRE) * 0.0001f;
  v->note = note;
  v->car = 0.0f;
  v->dcar = tune * bend * l;

  if (l > 50.0f) l = 50.0f;
  l *= 64.0f + CURRENT.vel_sens * ((float)vel - 64.0f);
  v->menv = depth * l;
  v->mlev = dept2 * l;
  v->mdec = mdec;

  v->dmod = ratio * v->dcar;
  v->mod0 = 0.0f;
  v->mod1 = vd_sin(v->dmod * (1.0f / VD_TAU));
  v->dmod = 2.0f * vd_sin(v->dmod * (1.0f / VD_TAU) + 0.25f);

  volume = (float)__atomic_load_n(&dx_vol_x1e6, __ATOMIC_ACQUIRE) * 0.000001f;
  v->env = (1.5f - CURRENT.richness) * volume * ((float)vel + 10.0f);
  v->catt = catt;
  v->cenv = 0.0f;
  v->cdec = cdec;

}

int mda_dx_voices(void)
{
  int i, n = 0;
  for (i = 0; i < MDA_DX_VOICES; i++)
    if (VOICE[i].env > MDA_DX_SILENCE) n++;
  return n;
}

void mda_dx_render(float *out_l, float *out_r, int n, const mda_dx_ctrl *c)
{
  int i, v, k;
  float mw, o, e, x, ml;
  int sus = __atomic_load_n(&dx_sus_cmd, __ATOMIC_ACQUIRE) ? 1 : 0;

  if (__atomic_exchange_n(&dx_off_cmd, 0, __ATOMIC_ACQ_REL)) {
    for (i = 0; i < MDA_DX_VOICES; i++) VOICE[i].cdec = 0.99f;
    sus = 0;
  }
  if (c) { CURRENT = *c; update(&CURRENT); }
  if (sustain && !sus) mda_dx_note_off(128);
  sustain = sus;

  k = K;
  mw = MW;
  ml = (float)__atomic_load_n(&dx_mw_x1e7, __ATOMIC_ACQUIRE) * 0.0000001f +
       vibrato;

  for (i = 0; i < n; i++) {
    o = 0.0f;
    if (--k < 0) {
      lfo0 += dlfo * lfo1;
      lfo1 -= dlfo * lfo0;
      mw = lfo1 * ml;
      k = 100;
    }
    for (v = 0; v < MDA_DX_VOICES; v++) {
      mda_dxvoice *vo = &VOICE[v];
      e = vo->env;
      if (e <= MDA_DX_SILENCE) continue;
      vo->env = e * vo->cdec;
      vo->cenv += vo->catt * (e - vo->cenv);

      x = vo->dmod * vo->mod0 - vo->mod1;
      vo->mod1 = vo->mod0;
      vo->mod0 = x;
      vo->menv += vo->mdec * (vo->mlev - vo->menv);

      x = vo->car + vo->dcar + x * vo->menv + mw;
      x = mda_wrap_pm1(x);
      vo->car = x;
      o += vo->cenv * (modmix * vo->mod1 +
                       (x + x * x * x * (rich * x * x - 1.0f - rich)));
    }
    if (vd_absf(o) < 1.0e-9f) o = 0.0f;
    out_l[i] = o;
    out_r[i] = o;
  }

  for (v = 0; v < MDA_DX_VOICES; v++) {
    if (VOICE[v].env < MDA_DX_SILENCE) VOICE[v].env = VOICE[v].cenv = 0.0f;
    if (VOICE[v].menv < MDA_DX_SILENCE) VOICE[v].menv = VOICE[v].mlev = 0.0f;
  }
  K = k;
  MW = mw;
}
