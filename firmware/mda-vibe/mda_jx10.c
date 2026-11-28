/* mda JX10 for VIBE FM.  Plain-C port of Paul Kellett's mdaJX10.cpp:
 * 8 sinc-loop voices, two oscillators, a state-variable filter and the two
 * analogue-style contours.  Fixed state only, no heap, no libc maths and no
 * host calls from the audio flow.
 *
 * Engine DSP: Copyright (c) 1999-2008 Paul Kellett, MIT license.
 * Port and VIBE integration: Apache-2.0. See LICENSE-MDA.txt.
 */
#include "mda_engine.h"
#include "mda_math.h"

#define JX_NVOICES 8
#define JX_KMAX    32
#define JX_SILENCE 0.001f
#define JX_ANALOG  0.002f
#define JX_INV_TAU (1.0f / MDA_TAU)
#define JX_SUSTAIN (-1)

typedef struct {
  float period, p, pmax, dp;
  float sin0, sin1, sinx, dc;
  float detune, p2, pmax2, dp2;
  float sin02, sin12, sinx2, dc2;
  float fc, ff, f0, f1, f2;
  float saw;
  float env, envd, envl;
  float fenv, fenvd, fenvl;
  float lev, lev2, target;
  int note;
} jx_voice;

static float jx_sr = 44100.0f;
static float jx_param[24];
static jx_voice jx_voice_state[JX_NVOICES];

static int jx_active, jx_sustain, jx_mode, jx_lastnote, jx_veloff;
static int jx_K;
static unsigned int jx_noise = 22222u;

static float jx_semi, jx_cent, jx_tune, jx_detune;
static float jx_filtf, jx_fzip, jx_filtq, jx_filtlfo, jx_filtenv, jx_filtvel, jx_filtwhl;
static float jx_oscmix, jx_noisemix;
static float jx_att, jx_dec, jx_sus, jx_rel;
static float jx_fatt, jx_fdec, jx_fsus, jx_frel;
static int jx_q_override;
static float jx_q_value;
static float jx_lfo, jx_dlfo, jx_modwhl, jx_press;
static float jx_pbend, jx_ipbend;
static float jx_volume, jx_voltrim;
static float jx_vibrato, jx_pwmdep, jx_lfohz, jx_glide, jx_glidedisp;

static void jx_update(void)
{
  const float *p = jx_param;
  float ifs = 1.0f / jx_sr;
  float semi, cent;

  jx_mode = (int)(7.9f * p[3]);
  jx_noisemix = p[21] * p[21];
  jx_voltrim = (3.2f - p[0] - 1.5f * jx_noisemix) * (1.5f - 0.5f * p[7]);
  jx_noisemix *= 0.06f;
  jx_oscmix = p[0];

  semi = mda_floor(48.0f * p[1]) - 24.0f;
  cent = 15.876f * p[2] - 7.938f;
  cent = 0.1f * mda_floor(cent * cent * cent);
  jx_semi = semi;
  jx_cent = cent;
  jx_detune = vd_pow(1.059463094359f, -semi - 0.01f * cent);
  jx_tune = -23.376f - 2.0f * p[23] - 12.0f * mda_floor(p[22] * 4.9f);
  jx_tune = jx_sr * vd_pow(1.059463094359f, jx_tune);

  jx_vibrato = 0.2f * (p[20] - 0.5f) * (p[20] - 0.5f);
  jx_pwmdep = jx_vibrato;
  if (p[20] < 0.5f) jx_vibrato = 0.0f;

  jx_lfohz = mda_exp(7.0f * p[19] - 4.0f);
  jx_dlfo = jx_lfohz * MDA_TAU * JX_KMAX / jx_sr;

  jx_filtf = 8.0f * p[6] - 1.5f;
  jx_filtq = (1.0f - p[7]) * (1.0f - p[7]);
  if (jx_q_override) jx_filtq = jx_q_value;
  jx_filtlfo = 2.5f * p[9] * p[9];
  jx_filtenv = 12.0f * p[8] - 6.0f;
  jx_filtvel = 0.1f * p[10] - 0.05f;
  jx_veloff = p[10] < 0.05f;
  if (jx_veloff) jx_filtvel = 0.0f;

  jx_att = 1.0f - mda_exp(-ifs * mda_exp(5.5f - 7.5f * p[15]));
  jx_dec = 1.0f - mda_exp(-ifs * mda_exp(5.5f - 7.5f * p[16]));
  jx_sus = p[17];
  jx_rel = 1.0f - mda_exp(-ifs * mda_exp(5.5f - 7.5f * p[18]));
  if (p[18] < 0.01f) jx_rel = 0.1f;

  ifs *= JX_KMAX;
  jx_fatt = 1.0f - mda_exp(-ifs * mda_exp(5.5f - 7.5f * p[11]));
  jx_fdec = 1.0f - mda_exp(-ifs * mda_exp(5.5f - 7.5f * p[12]));
  jx_fsus = p[13] * p[13];
  jx_frel = 1.0f - mda_exp(-ifs * mda_exp(5.5f - 7.5f * p[14]));

  if (p[4] < 0.02f) jx_glide = 1.0f;
  else jx_glide = 1.0f - mda_exp(-ifs * mda_exp(6.0f - 7.0f * p[4]));
  jx_glidedisp = 6.604f * p[5] - 3.302f;
  jx_glidedisp *= jx_glidedisp * jx_glidedisp;
}

