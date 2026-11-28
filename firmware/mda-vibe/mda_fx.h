/* mda-vibe post-FX rack, adapted from the clean-room bar-fly effects and
 * ported from the mda Vocoder / Talkbox DSP by Paul Kellett (MIT license).
 *
 * Chain: vocoder -> talkbox -> saturation -> ring mod -> phaser -> chorus
 *        -> flanger -> tremolo / auto-pan -> bitcrusher -> Leslie -> stereo echo
 *
 * The instrument's fixed-memory Schroeder reverb opens the chain; this rack
 * is the colour stage after it.  Every amount is a 0..1 float (type/speed are
 * small ints stored as floats), published by main.c as value x1000.  The two
 * input processors take a modulation signal from IN 1 / IN 2 when present and
 * fall back to the instrument signal so they always make sound.
 *
 * Audio flow only: no heap, no libc maths, no host calls, no files.  With every
 * amount at zero the rack is a straight bypass, so the clean instrument is
 * unchanged.
 *
 * SPDX-License-Identifier: Apache-2.0 (port and rack); mda DSP MIT,
 * see LICENSE-MDA.txt.
 */
#ifndef MDA_FX_H
#define MDA_FX_H

#include "vibe.h"

typedef struct {
  float reverb_mix;            /* 0..1, fixed-memory Schroeder room */
  float sat_type;              /* 0 = off, 1 = solid state, 2 = tube */
  float drive;                 /* 0..1 */
  float rotary_on;             /* 0 / 1 */
  float rotary_speed;          /* 0 = stop, 1 = slow, 2 = fast */
  float rotary_depth;          /* 0..1, Doppler depth */
  float rotary_drive;          /* 0..1, horn softening */
  float rotary_balance;        /* 0 = bass, 0.5 = even, 1 = horn */
  float phaser_mix;            /* 0..1 */
  float phaser_rate;           /* Hz */
  float chorus_mix;            /* 0..1 */
  float chorus_rate;           /* Hz */
  float flanger_mix;           /* 0..1 */
  float trem_depth;            /* 0..1 */
  float pan_depth;             /* 0..1 */
  float ring_mix;              /* 0..1 */
  float crush_mix;             /* 0..1 */
  float delay_type;            /* 0 = off, 1 = ping-pong, 2 = tape */
  float delay_mix;             /* 0..1 */
  float delay_ms;              /* 80..240 */
  float delay_fb;              /* 0..1 */

  /* mda Vocoder, appended after the permanent ids 55..75. */
  float voc_mix;               /* 0 = bypass, 1 = full wet */
  float voc_in;                /* 0 = normal, 1 = swap carrier/modulator */
  float voc_out;               /* output trim parameter */
  float voc_hi_thru;           /* high-frequency thru amount */
  float voc_hi_band;           /* high-frequency band amount */
  float voc_env;               /* envelope speed */
  float voc_q;                 /* resonator Q */
  float voc_mid_freq;          /* bank shift */
  float voc_quality;           /* 0 = 8 band, 1 = 16 band */

  /* mda Talkbox, appended after the Vocoder controls. */
  float talk_mix;              /* 0 = bypass, 1 = full wet */
  float talk_wet;              /* original wet parameter */
  float talk_dry;              /* original dry parameter */
  float talk_swap;             /* 0 = normal, 1 = swap carrier/modulator */
  float talk_quality;          /* LPC model order */
} mda_fx_ctrl;

void mda_fx_init(float sample_rate);
void mda_fx_reset(void);
void mda_fx_process(const float *in1, const float *in2,
                    float *l, float *r, int n, const mda_fx_ctrl *c);
int  mda_fx_rotor_hz100(void);  /* for the display; atomic, 0 when stopped */

void mda_vocoder_init(float sample_rate);
void mda_vocoder_reset(void);
void mda_vocoder_set_ctrl(const mda_fx_ctrl *c);
void mda_vocoder_process(const float *mod, const float *car,
                         float *l, float *r, int n, const mda_fx_ctrl *c);

void mda_talkbox_init(float sample_rate);
void mda_talkbox_reset(void);
void mda_talkbox_set_ctrl(const mda_fx_ctrl *c);
void mda_talkbox_process(const float *mod, const float *car,
                         float *l, float *r, int n, const mda_fx_ctrl *c);

#endif /* MDA_FX_H */
