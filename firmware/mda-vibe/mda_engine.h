/* mda-vibe -- engine interface shared by main.c and the four DSP modules.
 *
 * Every engine is audio-flow only: its state is static, it never calls a host
 * function, and it receives a plain control snapshot once per block.  The
 * numbers in the snapshots are the original mda parameter ranges (0..1 unless
 * noted), published to the DAW as stable VIBE parameters by main.c.
 *
 * Engine DSP: Copyright (c) 1999-2008 Paul Kellett, MIT license.
 * Port and VIBE integration: Apache-2.0. See LICENSE-MDA.txt.
 */
#ifndef MDA_ENGINE_H
#define MDA_ENGINE_H

#include "vibe.h"

/* mda Piano: decay, release, hardness, velocity>hard, muffle, velocity>muffle,
 * velocity curve, stereo, polyphony, fine, random, stretch. */
typedef struct {
  float decay, release, hardness, vel_hard, muffle, vel_muffle;
  float vel_curve, stereo, poly, fine, random, stretch;
} mda_piano_ctrl;

/* mda ePiano: the first nine match the Piano, then fine/random/overdrive. */
typedef struct {
  float decay, release, hardness, treble, modulation, lfo_rate;
  float vel_sens, stereo, poly, fine, random, drive;
} mda_epiano_ctrl;

/* mda DX10: amp A/D/R, ratio coarse/fine, mod A/D/S/R, velocity sensitivity,
 * vibrato, octave, fine, richness, through-mix and LFO rate. */
typedef struct {
  float att, dec, rel, ratio_coarse, ratio_fine;
  float mod_att, mod_dec, mod_sus, mod_rel, vel_sens;
  float vibrato, octave, fine, richness, through, lfo_rate;
} mda_dx_ctrl;

/* mda subSynth: type 0..3, level, tune, dry, threshold, release. */
typedef struct {
  float type, level, tune, dry, thresh, release;
} mda_sub_ctrl;

/* mda JX10: the 24 original 0..1 controls, in the factory-program order. */
typedef struct {
  float osc_mix, osc_tune, osc_fine, glide, glide_rate, glide_bend;
  float vcf_freq, vcf_reso, vcf_env, vcf_lfo, vcf_vel;
  float vcf_att, vcf_dec, vcf_sus, vcf_rel;
  float env_att, env_dec, env_sus, env_rel;
  float lfo_rate, vibrato, noise, octave, tuning;
} mda_jx10_ctrl;

void mda_piano_init(float sr);
void mda_piano_reset(void);
void mda_piano_set_ctrl(const mda_piano_ctrl *c);
void mda_piano_note_on(int note, int vel);
void mda_piano_note_off(int note);
void mda_piano_all_off(void);
void mda_piano_render(float *l, float *r, int n, const mda_piano_ctrl *c);
int  mda_piano_voices(void);

void mda_epiano_init(float sr);
void mda_epiano_reset(void);
void mda_epiano_set_ctrl(const mda_epiano_ctrl *c);
void mda_epiano_set_sustain(int on);
void mda_epiano_set_cc(int cc, int val);
void mda_epiano_note_on(int note, int vel);
void mda_epiano_note_off(int note);
void mda_epiano_all_off(void);
void mda_epiano_render(float *l, float *r, int n, const mda_epiano_ctrl *c);
int  mda_epiano_voices(void);

void mda_dx_init(float sr);
void mda_dx_reset(void);
void mda_dx_set_ctrl(const mda_dx_ctrl *c);
void mda_dx_set_sustain(int on);
void mda_dx_pitch_bend(int value);
void mda_dx_set_cc(int cc, int val);
void mda_dx_note_on(int note, int vel);
void mda_dx_note_off(int note);
void mda_dx_all_off(void);
void mda_dx_render(float *l, float *r, int n, const mda_dx_ctrl *c);
int  mda_dx_voices(void);

void mda_sub_init(float sr);
void mda_sub_reset(void);
void mda_sub_set_ctrl(const mda_sub_ctrl *c);
void mda_sub_note_on(int note, int vel);
void mda_sub_note_off(int note);
void mda_sub_all_off(void);
void mda_sub_render(float *l, float *r, int n, const mda_sub_ctrl *c);
int  mda_sub_voices(void);

void mda_jx10_init(float sr);
void mda_jx10_reset(void);
void mda_jx10_set_ctrl(const mda_jx10_ctrl *c);
void mda_jx10_set_cc(int cc, int val);
void mda_jx10_pitch_bend(int value);
void mda_jx10_aftertouch(int value);
void mda_jx10_note_on(int note, int vel);
void mda_jx10_note_off(int note);
void mda_jx10_all_off(void);
void mda_jx10_render(float *l, float *r, int n, const mda_jx10_ctrl *c);
int  mda_jx10_voices(void);

#endif /* MDA_ENGINE_H */