static void jx_clear_voice(jx_voice *v)
{
  v->dp = v->dp2 = 1.0f;
  v->p = v->p2 = v->saw = 0.0f;
  v->pmax = v->pmax2 = 0.0f;
  v->sin0 = v->sin1 = v->sinx = 0.0f;
  v->sin02 = v->sin12 = v->sinx2 = 0.0f;
  v->dc = v->dc2 = 0.0f;
  v->env = v->envd = v->envl = 0.0f;
  v->fenv = v->fenvd = v->fenvl = 0.0f;
  v->f0 = v->f1 = v->f2 = 0.0f;
  v->fc = v->ff = v->lev = v->lev2 = 0.0f;
  v->target = 0.0f;
  v->detune = jx_detune;
  v->note = 0;
}

void mda_jx10_init(float sr)
{
  int i;
  static const float defaults[24] = {
    0.00f, 0.25f, 0.50f, 0.00f, 0.35f, 0.50f,
    1.00f, 0.15f, 0.75f, 0.00f, 0.50f, 0.00f,
    0.30f, 0.00f, 0.25f, 0.00f, 0.50f, 1.00f,
    0.30f, 0.81f, 0.50f, 0.00f, 0.50f, 0.50f
  };
  jx_sr = sr > 1000.0f ? sr : 44100.0f;
  for (i = 0; i < 24; i++) jx_param[i] = defaults[i];
  jx_update();
  mda_jx10_reset();
}

void mda_jx10_reset(void)
{
  int i;
  for (i = 0; i < JX_NVOICES; i++) jx_clear_voice(&jx_voice_state[i]);
  jx_active = 0;
  jx_sustain = 0;
  jx_lastnote = 0;
  jx_K = 0;
  jx_lfo = 0.0f;
  jx_modwhl = 0.0f;
  jx_filtwhl = 0.0f;
  jx_press = 0.0f;
  jx_fzip = 0.0f;
  jx_q_override = 0;
  jx_q_value = 0.0f;
  jx_ipbend = 1.0f;
  jx_pbend = 1.0f;
  jx_volume = 0.0005f;
  jx_noise = 22222u;
  jx_update();
}

void mda_jx10_set_ctrl(const mda_jx10_ctrl *c)
{
  if (!c) return;
  jx_param[0]  = c->osc_mix;
  jx_param[1]  = c->osc_tune;
  jx_param[2]  = c->osc_fine;
  jx_param[3]  = c->glide;
  jx_param[4]  = c->glide_rate;
  jx_param[5]  = c->glide_bend;
  jx_param[6]  = c->vcf_freq;
  jx_param[7]  = c->vcf_reso;
  jx_param[8]  = c->vcf_env;
  jx_param[9]  = c->vcf_lfo;
  jx_param[10] = c->vcf_vel;
  jx_param[11] = c->vcf_att;
  jx_param[12] = c->vcf_dec;
  jx_param[13] = c->vcf_sus;
  jx_param[14] = c->vcf_rel;
  jx_param[15] = c->env_att;
  jx_param[16] = c->env_dec;
  jx_param[17] = c->env_sus;
  jx_param[18] = c->env_rel;
  jx_param[19] = c->lfo_rate;
  jx_param[20] = c->vibrato;
  jx_param[21] = c->noise;
  jx_param[22] = c->octave;
  jx_param[23] = c->tuning;
  jx_update();
}

