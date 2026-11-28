/* mda Piano, ported from mdaPiano.cpp by Paul Kellett (MIT license).
 *
 * The original 586,349-sample ROM, 15 keygroups, integer step playback,
 * per-voice one-pole muffle, velocity envelope and stereo comb are preserved.
 * Only the host-specific parts changed: VIBE's sample rate replaces 44100,
 * vd_* helpers replace pow/exp, and a fixed 32-voice array replaces new/delete.
 *
 * SPDX-License-Identifier: Apache-2.0 (port); original DSP MIT, see
 * LICENSE-MDA.txt.
 */
#include <stdint.h>
#include "mda_engine.h"
#include "mda_math.h"

#define MDA_PIANO_VOICES 32
#define MDA_PIANO_SILENCE 0.0001f
#define MDA_PIANO_SAMPLES 586349

extern const int16_t mda_piano_samples[MDA_PIANO_SAMPLES];

typedef struct {
  int root, high, pos, end, loop;
} mda_keygroup;

typedef struct {
  int delta, frac, pos, end, loop;
  float env, dec;
  float f0, f1, ff;
  float outl, outr;
  int note;
} mda_piano_voice;

static const mda_keygroup GRP[15] = {
  { 36,  37,      0,  36275, 14774 },
  { 40,  41,  36278,  83135, 16268 },
  { 43,  45,  83137, 146756, 33541 },
  { 48,  49, 146758, 204997, 21156 },
  { 52,  53, 204999, 244908, 17191 },
  { 55,  57, 244910, 290978, 23286 },
  { 60,  61, 290980, 342948, 18002 },
  { 64,  65, 342950, 391750, 19746 },
  { 67,  69, 391752, 436915, 22253 },
  { 72,  73, 436917, 468807,  8852 },
  { 76,  77, 468809, 492772,  9693 },
  { 79,  81, 492774, 532293, 10596 },
  { 84,  85, 532295, 560192,  6011 },
  { 88,  89, 560194, 574121,  3414 },
  { 93, 999, 574123, 586343,  2399 }
};

/* The original ROM groups are each tuned a few cents sharp. Measured against
 * the ePiano engine and equal temperament, the offset is stable per group, so
 * cancel it here rather than shifting the whole keyboard by one average. */
static const float GRP_TUNE_CENTS[15] = {
  6.5f, 7.1f, 8.2f, 4.9f, 5.5f, 5.5f, 3.2f, 5.3f,
  2.2f, 6.9f, 6.8f, 6.3f, 4.4f, 6.1f, 4.8f
};

static mda_piano_voice VOICE[MDA_PIANO_VOICES];
static float COMB[256];
static float PIANO_SR = 48000.0f;
static int COMB_MASK = 127;
static int COMB_POS;
static mda_piano_ctrl CURRENT;

static int poly_of(float p)
{
  int n = 8 + (int)(24.9f * vd_clamp(p, 0.0f, 1.0f));
  if (n < 1) n = 1;
  if (n > MDA_PIANO_VOICES) n = MDA_PIANO_VOICES;
  return n;
}

void mda_piano_init(float sr)
{
  PIANO_SR = sr > 1000.0f ? sr : 48000.0f;
  COMB_MASK = PIANO_SR > 64000.0f ? 255 : 127;
  mda_piano_reset();
}

void mda_piano_reset(void)
{
  int i;
  for (i = 0; i < MDA_PIANO_VOICES; i++) {
    VOICE[i].env = 0.0f;
    VOICE[i].dec = 0.99f;
    VOICE[i].note = -1;
    VOICE[i].pos = 0;
    VOICE[i].end = 0;
    VOICE[i].loop = 1;
  }
  for (i = 0; i < 256; i++) COMB[i] = 0.0f;
  COMB_POS = 0;
}

void mda_piano_set_ctrl(const mda_piano_ctrl *c)
{
  if (c) CURRENT = *c;
}

void mda_piano_all_off(void)
{
  int i;
  for (i = 0; i < MDA_PIANO_VOICES; i++)
    if (VOICE[i].env > MDA_PIANO_SILENCE)
      VOICE[i].dec = mda_decay_coef(180.0f, PIANO_SR);
}

void mda_piano_note_off(int note)
{
  int i;
  for (i = 0; i < MDA_PIANO_VOICES; i++) {
    if (VOICE[i].note == note && VOICE[i].env > MDA_PIANO_SILENCE) {
      if (note < 94)
        VOICE[i].dec = mda_decay_coef(mda_exp(2.0f + 0.017f * (float)note -
                                              2.0f * CURRENT.release), PIANO_SR);
    }
  }
}