void mda_jx10_set_cc(int cc, int val)
{
  if (val < 0) val = 0;
  if (val > 127) val = 127;
  switch (cc) {
    case 1:  jx_modwhl = 0.000005f * (float)(val * val); break;
    case 2:  /* fall through */
    case 74: jx_filtwhl =  0.02f * (float)val; break;
    case 3:  jx_filtwhl = -0.03f * (float)val; break;
    case 7:  jx_volume = 0.00000005f * (float)(val * val); break;
    case 16: /* fall through */
    case 71:
      jx_q_override = 1;
      jx_q_value = vd_clamp(0.0065f * (float)(154 - val), 0.0f, 1.0f);
      jx_filtq = jx_q_value;
      break;
    case 64:
      jx_sustain = val & 0x40;
      if (!jx_sustain) mda_jx10_note_off(JX_SUSTAIN);
      break;
    default:
      if (cc > 0x7A) mda_jx10_all_off();
      break;
  }
}

void mda_jx10_pitch_bend(int value)
{
  float v = (float)value - 8192.0f;
  jx_ipbend = mda_exp(0.000014102f * v);
  jx_pbend = 1.0f / jx_ipbend;
}

void mda_jx10_aftertouch(int value)
{
  if (value < 0) value = 0;
  if (value > 127) value = 127;
  jx_press = 0.00001f * (float)(value * value);
}

static float jx_note_period(int note, int v)
{
  float p = jx_tune * mda_exp(-0.05776226505f * ((float)note + JX_ANALOG * (float)v));
  while (p < 3.0f || (p * jx_detune) < 3.0f) p += p;
  return p;
}

void mda_jx10_note_on(int note, int vel)
{
  int v = 0, tmp, held = 0;
  float p;

  if (note < 0 || note > 127) return;
  if (vel <= 0) { mda_jx10_note_off(note); return; }
  if (vel > 127) vel = 127;
  if (jx_veloff) vel = 80;
  jx_active = 1;

  if (jx_mode & 4) {
    if (jx_voice_state[0].note > 0) {          /* legato pitch change */
      for (tmp = JX_NVOICES - 1; tmp > 0; tmp--)
        jx_voice_state[tmp].note = jx_voice_state[tmp - 1].note;
      p = jx_note_period(note, v);
      jx_voice_state[v].target = p;
      if ((jx_mode & 2) == 0) jx_voice_state[v].period = p;
      jx_voice_state[v].fc = mda_exp(jx_filtvel * (float)(vel - 64)) / p;
      jx_voice_state[v].env += JX_SILENCE + JX_SILENCE;
      jx_voice_state[v].note = note;
      return;
    }
  } else {
    float least = 100.0f;
    for (tmp = 0; tmp < JX_NVOICES; tmp++) {
      if (jx_voice_state[tmp].note > 0) held++;
      if (jx_voice_state[tmp].env < least && jx_voice_state[tmp].envl < 2.0f) {
        least = jx_voice_state[tmp].env;
        v = tmp;
      }
    }
  }

  p = jx_note_period(note, v);
  jx_voice_state[v].target = p;
  jx_voice_state[v].detune = jx_detune;

  tmp = 0;
  if (jx_mode & 2) {
    if ((jx_mode & 1) || held) tmp = note - jx_lastnote;
  }
  jx_voice_state[v].period = p * vd_pow(1.059463094359f, (float)tmp - jx_glidedisp);
  if (jx_voice_state[v].period < 3.0f) jx_voice_state[v].period = 3.0f;
  jx_voice_state[v].note = jx_lastnote = note;
  jx_voice_state[v].fc = mda_exp(jx_filtvel * (float)(vel - 64)) / p;

  jx_voice_state[v].lev = jx_voltrim * jx_volume *
    (0.004f * (float)((vel + 64) * (vel + 64)) - 8.0f);
  jx_voice_state[v].lev2 = jx_voice_state[v].lev * jx_oscmix;

  if (jx_param[20] < 0.5f) {                   /* fixed 180 degree phase */
    if (jx_voice_state[v].dp > 0.0f) {
      p = jx_voice_state[v].pmax + jx_voice_state[v].pmax - jx_voice_state[v].p;
      jx_voice_state[v].dp2 = -jx_voice_state[v].dp;
    } else {
      p = jx_voice_state[v].p;
      jx_voice_state[v].dp2 = jx_voice_state[v].dp;
    }
    jx_voice_state[v].p2 = jx_voice_state[v].pmax2 = p + VD_PI * jx_voice_state[v].period;
    jx_voice_state[v].dc2 = 0.0f;
    jx_voice_state[v].sin02 = jx_voice_state[v].sin12 = jx_voice_state[v].sinx2 = 0.0f;
  }

  jx_voice_state[v].env += JX_SILENCE + JX_SILENCE;
  jx_voice_state[v].envl = 2.0f;
  jx_voice_state[v].envd = jx_att;
  jx_voice_state[v].fenvl = 2.0f;
  jx_voice_state[v].fenvd = jx_fatt;
}