void mda_piano_note_on(int note, int vel)
{
  const mda_piano_ctrl *p = &CURRENT;
  mda_piano_voice *v;
  int i, k = 0, s, poly, count = 0, vl = 0;
  float l, fine, stretch, velsens, sizevel, muffvel;

  if (vel <= 0) { mda_piano_note_off(note); return; }
  note = vd_clamp(note, 0, 127);

  /* Find the quietest voice; use a silent one whenever polyphony allows. */
  {
    float quiet = 99.0f;
    for (i = 0; i < MDA_PIANO_VOICES; i++) {
      if (VOICE[i].env > MDA_PIANO_SILENCE) count++;
      if (VOICE[i].env < quiet) { quiet = VOICE[i].env; vl = i; }
    }
  }
  poly = poly_of(p->poly);
  if (count < poly) {
    for (i = 0; i < MDA_PIANO_VOICES; i++) {
      if (VOICE[i].env <= MDA_PIANO_SILENCE) { vl = i; break; }
    }
  }
  v = &VOICE[vl];

  k = (note - 60) * (note - 60);
  /* mdaPiano::update(): random is 0.077 * param[10]^2 semitones, not the raw
   * parameter. Using the raw value detunes notes by more than a semitone. */
  fine = p->fine - 0.5f + 0.077f * p->random * p->random * (float)((k % 13) - 6.5f);
  /* mdaPiano::update(): stretch is 0.000434 * (param[11] - 0.5), not the raw
   * 0..1 parameter. At the centre detent this must be exactly zero. */
  stretch = 0.000434f * (p->stretch - 0.5f);
  if (note > 60) fine += stretch * (float)k;
  {
    int group = 0;
    s = (int)(12.0f * p->hardness - 6.0f);
    sizevel = 0.12f * p->vel_hard;
    if (vel > 40) s += (int)(sizevel * (float)(vel - 40));
    while (group < 14 && note > GRP[group].high + s) group++;
    fine += (float)(note - GRP[group].root);
    fine -= 0.01f * GRP_TUNE_CENTS[group];
    l = 22050.0f / PIANO_SR * mda_exp(0.05776226505f * fine);
    v->delta = (int)(65536.0f * l);
    v->frac = 0;
    v->pos = GRP[group].pos;
    v->end = GRP[group].end;
    v->loop = GRP[group].loop;
  }

  velsens = 1.0f + p->vel_curve + p->vel_curve;
  if (p->vel_curve < 0.25f)
    velsens -= 0.75f - 3.0f * p->vel_curve;
  v->env = (0.5f + velsens) * vd_pow(0.0078f * (float)vel, velsens);

  muffvel = p->vel_muffle * p->vel_muffle * 5.0f;
  l = 50.0f + p->muffle * p->muffle * 160.0f + muffvel * (float)(vel - 64);
  if (l < 55.0f + 0.25f * (float)note) l = 55.0f + 0.25f * (float)note;
  if (l > 210.0f) l = 210.0f;
  v->ff = l * l / PIANO_SR;
  v->f0 = v->f1 = 0.0f;

  v->note = note;
  {
    int pn = vd_clamp(note, 12, 108);
    float cdep = p->stereo * p->stereo;
    float trim = 1.50f - 0.79f * cdep;
    float width = 0.04f * p->stereo;
    float level;
    if (width > 0.03f) width = 0.03f;
    level = 0.2f * trim;
    v->outr = level + level * width * (float)(pn - 60);
    v->outl = level + level - v->outr;
  }

  {
    int dn = note < 44 ? 44 : note;
    float d = 2.0f * p->decay;
    if (d < 1.0f) d += 0.25f - 0.5f * p->decay;
    v->dec = mda_decay_coef(mda_exp(-0.6f + 0.033f * (float)dn - d), PIANO_SR);
  }
}

int mda_piano_voices(void)
{
  int i, n = 0;
  for (i = 0; i < MDA_PIANO_VOICES; i++)
    if (VOICE[i].env > MDA_PIANO_SILENCE) n++;
  return n;
}

void mda_piano_render(float *out_l, float *out_r, int n, const mda_piano_ctrl *c)
{
  float cdep, width, trim;
  int i;

  if (!c) c = &CURRENT;
  cdep = c->stereo * c->stereo;
  width = 0.04f * c->stereo;
  if (width > 0.03f) width = 0.03f;
  trim = 1.50f - 0.79f * cdep;
  (void)width;
  (void)trim;

  for (i = 0; i < n; i++) {
    float l = 0.0f, r = 0.0f, x;
    int v;
    for (v = 0; v < MDA_PIANO_VOICES; v++) {
      mda_piano_voice *vo = &VOICE[v];
      float a, b, frac, sample;
      if (vo->env <= MDA_PIANO_SILENCE) continue;
      vo->frac += vo->delta;
      vo->pos += vo->frac >> 16;
      vo->frac &= 0xFFFF;
      if (vo->pos > vo->end) vo->pos -= vo->loop;
      a = (float)mda_piano_samples[vo->pos];
      b = (float)mda_piano_samples[vo->pos + 1];
      frac = (float)vo->frac * (1.0f / 65536.0f);
      sample = a + (b - a) * frac;
      x = vo->env * sample * (1.0f / 32768.0f);
      vo->env *= vo->dec;
      vo->f0 += vo->ff * (x + vo->f1 - vo->f0);
      vo->f1 = x;
      l += vo->outl * vo->f0;
      r += vo->outr * vo->f0;
    }
    COMB[COMB_POS] = l + r;
    COMB_POS = (COMB_POS + 1) & COMB_MASK;
    x = cdep * COMB[COMB_POS];
    l += x;
    r -= x;
    if (vd_absf(l) < 1.0e-9f) l = 0.0f;
    if (vd_absf(r) < 1.0e-9f) r = 0.0f;
    out_l[i] = l;
    out_r[i] = r;
  }
}