void mda_jx10_note_off(int note)
{
  int v, held = 0;

  if ((jx_mode & 4) && jx_voice_state[0].note == note) {
    for (v = JX_NVOICES - 1; v > 0; v--)
      if (jx_voice_state[v].note > 0) held = v;
    if (held > 0) {
      int queued = jx_voice_state[held].note;
      float p;
      jx_voice_state[v].note = queued;
      jx_voice_state[held].note = 0;
      p = jx_note_period(queued, v);
      jx_voice_state[v].target = p;
      if ((jx_mode & 2) == 0) jx_voice_state[v].period = p;
      jx_voice_state[v].fc = 1.0f / p;
    } else {
      jx_voice_state[0].envl = 0.0f;
      jx_voice_state[0].envd = jx_rel;
      jx_voice_state[0].fenvl = 0.0f;
      jx_voice_state[0].fenvd = jx_frel;
      jx_voice_state[0].note = 0;
    }
    return;
  }

  for (v = 0; v < JX_NVOICES; v++) {
    if (jx_voice_state[v].note == note) {
      if (!jx_sustain) {
        jx_voice_state[v].envl = 0.0f;
        jx_voice_state[v].envd = jx_rel;
        jx_voice_state[v].fenvl = 0.0f;
        jx_voice_state[v].fenvd = jx_frel;
        jx_voice_state[v].note = 0;
      } else {
        jx_voice_state[v].note = JX_SUSTAIN;
      }
    }
  }
}

void mda_jx10_all_off(void)
{
  int i;
  for (i = 0; i < JX_NVOICES; i++) {
    jx_voice_state[i].env = 0.0f;
    jx_voice_state[i].envl = 0.0f;
    jx_voice_state[i].envd = 0.99f;
    jx_voice_state[i].note = 0;
    jx_voice_state[i].f0 = jx_voice_state[i].f1 = jx_voice_state[i].f2 = 0.0f;
  }
  jx_active = 0;
  jx_sustain = 0;
}

int mda_jx10_voices(void)
{
  return jx_active;
}

void mda_jx10_render(float *l, float *r, int n, const mda_jx10_ctrl *c)
{
  int i, v, k;
  float o, e, vib, pwm, pb = jx_pbend, ipb = jx_ipbend, gl = jx_glide;
  float x, y, w = 0.0f, ww = jx_noisemix;
  float ff, fe = jx_filtenv, fq = jx_filtq;
  float fx = 1.97f - 0.85f * fq, fz = jx_fzip;

  if (!l || !r || n <= 0) return;
  if (c) mda_jx10_set_ctrl(c);

  for (i = 0; i < n; i++) { l[i] = 0.0f; r[i] = 0.0f; }
  if (!jx_active) return;

  k = jx_K;
  vib = vd_sin(jx_lfo * JX_INV_TAU);
  ff = jx_filtf + jx_filtwhl + (jx_filtlfo + jx_press) * vib;
  pwm = 1.0f + vib * (jx_modwhl + jx_pwmdep);
  vib = 1.0f + vib * (jx_modwhl + jx_vibrato);

  for (i = 0; i < n; i++) {
    o = 0.0f;
    jx_noise = jx_noise * 196314165u + 907633515u;
    w = ww * ((float)(jx_noise & 0x7FFFFFu) * (1.0f / 8388608.0f) - 1.0f);

    if (--k < 0) {
      jx_lfo += jx_dlfo;
      if (jx_lfo > VD_PI) jx_lfo -= MDA_TAU;
      vib = vd_sin(jx_lfo * JX_INV_TAU);
      ff = jx_filtf + jx_filtwhl + (jx_filtlfo + jx_press) * vib;
      pwm = 1.0f + vib * (jx_modwhl + jx_pwmdep);
      vib = 1.0f + vib * (jx_modwhl + jx_vibrato);
      k = JX_KMAX;
    }

    for (v = 0; v < JX_NVOICES; v++) {
      jx_voice *V = &jx_voice_state[v];
      e = V->env;
      if (e > JX_SILENCE) {
        x = V->p + V->dp;
        if (x > 1.0f) {
          if (x > V->pmax) {
            x = V->pmax + V->pmax - x;
            V->dp = -V->dp;
          }
          V->p = x;
          x = V->sin0 * V->sinx - V->sin1;
          V->sin1 = V->sin0;
          V->sin0 = x;
          x = x / V->p;
        } else {
          V->p = x = -x;
          V->dp = V->period * vib * pb;
          V->pmax = mda_floor(0.5f + V->dp) - 0.5f;
          if (V->pmax < 0.5f) V->pmax = 0.5f;
          V->dc = -0.5f * V->lev / V->pmax;
          V->pmax *= VD_PI;
          V->dp = V->pmax / V->dp;
          V->sin0 = V->lev * vd_sin(x * JX_INV_TAU);
          V->sin1 = V->lev * vd_sin((x - V->dp) * JX_INV_TAU);
          V->sinx = 2.0f * vd_sin(V->dp * JX_INV_TAU + 0.25f);
          if (x * x > 0.1f) x = V->sin0 / x; else x = V->lev;
        }

        y = V->p2 + V->dp2;
        if (y > 1.0f) {
          if (y > V->pmax2) {
            y = V->pmax2 + V->pmax2 - y;
            V->dp2 = -V->dp2;
          }
          V->p2 = y;
          y = V->sin02 * V->sinx2 - V->sin12;
          V->sin12 = V->sin02;
          V->sin02 = y;
          y = y / V->p2;
        } else {
          V->p2 = y = -y;
          V->dp2 = V->period * V->detune * pwm * pb;
          V->pmax2 = mda_floor(0.5f + V->dp2) - 0.5f;
          if (V->pmax2 < 0.5f) V->pmax2 = 0.5f;
          V->dc2 = -0.5f * V->lev2 / V->pmax2;
          V->pmax2 *= VD_PI;
          V->dp2 = V->pmax2 / V->dp2;
          V->sin02 = V->lev2 * vd_sin(y * JX_INV_TAU);
          V->sin12 = V->lev2 * vd_sin((y - V->dp2) * JX_INV_TAU);
          V->sinx2 = 2.0f * vd_sin(V->dp2 * JX_INV_TAU + 0.25f);
          if (y * y > 0.1f) y = V->sin02 / y; else y = V->lev2;
        }

        V->saw = V->saw * 0.997f + V->dc + x - V->dc2 - y;
        x = V->saw + w;
        V->env += V->envd * (V->envl - V->env);

        if (k == JX_KMAX) {
          if ((V->env + V->envl) > 3.0f) { V->envd = jx_dec; V->envl = jx_sus; }
          V->fenv += V->fenvd * (V->fenvl - V->fenv);
          if ((V->fenv + V->fenvl) > 3.0f) { V->fenvd = jx_fdec; V->fenvl = jx_fsus; }

          fz += 0.005f * (ff - fz);
          y = V->fc * mda_exp(fz + fe * V->fenv) * ipb;
          if (y < 0.005f) y = 0.005f;
          V->ff = y;

          V->period += gl * (V->target - V->period);
          if (V->target < V->period) V->period += gl * (V->target - V->period);
        }

        if (V->ff > fx) V->ff = fx;
        V->f0 += V->ff * V->f1;
        V->f1 -= V->ff * (V->f0 + fq * V->f1 - x - V->f2);
        V->f1 -= 0.2f * V->f1 * V->f1 * V->f1;
        V->f2 = x;
        o += V->env * V->f0;
      }
    }

    l[i] = o;
    r[i] = o;
  }

  jx_active = 0;
  for (v = 0; v < JX_NVOICES; v++) {
    if (jx_voice_state[v].env < JX_SILENCE) {
      jx_voice_state[v].env = 0.0f;
      jx_voice_state[v].envl = 0.0f;
      jx_voice_state[v].f0 = jx_voice_state[v].f1 = jx_voice_state[v].f2 = 0.0f;
    } else {
      jx_active++;
    }
  }
  jx_fzip = fz;
  jx_K = k;
}
