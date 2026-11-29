/* mda-vibe -- an mda-inspired keyboard and effects rack for VIBE FM.
 *
 * Five playable engines share one fixed note queue and one parameter set:
 *   GRAND     the original mda Piano ROM and envelope
 *   E.PIANO   the original mda ePiano ROM, overdrive and tremolo
 *   SUB BASS  the mda DX10 voice one octave down through mda subSynth
 *   FM DX     the mda DX10 two-operator FM synthesiser
 *   JX10      the eight-voice mda JX10 analogue synth (64 factory patches)
 * The rack adds the mda Leslie character, a fixed-memory room, phaser, chorus,
 * flanger, ring mod, tremolo, pan, crusher, tape echo and the mda Vocoder and
 * Talkbox (IN 1 / IN 2, with an instrument fallback). Factory programs are
 * read-only mda tables; applying one copies values into published parameters.
 *
 * Audio runs in its own flow (VIBE_PARALLEL_AUDIO). The control flow publishes
 * parameters as atomic ints (value x1000) and posts notes to a one-writer /
 * one-reader ring; the audio flow never logs, stores, draws or lights.
 *
 * DSP: Copyright (c) 1999-2008 Paul Kellett (mda), MIT license.
 * VIBE port and rack: SPDX-License-Identifier: Apache-2.0.
 * See LICENSE-MDA.txt.
 */
#include "vibe.h"
#include "vibe_dsp.h"
#include "vibe_gfx.h"
#include "mda_engine.h"
#include "mda_fx.h"
#include "presets.h"

VIBE_PARALLEL_AUDIO

/* ---- parameters: ids are permanent, names may change ----------------------- */
enum {
  P_ENGINE = 0, P_PROGRAM, P_MASTER, P_OCTAVE, P_TRANSPOSE,
  P_ARP_ON, P_ARP_RATE, P_ARP_OCTAVE, P_DEMO_LOOP,

  P_PIANO_DECAY, P_PIANO_RELEASE, P_PIANO_HARDNESS, P_PIANO_VEL_HARD,
  P_PIANO_MUFFLE, P_PIANO_VEL_MUFFLE, P_PIANO_VEL_CURVE, P_PIANO_STEREO,
  P_PIANO_POLY, P_PIANO_FINE, P_PIANO_RANDOM, P_PIANO_STRETCH,

  P_EPIANO_DECAY, P_EPIANO_RELEASE, P_EPIANO_HARDNESS, P_EPIANO_TREBLE,
  P_EPIANO_MOD, P_EPIANO_LFO_RATE, P_EPIANO_VEL_SENS, P_EPIANO_STEREO,
  P_EPIANO_POLY, P_EPIANO_FINE, P_EPIANO_RANDOM, P_EPIANO_DRIVE,

  P_DX_ATT, P_DX_DEC, P_DX_REL, P_DX_RATIO_COARSE, P_DX_RATIO_FINE,
  P_DX_MOD_ATT, P_DX_MOD_DEC, P_DX_MOD_SUS, P_DX_MOD_REL, P_DX_VEL_SENS,
  P_DX_VIBRATO, P_DX_OCTAVE, P_DX_FINE, P_DX_RICHNESS, P_DX_THROUGH,
  P_DX_LFO_RATE,

  P_SUB_TYPE, P_SUB_LEVEL, P_SUB_TUNE, P_SUB_DRY, P_SUB_THRESH, P_SUB_RELEASE,

  P_FX_REVERB, P_FX_SAT_TYPE, P_FX_DRIVE,
  P_FX_ROTARY_ON, P_FX_ROTARY_SPEED, P_FX_ROTARY_DEPTH, P_FX_ROTARY_BALANCE,
  P_FX_PHASER_MIX, P_FX_CHORUS_MIX, P_FX_FLANGER_MIX,
  P_FX_TREM, P_FX_PAN, P_FX_RING_MIX, P_FX_CRUSH_MIX,
  P_FX_DELAY_TYPE, P_FX_DELAY_MIX, P_FX_DELAY_MS, P_FX_DELAY_FB,

  /* Appended after the original FX block: the permanent ids 55..72 stay put. */
  P_FX_ROTARY_DRIVE, P_FX_PHASER_RATE, P_FX_CHORUS_RATE,

  /* mda JX10, appended after every original id: 76..99. */
  P_JX10_OSC_MIX, P_JX10_OSC_TUNE, P_JX10_OSC_FINE,
  P_JX10_GLIDE, P_JX10_GLIDE_RATE, P_JX10_GLIDE_BEND,
  P_JX10_VCF_FREQ, P_JX10_VCF_RESO, P_JX10_VCF_ENV, P_JX10_VCF_LFO,
  P_JX10_VCF_VEL, P_JX10_VCF_ATT, P_JX10_VCF_DEC, P_JX10_VCF_SUS,
  P_JX10_VCF_REL, P_JX10_ENV_ATT, P_JX10_ENV_DEC, P_JX10_ENV_SUS,
  P_JX10_ENV_REL, P_JX10_LFO_RATE, P_JX10_VIBRATO, P_JX10_NOISE,
  P_JX10_OCTAVE, P_JX10_TUNING,

  /* mda Vocoder and Talkbox, appended after the JX10 block. */
  P_FX_VOC_MIX, P_FX_VOC_IN, P_FX_VOC_OUT, P_FX_VOC_HI_THRU,
  P_FX_VOC_HI_BAND, P_FX_VOC_ENV, P_FX_VOC_Q, P_FX_VOC_MID_FREQ,
  P_FX_VOC_QUALITY,
  P_FX_TALK_MIX, P_FX_TALK_WET, P_FX_TALK_DRY, P_FX_TALK_SWAP,
  P_FX_TALK_QUALITY,
  P_COUNT
};

static const char *const ENGINES[] = { "GRAND", "E.PIANO", "SUB BASS", "FM DX", "JX10" };
static const char *const ON_OFF[] = { "OFF", "ON" };
static const char *const ROTARY[] = { "STOP", "SLOW", "FAST" };
static const char *const SATURATION[] = { "OFF", "SOLID", "TUBE" };
static const char *const DELAYS[] = { "OFF", "PING", "TAPE" };
static const char *const SUB_TYPES[] = { "DISTORT", "DIVIDE", "INVERT", "KEY OSC" };
static const char *const ARP_RATES[] = { "1/4", "1/8", "1/12", "1/16", "1/24", "1/32", "1/48", "1/64" };
static const char *const VOC_BANDS[] = { "8 BAND", "16 BAND" };
static const char *const MOD_INPUTS[] = { "IN 1", "IN 2" };

#define PV(id, name, min, max, def, unit) { id, name, min, max, def, unit, 0, 0 }
#define PE(id, name, min, max, def, unit, steps, choices) { id, name, min, max, def, unit, steps, choices }

static const vibe_param PARAMS[P_COUNT] = {
  PE("engine", "Engine", 0, 4, 0, "", 5, ENGINES),
  PE("program", "Program", 0, 63, 0, "", 64, 0),
  PV("master", "Master", 0, 1.4f, 0.90f, ""),
  PV("octave", "Octave", -2, 2, 0, "oct"),
  PV("transpose", "Transpose", -12, 12, 0, "st"),
  PE("arp_on", "Arpeggiator", 0, 1, 0, "", 2, ON_OFF),
  PE("arp_rate", "Arp Rate", 1, 8, 4, "", 8, ARP_RATES),
  PV("arp_octave", "Arp Octave", -1, 1, 0, "oct"),
  PE("demo_loop", "Demo Loop", 0, 1, 1, "", 2, ON_OFF),

  PV("grand_decay", "gDecay", 0, 1, 0.500f, ""),
  PV("grand_release", "gRelease", 0, 1, 0.500f, ""),
  PV("grand_hardness", "gHardness", 0, 1, 0.500f, ""),
  PV("grand_vel_hard", "gVel>Hard", 0, 1, 0.500f, ""),
  PV("grand_muffle", "gMuffle", 0, 1, 0.803f, ""),
  PV("grand_vel_muffle", "gVel>Muff", 0, 1, 0.251f, ""),
  PV("grand_vel_curve", "gVel Curve", 0, 1, 0.376f, ""),
  PV("grand_stereo", "gStereo", 0, 1, 0.500f, ""),
  PV("grand_poly", "gPolyphony", 0, 1, 0.330f, ""),
  PV("grand_fine", "gFine", 0, 1, 0.500f, ""),
  PV("grand_random", "gRandom", 0, 1, 0.246f, ""),
  PV("grand_stretch", "gStretch", 0, 1, 0.500f, ""),

  PV("ep_decay", "eDecay", 0, 1, 0.500f, ""),
  PV("ep_release", "eRelease", 0, 1, 0.500f, ""),
  PV("ep_hardness", "eHardness", 0, 1, 0.500f, ""),
  PV("ep_treble", "eTreble", 0, 1, 0.500f, ""),
  PV("ep_modulation", "eModulation", 0, 1, 0.500f, ""),
  PV("ep_lfo_rate", "eLFO Rate", 0, 1, 0.650f, ""),
  PV("ep_vel_sens", "eVel Sense", 0, 1, 0.250f, ""),
  PV("ep_stereo", "eStereo", 0, 1, 0.500f, ""),
  PV("ep_poly", "ePolyphony", 0, 1, 0.500f, ""),
  PV("ep_fine", "eFine", 0, 1, 0.500f, ""),
  PV("ep_random", "eRandom", 0, 1, 0.146f, ""),
  PV("ep_drive", "eOverdrive", 0, 1, 0.000f, ""),

  PV("dx_attack", "dAttack", 0, 1, 0.000f, ""),
  PV("dx_decay", "dDecay", 0, 1, 0.650f, ""),
  PV("dx_release", "dRelease", 0, 1, 0.441f, ""),
  PV("dx_ratio_coarse", "dRatio C", 0, 1, 0.842f, ""),
  PV("dx_ratio_fine", "dRatio F", 0, 1, 0.329f, ""),
  PV("dx_mod_attack", "dMod Att", 0, 1, 0.230f, ""),
  PV("dx_mod_decay", "dMod Dec", 0, 1, 0.800f, ""),
  PV("dx_mod_sustain", "dMod Sus", 0, 1, 0.050f, ""),
  PV("dx_mod_release", "dMod Rel", 0, 1, 0.800f, ""),
  PV("dx_vel_sens", "dVel Sense", 0, 1, 0.900f, ""),
  PV("dx_vibrato", "dVibrato", 0, 1, 0.000f, ""),
  PV("dx_octave", "dOctave", 0, 1, 0.500f, ""),
  PV("dx_fine", "dFine", 0, 1, 0.500f, ""),
  PV("dx_richness", "dRichness", 0, 1, 0.447f, ""),
  PV("dx_through", "dMod Thru", 0, 1, 0.000f, ""),
  PV("dx_lfo_rate", "dLFO Rate", 0, 1, 0.414f, ""),

  PE("sub_type", "subType", 0, 3, 0, "", 4, SUB_TYPES),
  PV("sub_level", "subLevel", 0, 1, 0.500f, ""),
  PV("sub_tune", "subTune", 0, 1, 0.500f, ""),
  PV("sub_dry", "subDry", 0, 1, 0.700f, ""),
  PV("sub_thresh", "subThresh", 0, 1, 0.500f, ""),
  PV("sub_release", "subRelease", 0, 1, 0.500f, ""),

  PV("fx_reverb", "Room", 0, 1, 0.000f, ""),
  PE("fx_sat_type", "Saturation", 0, 2, 0, "", 3, SATURATION),
  PV("fx_drive", "Drive", 0, 1, 0.000f, ""),
  PE("fx_rotary_on", "Leslie", 0, 1, 0, "", 2, ON_OFF),
  PE("fx_rotary_speed", "Rotor Speed", 0, 2, 1, "", 3, ROTARY),
  PV("fx_rotary_depth", "Rotor Depth", 0, 1, 0.000f, ""),
  PV("fx_rotary_balance", "Rotor Bal", 0, 1, 0.500f, ""),
  PV("fx_phaser", "Phaser", 0, 1, 0.000f, ""),
  PV("fx_chorus", "Chorus", 0, 1, 0.000f, ""),
  PV("fx_flanger", "Flanger", 0, 1, 0.000f, ""),
  PV("fx_tremolo", "Tremolo", 0, 1, 0.000f, ""),
  PV("fx_pan", "Auto Pan", 0, 1, 0.000f, ""),
  PV("fx_ring", "Ring Mod", 0, 1, 0.000f, ""),
  PV("fx_crush", "Bit Crush", 0, 1, 0.000f, ""),
  PE("fx_delay_type", "Echo Type", 0, 2, 0, "", 3, DELAYS),
  PV("fx_delay_mix", "Echo Mix", 0, 1, 0.000f, ""),
  PV("fx_delay_ms", "Echo Time", 80, 240, 160, "ms"),
  PV("fx_delay_fb", "Echo Feed", 0, 1, 0.000f, ""),

  PV("fx_rotary_drive", "Rotor Drive", 0, 1, 0.000f, ""),
  PV("fx_phaser_rate", "Phaser Rate", 0.05f, 8.0f, 0.650f, "Hz"),
  PV("fx_chorus_rate", "Chorus Rate", 0.05f, 5.0f, 0.300f, "Hz"),

  PV("jx10_osc_mix", "jOSC Mix", 0, 1, 0.000f, ""),
  PV("jx10_osc_tune", "jOSC Tune", 0, 1, 0.250f, ""),
  PV("jx10_osc_fine", "jOSC Fine", 0, 1, 0.500f, ""),
  PV("jx10_glide", "jGlide", 0, 1, 0.000f, ""),
  PV("jx10_glide_rate", "jGlide Rate", 0, 1, 0.350f, ""),
  PV("jx10_glide_bend", "jGlide Bend", 0, 1, 0.500f, ""),
  PV("jx10_vcf_freq", "jVCF Freq", 0, 1, 1.000f, ""),
  PV("jx10_vcf_reso", "jVCF Reso", 0, 1, 0.150f, ""),
  PV("jx10_vcf_env", "jVCF<Env", 0, 1, 0.750f, ""),
  PV("jx10_vcf_lfo", "jVCF<LFO", 0, 1, 0.000f, ""),
  PV("jx10_vcf_vel", "jVCF<Vel", 0, 1, 0.500f, ""),
  PV("jx10_vcf_att", "jVCF Att", 0, 1, 0.000f, ""),
  PV("jx10_vcf_dec", "jVCF Dec", 0, 1, 0.300f, ""),
  PV("jx10_vcf_sus", "jVCF Sus", 0, 1, 0.000f, ""),
  PV("jx10_vcf_rel", "jVCF Rel", 0, 1, 0.250f, ""),
  PV("jx10_env_att", "jEnv Att", 0, 1, 0.000f, ""),
  PV("jx10_env_dec", "jEnv Dec", 0, 1, 0.500f, ""),
  PV("jx10_env_sus", "jEnv Sus", 0, 1, 1.000f, ""),
  PV("jx10_env_rel", "jEnv Rel", 0, 1, 0.300f, ""),
  PV("jx10_lfo_rate", "jLFO Rate", 0, 1, 0.810f, ""),
  PV("jx10_vibrato", "jVibrato", 0, 1, 0.500f, ""),
  PV("jx10_noise", "jNoise", 0, 1, 0.000f, ""),
  PV("jx10_octave", "jOctave", 0, 1, 0.500f, ""),
  PV("jx10_tuning", "jTuning", 0, 1, 0.500f, ""),

  PV("fx_voc_mix", "Vocoder", 0, 1, 0.000f, ""),
  PE("fx_voc_in", "Voc Mod In", 0, 1, 0, "", 2, MOD_INPUTS),
  PV("fx_voc_out", "Voc Output", 0, 1, 0.500f, ""),
  PV("fx_voc_hi_thru", "Voc Hi Thru", 0, 1, 0.400f, ""),
  PV("fx_voc_hi_band", "Voc Hi Band", 0, 1, 0.400f, ""),
  PV("fx_voc_env", "Voc Envelope", 0, 1, 0.160f, ""),
  PV("fx_voc_q", "Voc Filter Q", 0, 1, 0.550f, ""),
  PV("fx_voc_mid_freq", "Voc Mid Freq", 0, 1, 0.667f, ""),
  PE("fx_voc_quality", "Voc Quality", 0, 1, 0, "", 2, VOC_BANDS),
  PV("fx_talk_mix", "Talkbox", 0, 1, 0.000f, ""),
  PV("fx_talk_wet", "Talk Wet", 0, 1, 0.000f, ""),
  PV("fx_talk_dry", "Talk Dry", 0, 1, 1.000f, ""),
  PE("fx_talk_swap", "Talk Mod In", 0, 1, 0, "", 2, MOD_INPUTS),
  PV("fx_talk_quality", "Talk Quality", 0, 1, 1.000f, "")
};

#define GROUP(n) n " · "
/* "TAB · CARD": the colour rack sits on RACK FX; the two input processors
 * have their own VOX FX tab so they are easy to find in the plugin. */
static const char *const GROUPS[P_COUNT] = {
  GROUP("PRESETS")"PRESETS", GROUP("PRESETS")"PRESETS",
  GROUP("PERFORMANCE")"PERFORMANCE", GROUP("PERFORMANCE")"PERFORMANCE",
  GROUP("PERFORMANCE")"PERFORMANCE", GROUP("PERFORMANCE")"PERFORMANCE",
  GROUP("PERFORMANCE")"PERFORMANCE", GROUP("PERFORMANCE")"PERFORMANCE",
  GROUP("PERFORMANCE")"PERFORMANCE",

  GROUP("VOICE")"VOICE", GROUP("ENVELOPE")"ENVELOPE", GROUP("VOICE")"VOICE",
  GROUP("VOICE")"VOICE", GROUP("ENVELOPE")"ENVELOPE", GROUP("ENVELOPE")"ENVELOPE",
  GROUP("ENVELOPE")"ENVELOPE", GROUP("MODULATION")"MODULATION", GROUP("VOICE")"VOICE",
  GROUP("MODULATION")"MODULATION", GROUP("MODULATION")"MODULATION", GROUP("MODULATION")"MODULATION",

  GROUP("VOICE")"VOICE", GROUP("ENVELOPE")"ENVELOPE", GROUP("VOICE")"VOICE",
  GROUP("ENVELOPE")"ENVELOPE", GROUP("MODULATION")"MODULATION", GROUP("MODULATION")"MODULATION",
  GROUP("ENVELOPE")"ENVELOPE", GROUP("MODULATION")"MODULATION", GROUP("VOICE")"VOICE",
  GROUP("MODULATION")"MODULATION", GROUP("MODULATION")"MODULATION", GROUP("VOICE")"VOICE",

  GROUP("ENVELOPE")"ENVELOPE", GROUP("ENVELOPE")"ENVELOPE", GROUP("ENVELOPE")"ENVELOPE",
  GROUP("VOICE")"VOICE", GROUP("VOICE")"VOICE", GROUP("ENVELOPE")"ENVELOPE",
  GROUP("ENVELOPE")"ENVELOPE", GROUP("ENVELOPE")"ENVELOPE", GROUP("ENVELOPE")"ENVELOPE",
  GROUP("ENVELOPE")"ENVELOPE", GROUP("MODULATION")"MODULATION", GROUP("VOICE")"VOICE",
  GROUP("MODULATION")"MODULATION", GROUP("VOICE")"VOICE", GROUP("MODULATION")"MODULATION",
  GROUP("MODULATION")"MODULATION",

  GROUP("VOICE")"VOICE", GROUP("VOICE")"VOICE", GROUP("MODULATION")"MODULATION",
  GROUP("VOICE")"VOICE", GROUP("ENVELOPE")"ENVELOPE", GROUP("ENVELOPE")"ENVELOPE",

  GROUP("RACK FX")"SPACE",
  GROUP("RACK FX")"DRIVE", GROUP("RACK FX")"DRIVE",
  GROUP("RACK FX")"ROTARY", GROUP("RACK FX")"ROTARY", GROUP("RACK FX")"ROTARY", GROUP("RACK FX")"ROTARY",
  GROUP("RACK FX")"MOD", GROUP("RACK FX")"MOD", GROUP("RACK FX")"MOD",
  GROUP("RACK FX")"MOD", GROUP("RACK FX")"MOD", GROUP("RACK FX")"MOD",
  GROUP("RACK FX")"DRIVE",
  GROUP("RACK FX")"TIME", GROUP("RACK FX")"TIME", GROUP("RACK FX")"TIME", GROUP("RACK FX")"TIME",
  GROUP("RACK FX")"ROTARY",
  GROUP("RACK FX")"MOD", GROUP("RACK FX")"MOD",

  GROUP("JX10")"OSC", GROUP("JX10")"OSC", GROUP("JX10")"OSC",
  GROUP("JX10")"GLIDE", GROUP("JX10")"GLIDE", GROUP("JX10")"GLIDE",
  GROUP("JX10")"VCF", GROUP("JX10")"VCF", GROUP("JX10")"VCF",
  GROUP("JX10")"VCF", GROUP("JX10")"VCF", GROUP("JX10")"VCF",
  GROUP("JX10")"VCF", GROUP("JX10")"VCF", GROUP("JX10")"VCF",
  GROUP("JX10")"ENV", GROUP("JX10")"ENV", GROUP("JX10")"ENV", GROUP("JX10")"ENV",
  GROUP("JX10")"LFO", GROUP("JX10")"LFO", GROUP("JX10")"LFO",
  GROUP("JX10")"LFO", GROUP("JX10")"LFO",

  GROUP("VOX FX")"VOCODER", GROUP("VOX FX")"VOCODER", GROUP("VOX FX")"VOCODER",
  GROUP("VOX FX")"VOCODER", GROUP("VOX FX")"VOCODER", GROUP("VOX FX")"VOCODER",
  GROUP("VOX FX")"VOCODER", GROUP("VOX FX")"VOCODER", GROUP("VOX FX")"VOCODER",
  GROUP("VOX FX")"TALKBOX", GROUP("VOX FX")"TALKBOX", GROUP("VOX FX")"TALKBOX",
  GROUP("VOX FX")"TALKBOX", GROUP("VOX FX")"TALKBOX"
};

static const vibe_card CARDS[] = {
  { "PRESETS", 6, "mda factory programs; applying one copies it into parameters" },
  { "PERFORMANCE", 6, "keys, pads, arpeggiator and the built-in demo" },
  { "VOICE", 6, "the sound generator of the selected engine" },
  { "ENVELOPE", 6, "amp and modulator contours" },
  { "MODULATION", 6, "tuning, stereo, LFO and vibrato" },
  { "SPACE", 6, "fixed-memory Schroeder room" },
  { "DRIVE", 6, "solid-state / tube saturation and bit crush" },
  { "ROTARY", 6, "two-rotor Leslie cabinet: motors, depth and horn drive" },
  { "MOD", 6, "phaser, chorus, flanger, tremolo, auto-pan and ring mod" },
  { "TIME", 6, "ping-pong and tape echo" },
  { "OSC", 6, "JX10 oscillator mix, tuning and glide" },
  { "GLIDE", 6, "JX10 glide mode, rate and bend" },
  { "VCF", 6, "JX10 state-variable filter and its contours" },
  { "ENV", 6, "JX10 amplifier envelope" },
  { "LFO", 6, "JX10 LFO, vibrato, noise and tuning" },
  { "VOCODER", 6, "mda 8/16-band vocoder driven by an audio input" },
  { "TALKBOX", 6, "mda LPC talkbox driven by an audio input" }
};
#define CARD_COUNT ((int)(sizeof CARDS / sizeof CARDS[0]))

/* ---- atomic parameter snapshots and the note ring -------------------------- */
static volatile int g_params[P_COUNT];
static float ui_vals[P_COUNT];
static int applying;

static int aget(const volatile int *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static void aset(volatile int *p, int v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
static int scaled(float v) { return (int)(v * 1000.0f + (v >= 0.0f ? 0.5f : -0.5f)); }
static float q1000(int v) { return (float)v * 0.001f; }

#define QN 64
static volatile unsigned char q_type[QN], q_note[QN], q_vel[QN], q_engine[QN];
static volatile unsigned int qw, qr;

static void post_note(int type, int note, int vel, int engine)
{
  unsigned int w, r;
  VIBE_ACQUIRE();
  r = qr; w = qw;
  if (w - r >= QN) { VIBE_RELEASE(); return; }
  q_note[w % QN] = (unsigned char)(note & 127);
  q_vel[w % QN] = (unsigned char)(vel & 127);
  q_type[w % QN] = (unsigned char)type;
  q_engine[w % QN] = (unsigned char)(engine & 7);
  VIBE_RELEASE();
  qw = w + 1;
}

static void post_all_off(void)
{
  post_note(3, 0, 0, 0);
}

/* ---- interface state ------------------------------------------------------ */
enum { UI_SOUND, UI_ENV, UI_LFO, UI_ARP, UI_FX, UI_SEQ, UI_N };
static const char *const PAGE_NAMES[UI_N] = { "SOUND", "ENV", "LFO", "ARP", "FX", "SEQ" };
static const char *const F_LABELS[6] = { "PAGE", "PREV", "DEMO", "NEXT", "HELP", "SAVE" };
static int ui_page, help;
static const char *preset_name = "mda Piano";
static char sub_preset_name[16];
static volatile int rotor_hz100, meter_x1000;
static volatile int demo_cmd, demo_playing;
static int status_pending;
static char status[192];
static int status_len;

static const char *const HELP[] = {
  "KEYS / MIDI", "play the selected mda engine",
  "PADS 1-16", "audition a note and choose a factory program",
  "K1 - K6", "SOUND ENV LFO ARP FX SEQ",
  "ENC 1 - 4", "the four values on the open page",
  "ENC A / B", "change page / step program",
  "F1 / F6", "next page / save state to the project",
  "F2 / F4", "previous / next program",
  "F3 / PLAY", "start or stop the built-in demo",
  "F5 / HOME", "this overview; HOME again closes it",
  "DATA+ENTER", "FOCUS: turn DATA, press ENTER to select",
  "REC", "panic: all notes off",
  "EDITOR", "factory presets, per-engine parameters, demo"
};
#define HELP_PAIRS ((int)(sizeof HELP / sizeof HELP[0]) / 2)

static void append_text(char *dst, int *n, const char *s)
{
  while (*s && *n < 160) dst[(*n)++] = *s++;
  dst[*n] = 0;
}

static void append_number(char *dst, int *n, int v)
{
  char tmp[16];
  int i = 0, neg = v < 0;
  unsigned int x = neg ? (unsigned int)(-v) : (unsigned int)v;
  if (x == 0) tmp[i++] = '0';
  while (x) { tmp[i++] = (char)('0' + x % 10); x /= 10; }
  if (neg) tmp[i++] = '-';
  while (i > 0) dst[(*n)++] = tmp[--i];
  dst[*n] = 0;
}

static int page_param(int page, int slot)
{
  int eng = (int)(q1000(aget(&g_params[P_ENGINE])) + 0.5f);
  static const int fixed[UI_N][4] = {
    { P_ENGINE, P_PROGRAM, P_MASTER, P_OCTAVE },
    { 0, 0, 0, 0 }, { 0, 0, 0, 0 },
    { P_ARP_ON, P_ARP_RATE, P_ARP_OCTAVE, P_TRANSPOSE },
    { P_FX_REVERB, P_FX_ROTARY_ON, P_FX_ROTARY_SPEED, P_FX_ROTARY_DEPTH },
    { P_DEMO_LOOP, P_FX_CHORUS_MIX, P_FX_DELAY_TYPE, P_FX_DELAY_MIX }
  };
  if (page == UI_SOUND || page == UI_ARP || page == UI_FX || page == UI_SEQ)
    return fixed[page][slot];
  if (eng == 0) {
    static const int a[2][4] = {
      { P_PIANO_DECAY, P_PIANO_RELEASE, P_PIANO_HARDNESS, P_PIANO_VEL_CURVE },
      { P_PIANO_STEREO, P_PIANO_FINE, P_PIANO_RANDOM, P_PIANO_STRETCH }
    };
    return a[page == UI_ENV ? 0 : 1][slot];
  }
  if (eng == 1) {
    static const int a[2][4] = {
      { P_EPIANO_DECAY, P_EPIANO_RELEASE, P_EPIANO_HARDNESS, P_EPIANO_VEL_SENS },
      { P_EPIANO_MOD, P_EPIANO_LFO_RATE, P_EPIANO_STEREO, P_EPIANO_DRIVE }
    };
    return a[page == UI_ENV ? 0 : 1][slot];
  }
  if (eng == 2 && page == UI_ENV) {
    static const int a[4] = { P_SUB_TYPE, P_SUB_LEVEL, P_SUB_THRESH, P_SUB_RELEASE };
    return a[slot];
  }
  if (eng == 2 && page == UI_LFO) {
    static const int a[4] = { P_SUB_TUNE, P_SUB_DRY, P_DX_VIBRATO, P_DX_LFO_RATE };
    return a[slot];
  }
  if (eng == 4) {
    static const int a[2][4] = {
      { P_JX10_ENV_ATT, P_JX10_ENV_DEC, P_JX10_ENV_SUS, P_JX10_ENV_REL },
      { P_JX10_LFO_RATE, P_JX10_VIBRATO, P_JX10_OCTAVE, P_JX10_TUNING }
    };
    return a[page == UI_ENV ? 0 : 1][slot];
  }
  {
    static const int a[2][4] = {
      { P_DX_ATT, P_DX_DEC, P_DX_REL, P_DX_MOD_ATT },
      { P_DX_VIBRATO, P_DX_LFO_RATE, P_DX_RICHNESS, P_DX_THROUGH }
    };
    return a[page == UI_ENV ? 0 : 1][slot];
  }
}

static int program_count(int eng)
{
  if (eng == 0) return MDA_PIANO_PRESET_COUNT;
  if (eng == 1) return MDA_EPIANO_PRESET_COUNT;
  if (eng == 3) return MDA_DX_PRESET_COUNT;
  if (eng == 4) return MDA_JX10_PRESET_COUNT;
  return 8;
}

/* set_param and apply_program_real call each other, so set_param is declared
 * here before the program loader. */
static void set_param(int id, float v);

static void apply_program_real(int slot)
{
  int eng = (int)(q1000(aget(&g_params[P_ENGINE])) + 0.5f);
  int n = program_count(eng);
  int i;
  if (slot < 0) slot = 0;
  if (slot >= n) slot = n - 1;
  applying = 1;
  set_param(P_PROGRAM, (float)slot);
  if (eng == 0) {
    const mda_preset12 *p = &MDA_PIANO_PRESETS[slot];
    for (i = 0; i < 12; i++) set_param(P_PIANO_DECAY + i, p->p[i]);
    preset_name = p->name;
  } else if (eng == 1) {
    const mda_preset12 *p = &MDA_EPIANO_PRESETS[slot];
    for (i = 0; i < 12; i++) set_param(P_EPIANO_DECAY + i, p->p[i]);
    preset_name = p->name;
  } else if (eng == 3) {
    const mda_preset16 *p = &MDA_DX_PRESETS[slot];
    for (i = 0; i < 16; i++) set_param(P_DX_ATT + i, p->p[i]);
    preset_name = p->name;
  } else if (eng == 4) {
    const mda_preset24 *p = &MDA_JX10_PRESETS[slot];
    for (i = 0; i < 24; i++) set_param(P_JX10_OSC_MIX + i, p->p[i]);
    preset_name = p->name;
  } else {
    set_param(P_SUB_TYPE, (float)(slot & 3));
    set_param(P_SUB_LEVEL, 0.35f + 0.06f * (float)(slot % 8));
    set_param(P_SUB_TUNE, 0.30f + 0.05f * (float)(slot % 8));
    set_param(P_SUB_DRY, 0.55f + 0.04f * (float)(slot % 8));
    set_param(P_SUB_THRESH, 0.35f + 0.05f * (slot % 5));
    set_param(P_SUB_RELEASE, 0.40f + 0.04f * (slot % 6));
    set_param(P_DX_ATT, 0.0f);
    set_param(P_DX_DEC, 0.45f);
    set_param(P_DX_REL, 0.30f);
    set_param(P_DX_RATIO_COARSE, 0.28f + 0.06f * (float)(slot % 5));
    set_param(P_DX_RATIO_FINE, 0.0f);
    set_param(P_DX_RICHNESS, 0.40f);
    {
      int n = 0;
      append_text(sub_preset_name, &n, "SUB ");
      append_number(sub_preset_name, &n, slot + 1);
    }
    preset_name = sub_preset_name;
  }
  applying = 0;
  status_pending = 1;
}

static void set_param(int id, float v)
{
  int old;
  if (id < 0 || id >= P_COUNT) return;
  v = vd_clamp(v, PARAMS[id].min, PARAMS[id].max);
  if (PARAMS[id].steps > 1) {
    int k = (int)(v + 0.5f);
    if (k < 0) k = 0;
    if (k >= PARAMS[id].steps) k = PARAMS[id].steps - 1;
    v = (float)k + PARAMS[id].min;
  }
  old = aget(&g_params[id]);
  ui_vals[id] = v;
  aset(&g_params[id], scaled(v));
  vibe_param_set(id, v);

  if (!applying && id == P_ENGINE && old != scaled(v)) {
    post_all_off();
    apply_program_real(0);
  } else if (!applying && id == P_PROGRAM) {
    apply_program_real((int)(v + 0.5f));
  } else if (!applying && (id == P_OCTAVE || id == P_TRANSPOSE) && old != scaled(v)) {
    post_all_off();
  }
  if (id == P_ENGINE || id == P_PROGRAM) status_pending = 1;
}

static void nudge(int id, float d)
{
  float step = PARAMS[id].steps > 1 ? 1.0f : (PARAMS[id].max - PARAMS[id].min) / 100.0f;
  if (PARAMS[id].max - PARAMS[id].min <= 4.0f) step = 0.05f;
  set_param(id, ui_vals[id] + d * step);
}

/* ---- state ---------------------------------------------------------------- */
static void store_state(void)
{
  int32_t buf[P_COUNT];
  int i;
  for (i = 0; i < P_COUNT; i++) buf[i] = (int32_t)aget(&g_params[i]);
  vibe_store_write("mda-vibe-state", buf, (int)sizeof buf);
  status_pending = 1;
}

static void load_state(void)
{
  int32_t buf[P_COUNT];
  int n = vibe_store_read("mda-vibe-state", buf, (int)sizeof buf);
  int count = n / (int)sizeof(int32_t);
  int i;
  if (n <= 0 || count > P_COUNT) return;
  for (i = 0; i < count; i++) {
    float v = (float)buf[i] * 0.001f;
    if (v < PARAMS[i].min || v > PARAMS[i].max) return;
  }
  applying = 1;
  for (i = 0; i < count; i++) {
    float v = (float)buf[i] * 0.001f;
    if (PARAMS[i].steps > 1) {
      int k = (int)(v + 0.5f);
      if (k < 0) k = 0;
      if (k >= PARAMS[i].steps) k = PARAMS[i].steps - 1;
      v = (float)k + PARAMS[i].min;
    }
    ui_vals[i] = v;
    aset(&g_params[i], scaled(v));
    vibe_param_set(i, v);
  }
  applying = 0;
  {
    int eng = (int)(q1000(aget(&g_params[P_ENGINE])) + 0.5f);
    int slot = (int)(q1000(aget(&g_params[P_PROGRAM])) + 0.5f);
    apply_program_real(slot);
    (void)eng;
  }
  status_pending = 1;
}

/* ---- demo ----------------------------------------------------------------- */
typedef struct { int t_ms, note, vel; } demo_step;
static const demo_step DEMO[] = {
  {   0, 48, 100 }, {   0, 55, 88 }, {   0, 60, 82 }, {   0, 64, 74 },
  { 620, 48, 0 }, { 620, 55, 0 }, { 620, 60, 0 }, { 620, 64, 0 },
  { 700, 53, 96 }, { 700, 60, 86 }, { 700, 65, 78 }, { 700, 69, 72 },
  {1320, 53, 0 }, {1320, 60, 0 }, {1320, 65, 0 }, {1320, 69, 0 },
  {1400, 50, 98 }, {1400, 57, 88 }, {1400, 62, 80 }, {1400, 67, 72 },
  {2020, 50, 0 }, {2020, 57, 0 }, {2020, 62, 0 }, {2020, 67, 0 },
  {2100, 55, 94 }, {2100, 62, 86 }, {2100, 67, 78 }, {2100, 72, 70 },
  {2720, 55, 0 }, {2720, 62, 0 }, {2720, 67, 0 }, {2720, 72, 0 },
  {2800, 48, 100 }, {2800, 55, 90 }, {2800, 60, 82 }, {2800, 64, 76 },
  {3420, 48, 0 }, {3420, 55, 0 }, {3420, 60, 0 }, {3420, 64, 0 },
  {3500, 57, 96 }, {3500, 64, 86 }, {3500, 69, 78 }, {3500, 76, 70 },
  {4120, 57, 0 }, {4120, 64, 0 }, {4120, 69, 0 }, {4120, 76, 0 },
  {4200, 53, 96 }, {4200, 60, 86 }, {4200, 65, 78 }, {4200, 72, 70 },
  {4820, 53, 0 }, {4820, 60, 0 }, {4820, 65, 0 }, {4820, 72, 0 },
  {4900, 50, 96 }, {4900, 62, 86 }, {4900, 69, 78 },
  {5500, 50, 0 }, {5500, 62, 0 }, {5500, 69, 0 },
  {5600, 48, 102 }, {5600, 60, 92 }, {5600, 67, 84 },
  {6200, 48, 0 }, {6200, 60, 0 }, {6200, 67, 0 },
  {6300, 55, 98 }, {6300, 64, 88 }, {6300, 72, 80 },
  {6900, 55, 0 }, {6900, 64, 0 }, {6900, 72, 0 },
  {7000, 50, 96 }, {7000, 62, 88 }, {7000, 71, 78 },
  {7600, 50, 0 }, {7600, 62, 0 }, {7600, 71, 0 }
};
#define DEMO_COUNT ((int)(sizeof DEMO / sizeof DEMO[0]))

static void toggle_demo(void)
{
  int playing = __atomic_load_n(&demo_playing, __ATOMIC_ACQUIRE);
  __atomic_store_n(&demo_cmd, playing ? 2 : 1, __ATOMIC_RELEASE);
}

static void stop_demo(void)
{
  __atomic_store_n(&demo_cmd, 2, __ATOMIC_RELEASE);
}

/* ---- audio control snapshots ---------------------------------------------- */
static float AUDIO_SR = 48000.0f;
static mda_piano_ctrl pc;
static mda_epiano_ctrl ec;
static mda_dx_ctrl dc;
static mda_sub_ctrl sc;
static mda_jx10_ctrl jc;
static mda_fx_ctrl fc;

static void fill_controls(void)
{
  pc.decay = q1000(aget(&g_params[P_PIANO_DECAY]));
  pc.release = q1000(aget(&g_params[P_PIANO_RELEASE]));
  pc.hardness = q1000(aget(&g_params[P_PIANO_HARDNESS]));
  pc.vel_hard = q1000(aget(&g_params[P_PIANO_VEL_HARD]));
  pc.muffle = q1000(aget(&g_params[P_PIANO_MUFFLE]));
  pc.vel_muffle = q1000(aget(&g_params[P_PIANO_VEL_MUFFLE]));
  pc.vel_curve = q1000(aget(&g_params[P_PIANO_VEL_CURVE]));
  pc.stereo = q1000(aget(&g_params[P_PIANO_STEREO]));
  pc.poly = q1000(aget(&g_params[P_PIANO_POLY]));
  pc.fine = q1000(aget(&g_params[P_PIANO_FINE]));
  pc.random = q1000(aget(&g_params[P_PIANO_RANDOM]));
  pc.stretch = q1000(aget(&g_params[P_PIANO_STRETCH]));

  ec.decay = q1000(aget(&g_params[P_EPIANO_DECAY]));
  ec.release = q1000(aget(&g_params[P_EPIANO_RELEASE]));
  ec.hardness = q1000(aget(&g_params[P_EPIANO_HARDNESS]));
  ec.treble = q1000(aget(&g_params[P_EPIANO_TREBLE]));
  ec.modulation = q1000(aget(&g_params[P_EPIANO_MOD]));
  ec.lfo_rate = q1000(aget(&g_params[P_EPIANO_LFO_RATE]));
  ec.vel_sens = q1000(aget(&g_params[P_EPIANO_VEL_SENS]));
  ec.stereo = q1000(aget(&g_params[P_EPIANO_STEREO]));
  ec.poly = q1000(aget(&g_params[P_EPIANO_POLY]));
  ec.fine = q1000(aget(&g_params[P_EPIANO_FINE]));
  ec.random = q1000(aget(&g_params[P_EPIANO_RANDOM]));
  ec.drive = q1000(aget(&g_params[P_EPIANO_DRIVE]));

  dc.att = q1000(aget(&g_params[P_DX_ATT]));
  dc.dec = q1000(aget(&g_params[P_DX_DEC]));
  dc.rel = q1000(aget(&g_params[P_DX_REL]));
  dc.ratio_coarse = q1000(aget(&g_params[P_DX_RATIO_COARSE]));
  dc.ratio_fine = q1000(aget(&g_params[P_DX_RATIO_FINE]));
  dc.mod_att = q1000(aget(&g_params[P_DX_MOD_ATT]));
  dc.mod_dec = q1000(aget(&g_params[P_DX_MOD_DEC]));
  dc.mod_sus = q1000(aget(&g_params[P_DX_MOD_SUS]));
  dc.mod_rel = q1000(aget(&g_params[P_DX_MOD_REL]));
  dc.vel_sens = q1000(aget(&g_params[P_DX_VEL_SENS]));
  dc.vibrato = q1000(aget(&g_params[P_DX_VIBRATO]));
  dc.octave = q1000(aget(&g_params[P_DX_OCTAVE]));
  dc.fine = q1000(aget(&g_params[P_DX_FINE]));
  dc.richness = q1000(aget(&g_params[P_DX_RICHNESS]));
  dc.through = q1000(aget(&g_params[P_DX_THROUGH]));
  dc.lfo_rate = q1000(aget(&g_params[P_DX_LFO_RATE]));

  sc.type = q1000(aget(&g_params[P_SUB_TYPE]));
  sc.level = q1000(aget(&g_params[P_SUB_LEVEL]));
  sc.tune = q1000(aget(&g_params[P_SUB_TUNE]));
  sc.dry = q1000(aget(&g_params[P_SUB_DRY]));
  sc.thresh = q1000(aget(&g_params[P_SUB_THRESH]));
  sc.release = q1000(aget(&g_params[P_SUB_RELEASE]));

  jc.osc_mix = q1000(aget(&g_params[P_JX10_OSC_MIX]));
  jc.osc_tune = q1000(aget(&g_params[P_JX10_OSC_TUNE]));
  jc.osc_fine = q1000(aget(&g_params[P_JX10_OSC_FINE]));
  jc.glide = q1000(aget(&g_params[P_JX10_GLIDE]));
  jc.glide_rate = q1000(aget(&g_params[P_JX10_GLIDE_RATE]));
  jc.glide_bend = q1000(aget(&g_params[P_JX10_GLIDE_BEND]));
  jc.vcf_freq = q1000(aget(&g_params[P_JX10_VCF_FREQ]));
  jc.vcf_reso = q1000(aget(&g_params[P_JX10_VCF_RESO]));
  jc.vcf_env = q1000(aget(&g_params[P_JX10_VCF_ENV]));
  jc.vcf_lfo = q1000(aget(&g_params[P_JX10_VCF_LFO]));
  jc.vcf_vel = q1000(aget(&g_params[P_JX10_VCF_VEL]));
  jc.vcf_att = q1000(aget(&g_params[P_JX10_VCF_ATT]));
  jc.vcf_dec = q1000(aget(&g_params[P_JX10_VCF_DEC]));
  jc.vcf_sus = q1000(aget(&g_params[P_JX10_VCF_SUS]));
  jc.vcf_rel = q1000(aget(&g_params[P_JX10_VCF_REL]));
  jc.env_att = q1000(aget(&g_params[P_JX10_ENV_ATT]));
  jc.env_dec = q1000(aget(&g_params[P_JX10_ENV_DEC]));
  jc.env_sus = q1000(aget(&g_params[P_JX10_ENV_SUS]));
  jc.env_rel = q1000(aget(&g_params[P_JX10_ENV_REL]));
  jc.lfo_rate = q1000(aget(&g_params[P_JX10_LFO_RATE]));
  jc.vibrato = q1000(aget(&g_params[P_JX10_VIBRATO]));
  jc.noise = q1000(aget(&g_params[P_JX10_NOISE]));
  jc.octave = q1000(aget(&g_params[P_JX10_OCTAVE]));
  jc.tuning = q1000(aget(&g_params[P_JX10_TUNING]));

  fc.reverb_mix = q1000(aget(&g_params[P_FX_REVERB]));
  fc.sat_type = q1000(aget(&g_params[P_FX_SAT_TYPE]));
  fc.drive = q1000(aget(&g_params[P_FX_DRIVE]));
  fc.rotary_on = q1000(aget(&g_params[P_FX_ROTARY_ON]));
  fc.rotary_speed = q1000(aget(&g_params[P_FX_ROTARY_SPEED]));
  fc.rotary_depth = q1000(aget(&g_params[P_FX_ROTARY_DEPTH]));
  fc.rotary_balance = q1000(aget(&g_params[P_FX_ROTARY_BALANCE]));
  fc.phaser_mix = q1000(aget(&g_params[P_FX_PHASER_MIX]));
  fc.chorus_mix = q1000(aget(&g_params[P_FX_CHORUS_MIX]));
  fc.flanger_mix = q1000(aget(&g_params[P_FX_FLANGER_MIX]));
  fc.trem_depth = q1000(aget(&g_params[P_FX_TREM]));
  fc.pan_depth = q1000(aget(&g_params[P_FX_PAN]));
  fc.ring_mix = q1000(aget(&g_params[P_FX_RING_MIX]));
  fc.crush_mix = q1000(aget(&g_params[P_FX_CRUSH_MIX]));
  fc.delay_type = q1000(aget(&g_params[P_FX_DELAY_TYPE]));
  fc.delay_mix = q1000(aget(&g_params[P_FX_DELAY_MIX]));
  fc.delay_ms = q1000(aget(&g_params[P_FX_DELAY_MS]));
  fc.delay_fb = q1000(aget(&g_params[P_FX_DELAY_FB]));
  fc.rotary_drive = q1000(aget(&g_params[P_FX_ROTARY_DRIVE]));
  fc.phaser_rate = q1000(aget(&g_params[P_FX_PHASER_RATE]));
  fc.chorus_rate = q1000(aget(&g_params[P_FX_CHORUS_RATE]));
  fc.voc_mix = q1000(aget(&g_params[P_FX_VOC_MIX]));
  fc.voc_in = q1000(aget(&g_params[P_FX_VOC_IN]));
  fc.voc_out = q1000(aget(&g_params[P_FX_VOC_OUT]));
  fc.voc_hi_thru = q1000(aget(&g_params[P_FX_VOC_HI_THRU]));
  fc.voc_hi_band = q1000(aget(&g_params[P_FX_VOC_HI_BAND]));
  fc.voc_env = q1000(aget(&g_params[P_FX_VOC_ENV]));
  fc.voc_q = q1000(aget(&g_params[P_FX_VOC_Q]));
  fc.voc_mid_freq = q1000(aget(&g_params[P_FX_VOC_MID_FREQ]));
  fc.voc_quality = q1000(aget(&g_params[P_FX_VOC_QUALITY]));
  fc.talk_mix = q1000(aget(&g_params[P_FX_TALK_MIX]));
  fc.talk_wet = q1000(aget(&g_params[P_FX_TALK_WET]));
  fc.talk_dry = q1000(aget(&g_params[P_FX_TALK_DRY]));
  fc.talk_swap = q1000(aget(&g_params[P_FX_TALK_SWAP]));
  fc.talk_quality = q1000(aget(&g_params[P_FX_TALK_QUALITY]));

  /* Publish before the note queue is drained: note_on() reads the engine's
   * CURRENT controls, not the locals filled above. Without this the ROM
   * engines play with the all-zero static defaults. */
  mda_piano_set_ctrl(&pc);
  mda_epiano_set_ctrl(&ec);
  mda_dx_set_ctrl(&dc);
  mda_sub_set_ctrl(&sc);
  mda_jx10_set_ctrl(&jc);
}

static void all_engines_off(void)
{
  mda_piano_all_off();
  mda_epiano_all_off();
  mda_dx_all_off();
  mda_sub_all_off();
  mda_jx10_all_off();
}

/* The performance octave / transpose are audio-flow locals, published once
 * per block. Applying them here keeps keys, pads, arpeggio and demo identical. */
static int note_shift;

static void engine_note_off(int eng, int note);

static int shifted_note(int note)
{
  note += note_shift;
  if (note < 0) note = 0;
  if (note > 127) note = 127;
  return note;
}

static void engine_note_on(int eng, int note, int vel)
{
  if (vel <= 0) { engine_note_off(eng, note); return; }
  note = shifted_note(note);
  if (eng == 0) mda_piano_note_on(note, vel);
  else if (eng == 1) mda_epiano_note_on(note, vel);
  else if (eng == 4) mda_jx10_note_on(note, vel);
  else mda_dx_note_on(note - 12, vel);
}

static void engine_note_off(int eng, int note)
{
  note = shifted_note(note);
  if (eng == 0) mda_piano_note_off(note);
  else if (eng == 1) mda_epiano_note_off(note);
  else if (eng == 4) mda_jx10_note_off(note);
  else {
    int dx = note - 12;
    if (dx < 0) dx = 0;
    if (dx > 127) dx = 127;
    mda_dx_note_off(dx);
  }
}

/* ---- arpeggiator and demo state, audio flow only -------------------------- */
static unsigned char held[128], held_vel[128];
static int arp_cursor, arp_current;
static float arp_phase;
static float demo_phase;
static int demo_index;

static void drain_queue(void)
{
  unsigned int t = qr, end = qw;
  VIBE_ACQUIRE();
  while (t != end) {
    int type = q_type[t % QN], note = q_note[t % QN], vel = q_vel[t % QN];
    int eng = q_engine[t % QN];
    if (type == 3) {
      int k;
      for (k = 0; k < 128; k++) held[k] = 0;
      all_engines_off();
      arp_current = -1;
    } else if (type == 1) {
      if (note < 128) { held[note & 127] = 1; held_vel[note & 127] = (unsigned char)(vel & 127); }
      if (!aget(&g_params[P_ARP_ON])) engine_note_on(eng, note, vel);
    } else if (type == 2) {
      if (note < 128) held[note & 127] = 0;
      if (!aget(&g_params[P_ARP_ON])) engine_note_off(eng, note);
    }
    t++;
  }
  qr = t;
  VIBE_RELEASE();
}

static void run_arp(int eng, int frames)
{
  static const unsigned char order[12] = { 0, 4, 7, 11, 4, 0, 7, 4, 11, 7, 4, 0 };
  int on = aget(&g_params[P_ARP_ON]) ? 1 : 0;
  int rate = aget(&g_params[P_ARP_RATE]);
  int oct = aget(&g_params[P_ARP_OCTAVE]);
  int base = -1, tries, k, found = -1;
  float bpm = 112.0f;
  const vibe_transport_info *tr = vibe_transport();
  float interval;

  if (!on) {
    if (arp_current >= 0) { engine_note_off(eng, arp_current); arp_current = -1; }
    arp_phase = 0.0f;
    return;
  }
  if (tr && tr->bpm > 20.0f) bpm = tr->bpm;
  rate = vd_clamp((float)rate, 1.0f, 8.0f);
  interval = (60.0f / bpm) / (2.0f * rate);
  for (k = 0; k < 128; k++) if (held[k]) { base = k; break; }
  if (base < 0) {
    if (arp_current >= 0) { engine_note_off(eng, arp_current); arp_current = -1; }
    return;
  }
  arp_phase += (float)frames / AUDIO_SR;
  while (arp_phase >= interval) {
    arp_phase -= interval;
    if (arp_current >= 0) engine_note_off(eng, arp_current);
    for (tries = 0; tries < 12; tries++) {
      int step = order[(arp_cursor + tries) % 12];
      int cand = base + step + 12 * oct;
      if (cand >= 0 && cand <= 127 && held[cand & 127]) { found = cand; arp_cursor += tries + 1; break; }
    }
    if (found < 0) { found = base + 12 * oct; arp_cursor++; }
    if (found < 0) found = 0;
    if (found > 127) found = 127;
    engine_note_on(eng, found, held_vel[found & 127] ? held_vel[found & 127] : 100);
    arp_current = found;
  }
}

static void run_demo(int eng, int frames)
{
  int cmd = __atomic_exchange_n(&demo_cmd, 0, __ATOMIC_ACQ_REL);
  int playing;
  if (cmd) {
    demo_index = 0;
    demo_phase = 0.0f;
    all_engines_off();
    playing = cmd == 1 ? 1 : 0;
    __atomic_store_n(&demo_playing, playing, __ATOMIC_RELEASE);
  }
  playing = __atomic_load_n(&demo_playing, __ATOMIC_ACQUIRE);
  if (!playing) return;

  while (demo_index < DEMO_COUNT && (float)DEMO[demo_index].t_ms * 0.001f <= demo_phase) {
    const demo_step *s = &DEMO[demo_index++];
    if (s->vel) engine_note_on(eng, s->note, s->vel);
    else engine_note_off(eng, s->note);
  }
  demo_phase += (float)frames / AUDIO_SR;
  if (demo_index >= DEMO_COUNT) {
    all_engines_off();
    demo_index = 0;
    demo_phase = 0.0f;
    if (!aget(&g_params[P_DEMO_LOOP]))
      __atomic_store_n(&demo_playing, 0, __ATOMIC_RELEASE);
  }
}

/* ---- the four VIBE callbacks ---------------------------------------------- */
void vibe_on_init(float sample_rate)
{
  int i;
  AUDIO_SR = sample_rate > 1000.0f ? sample_rate : 48000.0f;
  for (i = 0; i < P_COUNT; i++) {
    ui_vals[i] = PARAMS[i].def;
    aset(&g_params[i], scaled(PARAMS[i].def));
  }

  mda_piano_init(AUDIO_SR);
  mda_epiano_init(AUDIO_SR);
  mda_dx_init(AUDIO_SR);
  mda_sub_init(AUDIO_SR);
  mda_jx10_init(AUDIO_SR);
  mda_fx_init(AUDIO_SR);
  vibe_request(VIBE_REQ_AUDIO_INPUT);   /* vocoder / talkbox modulation inputs */

  vibe_params(PARAMS, P_COUNT);
  vibe_param_groups(GROUPS);
  vibe_editor_cards(CARDS, CARD_COUNT);
  vibe_editor_accent(0xE8A13A);
  vibe_editor_tab_color("PRESETS", 0xE8A13A);
  vibe_editor_tab_color("PERFORMANCE", 0x7ED6A5);
  vibe_editor_tab_color("VOICE", 0xE8A13A);
  vibe_editor_tab_color("ENVELOPE", 0xF07E6A);
  vibe_editor_tab_color("MODULATION", 0x9C8CF0);
  vibe_editor_tab_color("JX10", 0x9C8CF0);
  vibe_editor_tab_color("RACK FX", 0x65B7E8);
  vibe_editor_tab_color("VOX FX", 0xE88FB7);
  for (i = 0; i < P_COUNT; i++) {
    if (PARAMS[i].steps > 1) vibe_editor_control(i, VIBE_CTL_MENU);
    else if (PARAMS[i].max <= 1.0f) vibe_editor_control(i, VIBE_CTL_KNOB);
    else vibe_editor_control(i, VIBE_CTL_SLIDER);
  }
  vibe_editor_control(P_FX_ROTARY_ON, VIBE_CTL_TOGGLE);
  vibe_editor_control(P_ARP_ON, VIBE_CTL_TOGGLE);
  vibe_editor_control(P_DEMO_LOOP, VIBE_CTL_TOGGLE);
  vibe_param_help(P_ENGINE, "GRAND/E.PIANO play the mda ROMs; SUB BASS is DX10 via subSynth; FM DX is DX10; JX10 is an eight-voice analogue synth.");
  vibe_param_help(P_PROGRAM, "Factory programs are read-only; F2/F4 select slots. E.PIANO keeps 5 mda originals and adds 19 examples; JX10 keeps 52 originals and fills the 12 gaps.");
  vibe_param_help(P_FX_ROTARY_ON, "mda Leslie-style two-rotor cabinet with separate slow and fast motors.");
  vibe_param_help(P_FX_ROTARY_DRIVE, "Softens the horn through the rotor; 0 leaves it clean, 1 adds a tanh bite.");
  vibe_param_help(P_FX_PHASER_RATE, "LFO speed of the four-stage phaser, in Hz. The minimum is nearly static.");
  vibe_param_help(P_FX_CHORUS_RATE, "LFO speed of the two-voice chorus, in Hz. Lower is slower and wider.");
  vibe_param_help(P_FX_VOC_MIX, "mda Vocoder on the VOX FX tab: analyses IN 1/IN 2 and filters the instrument. Silent inputs fall back.");
  vibe_param_help(P_FX_VOC_IN, "Which rear input carries the speech / modulation signal for the vocoder.");
  vibe_param_help(P_FX_TALK_MIX, "mda Talkbox on the VOX FX tab: LPC formants from IN 1/IN 2 on the instrument. Silent inputs fall back.");
  vibe_param_help(P_FX_TALK_WET, "Talkbox LPC output level. Leave at 0 with mix 0 for a completely untouched instrument.");

  apply_program_real(0);
  load_state();

  vibe_notes(VIBE_NOTES);
  vibe_keys_octave(1);   /* leftmost VIBE key is C3 / MIDI 48, the SDK default */
  vf_mode(VF_ALWAYS);
  vf_clicks(1);
  vf_set_focus(P_ENGINE);

  qw = qr = 0;
  arp_cursor = 0;
  arp_current = -1;
  arp_phase = 0.0f;
  demo_index = 0;
  demo_phase = 0.0f;
  __atomic_store_n(&demo_cmd, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&demo_playing, 0, __ATOMIC_RELEASE);
  __atomic_store_n(&meter_x1000, 0, __ATOMIC_RELEASE);
  ui_page = UI_SOUND;
  help = 0;
  status_pending = 1;
}

static void handle_button(int id)
{
  if (id >= VB_K1 && id <= VB_K6) {
    ui_page = id - VB_K1;
    help = 0;
    return;
  }
  switch (id) {
    case VB_F1: ui_page = (ui_page + 1) % UI_N; help = 0; break;
    case VB_F2: set_param(P_PROGRAM, ui_vals[P_PROGRAM] - 1.0f); break;
    case VB_F3: case VB_PLAY: toggle_demo(); break;
    case VB_F4: set_param(P_PROGRAM, ui_vals[P_PROGRAM] + 1.0f); break;
    case VB_F5: case VB_HOME: help = !help; break;
    case VB_F6: store_state(); break;
    case VB_RETURN: if (help) help = 0; else ui_page = UI_SOUND; break;
    case VB_REC: stop_demo(); post_all_off(); break;
    case VB_STOP: stop_demo(); post_all_off(); break;
    default: break;
  }
}

static void select_pad(int pad)
{
  int slot = pad & 15;
  int eng = (int)(q1000(aget(&g_params[P_ENGINE])) + 0.5f);
  if (slot >= program_count(eng)) slot = program_count(eng) - 1;
  set_param(P_PROGRAM, (float)slot);
}

static void handle_editor(const uint8_t *bytes, int n)
{
  int eng;
  if (!bytes || n < 1) return;
  switch (bytes[0]) {
    case 0x20: status_pending = 1; break;
    case 0x21: store_state(); break;
    case 0x22: stop_demo(); post_all_off(); break;
    case 0x23: toggle_demo(); break;
    case 0x24: post_all_off(); break;
    case 0x30:
      if (n >= 2) set_param(P_ENGINE, (float)bytes[1]);
      break;
    case 0x40:
      if (n >= 2) set_param(P_PROGRAM, (float)bytes[1]);
      break;
    case 0x50:
      if (n >= 3) {
        eng = (int)(q1000(aget(&g_params[P_ENGINE])) + 0.5f);
        post_note(bytes[2] ? 1 : 2, bytes[1], bytes[2], eng);
      }
      break;
    default: break;
  }
}

void vibe_on_event(const vibe_event *e)
{
  int id = -1, r;
  if (!e) return;
  r = vf_event(e, &id);                 /* FOCUS always gets the first look */
  if (r == VF_CHANGED && id >= 0 && id < P_COUNT) { set_param(id, ui_vals[id]); return; }
  if (r == VF_PRESS) {
    if (id >= VB_F1 && id <= VB_K6) handle_button(id);
    else if (id == 900) toggle_demo();
    else if (id == 901) { stop_demo(); post_all_off(); }
    else if (id == 902) store_state();
    else if (id == 903) set_param(P_PROGRAM, ui_vals[P_PROGRAM] - 1.0f);
    else if (id == 904) set_param(P_PROGRAM, ui_vals[P_PROGRAM] + 1.0f);
    return;
  }
  if (r == VF_MOVED) return;

  if (e->type == VIBE_EV_NOTE) {
    int eng = (int)(q1000(aget(&g_params[P_ENGINE])) + 0.5f);
    post_note(e->down ? 1 : 2, (int)e->id, (int)(e->value * 127.0f + 0.5f), eng);
    return;
  }
  if (e->type == VIBE_EV_PAD) {
    int pad = (int)e->id & 15;
    int eng = (int)(q1000(aget(&g_params[P_ENGINE])) + 0.5f);
    if (e->down) select_pad(pad);
    post_note(e->down ? 1 : 2, 48 + pad, e->down ? 104 : 0, eng);
    return;
  }
  if (e->type == VIBE_EV_MIDI) {
    int st = e->midi[0] & 0xF0;
    if (st == 0xB0) {
      mda_epiano_set_cc(e->midi[1], e->midi[2]);
      mda_dx_set_cc(e->midi[1], e->midi[2]);
      mda_jx10_set_cc(e->midi[1], e->midi[2]);
    } else if (st == 0xD0) {
      mda_jx10_aftertouch((int)e->midi[1]);
    } else if (st == 0xE0) {
      int bend = (int)e->midi[1] + ((int)e->midi[2] << 7);
      mda_dx_pitch_bend(bend);
      mda_jx10_pitch_bend(bend);
    }
    return;
  }
  if (e->type == VIBE_EV_PARAM) { set_param((int)e->id, e->value); return; }
  if (e->type == VIBE_EV_EDITOR_DATA) { handle_editor(vibe_editor_data(), (int)e->value); return; }
  if (e->type == VIBE_EV_SAVE) { store_state(); return; }
  if (e->type == VIBE_EV_BUTTON) { if (e->down) handle_button((int)e->id); return; }
  if (e->type == VIBE_EV_ENCODER) {
    float d = e->value;
    if (d == 0.0f) return;
    if (e->id == VE_A) { ui_page = (ui_page + (d > 0 ? 1 : UI_N - 1)) % UI_N; help = 0; return; }
    if (e->id == VE_B) { set_param(P_PROGRAM, ui_vals[P_PROGRAM] + (d > 0 ? 1.0f : -1.0f)); return; }
    if (e->id >= VE_1 && e->id <= VE_4) { nudge(page_param(ui_page, e->id - VE_1), d); return; }
  }
}

void vibe_on_audio(const float *in, float *out_l, float *out_r, int frames)
{
  int n = frames, i, eng, oct, transpose;
  float master, peak = 0.0f;
  const float *in2;

  if (n <= 0) return;
  if (n > VIBE_MAX_BLOCK) n = VIBE_MAX_BLOCK;

  fill_controls();
  eng = (int)(q1000(aget(&g_params[P_ENGINE])) + 0.5f);
  oct = (int)(q1000(aget(&g_params[P_OCTAVE])) + (q1000(aget(&g_params[P_OCTAVE])) >= 0 ? 0.5f : -0.5f));
  transpose = (int)(q1000(aget(&g_params[P_TRANSPOSE])) + (q1000(aget(&g_params[P_TRANSPOSE])) >= 0 ? 0.5f : -0.5f));
  note_shift = oct * 12 + transpose;

  drain_queue();
  run_arp(eng, n);
  run_demo(eng, n);

  if (eng == 0) mda_piano_render(out_l, out_r, n, &pc);
  else if (eng == 1) mda_epiano_render(out_l, out_r, n, &ec);
  else if (eng == 4) mda_jx10_render(out_l, out_r, n, &jc);
  else mda_dx_render(out_l, out_r, n, &dc);
  if (eng == 2) mda_sub_render(out_l, out_r, n, &sc);

  in2 = vibe_input(1);
  mda_fx_process(in, in2, out_l, out_r, n, &fc);
  __atomic_store_n(&rotor_hz100, mda_fx_rotor_hz100(), __ATOMIC_RELEASE);

  master = q1000(aget(&g_params[P_MASTER]));
  for (i = 0; i < n; i++) {
    float l = out_l[i] * master, r = out_r[i] * master;
    l = vd_tanh(l * 0.82f) * 0.92f;
    r = vd_tanh(r * 0.82f) * 0.92f;
    if (vd_absf(l) < 1.0e-7f) l = 0.0f;
    if (vd_absf(r) < 1.0e-7f) r = 0.0f;
    out_l[i] = l;
    out_r[i] = r;
    peak = vd_maxf(peak, vd_maxf(vd_absf(l), vd_absf(r)));
  }
  for (i = n; i < frames; i++) { out_l[i] = 0.0f; out_r[i] = 0.0f; }
  __atomic_store_n(&meter_x1000, (int)(peak * 1000.0f), __ATOMIC_RELEASE);
}

static void format_value(int id, char *buf)
{
  float v = ui_vals[id];
  if (PARAMS[id].steps > 1) {
    int k = (int)(v + 0.5f) - (int)PARAMS[id].min;
    if (PARAMS[id].choices && k >= 0 && k < PARAMS[id].steps) {
      int i = 0;
      const char *s = PARAMS[id].choices[k];
      while (*s && i < 15) buf[i++] = *s++;
      buf[i] = 0;
      return;
    }
    vg_itoa((int)(v + 0.5f), buf);
    return;
  }
  vg_ftoa(v, PARAMS[id].max - PARAMS[id].min <= 4.0f ? 2 : 1, buf);
}

void vibe_on_draw(uint16_t *fb)
{
  int i, eng, playing, hz, voices = 0;
  char val[4][20], line[64];
  static const uint32_t BG = 0x111319, PANEL = 0x1D222C, ACC = 0xE8A13A;
  static const uint32_t CREAM = 0xF2EEE6, MUTED = 0x8B96A5, GREEN = 0x65D69A;

  if (status_pending) {
    int n = 0;
    status[0] = 0;
    append_text(status, &n, "mda-vibe|");
    eng = (int)(q1000(aget(&g_params[P_ENGINE])) + 0.5f);
    append_text(status, &n, ENGINES[eng < 0 || eng > 4 ? 0 : eng]);
    append_text(status, &n, "|");
    append_number(status, &n, (int)(q1000(aget(&g_params[P_PROGRAM])) + 0.5f));
    append_text(status, &n, "|");
    append_text(status, &n, preset_name ? preset_name : "");
    status_len = n;
    if (vibe_editor_post((const uint8_t *)status, status_len) >= 0) status_pending = 0;
  }

  vg_begin(fb);
  if (help) {
    vg_clear(BG);
    vf_begin();
    vf_enable(0);
    vf_end(ACC);
    vg_controls("mda-vibe -- CONTROLS", HELP, HELP_PAIRS);
    return;
  }

  vf_enable(1);
  vg_clear(BG);
  vg_rect(0, 0, 480, 9, ACC);
  vg_text("mda-vibe", 10, 15, VG_BOLD, CREAM, VG_LEFT);
  vg_text(PAGE_NAMES[ui_page], 468, 14, VG_BIG, ACC, VG_RIGHT);

  eng = (int)(q1000(aget(&g_params[P_ENGINE])) + 0.5f);
  if (eng < 0 || eng > 4) eng = 0;
  if (eng == 0) voices = mda_piano_voices();
  else if (eng == 1) voices = mda_epiano_voices();
  else if (eng == 4) voices = mda_jx10_voices();
  else voices = mda_dx_voices();
  playing = __atomic_load_n(&demo_playing, __ATOMIC_ACQUIRE);
  hz = aget(&rotor_hz100);

  line[0] = 0;
  {
    int n = 0;
    append_text(line, &n, ENGINES[eng]);
    append_text(line, &n, "  /  ");
    append_text(line, &n, preset_name ? preset_name : "");
  }
  vg_text(line, 10, 38, VG_SMALL, MUTED, VG_LEFT);
  vg_itoa(voices, val[0]);
  vg_text(val[0], 330, 38, VG_SMALL, MUTED, VG_LEFT);
  vg_text("VOICES", 365, 38, VG_SMALL, MUTED, VG_LEFT);
  if (playing) vg_text("DEMO", 420, 38, VG_SMALL, GREEN, VG_LEFT);

  vf_begin();
  for (i = 0; i < 4; i++) {
    int id = page_param(ui_page, i);
    int y = 56 + i * 47;
    float step = PARAMS[id].steps > 1 ? 1.0f
                                     : (PARAMS[id].max - PARAMS[id].min) / 100.0f;
    if (PARAMS[id].max - PARAMS[id].min <= 4.0f) step = 0.05f;
    vg_round(8, y, 464, 42, 5, PANEL);
    vg_text(PARAMS[id].name, 18, y + 3, VG_SMALL, MUTED, VG_LEFT);
    format_value(id, val[i]);
    vg_text(val[i], 460, y + 2, VG_BIG, CREAM, VG_RIGHT);
    vf_value(id, 8, y, 464, 42, &ui_vals[id], PARAMS[id].min, PARAMS[id].max, step);
  }

  vg_round(8, 244, 464, 26, 4, PANEL);
  {
    int level = aget(&meter_x1000);
    int w = level * 460 / 1000;
    if (w < 0) w = 0;
    if (w > 460) w = 460;
    vg_rect(10, 255, w, 4, GREEN);
  }
  if (hz) {
    vg_itoa(hz, val[0]);
    vg_text(val[0], 300, 246, VG_SMALL, ACC, VG_LEFT);
    vg_text("RPMx100", 340, 246, VG_SMALL, MUTED, VG_LEFT);
  }

  /* Custom FOCUS buttons: demo, panic, save, prev, next. */
  vg_round(8, 274, 82, 18, 3, PANEL);
  vg_text(playing ? "STOP DEMO" : "DEMO", 12, 275, VG_SMALL, CREAM, VG_LEFT);
  vf_button(900, 8, 274, 82, 18);
  vg_round(96, 274, 82, 18, 3, PANEL);
  vg_text("PANIC", 100, 275, VG_SMALL, CREAM, VG_LEFT);
  vf_button(901, 96, 274, 82, 18);
  vg_round(184, 274, 82, 18, 3, PANEL);
  vg_text("SAVE", 188, 275, VG_SMALL, CREAM, VG_LEFT);
  vf_button(902, 184, 274, 82, 18);
  vg_round(272, 274, 82, 18, 3, PANEL);
  vg_text("< PROG", 276, 275, VG_SMALL, CREAM, VG_LEFT);
  vf_button(903, 272, 274, 82, 18);
  vg_round(360, 274, 112, 18, 3, PANEL);
  vg_text("PROG >", 364, 275, VG_SMALL, CREAM, VG_LEFT);
  vf_button(904, 360, 274, 112, 18);

  for (i = 0; i < 6; i++) {
    vg_text(F_LABELS[i], 8 + i * 79, 297, VG_SMALL, MUTED, VG_LEFT);
    vf_key(VB_F1 + i, 8 + i * 79, 277, 76, 18);
  }
  for (i = 0; i < 6; i++) {
    int on = i == ui_page;
    vg_round(4 + i * 79, 305, 76, 12, 3, on ? ACC : PANEL);
    vg_text(PAGE_NAMES[i], 8 + i * 79, 304, VG_SMALL, on ? BG : MUTED, VG_LEFT);
    vf_key(VB_K1 + i, 4 + i * 79, 304, 76, 14);
    vibe_led_button(VB_K1 + i, ACC, on ? 0.8f : 0.08f);
  }
  vf_end(ACC);

  for (i = 0; i < 16; i++) {
    int slot = i;
    int count = program_count(eng);
    int selected = (int)(q1000(aget(&g_params[P_PROGRAM])) + 0.5f);
    if (slot >= count) slot = count - 1;
    vibe_led_pad(i, ACC, slot == selected ? 0.75f : 0.06f);
  }
  for (i = 0; i < 6; i++) vibe_label(VB_F1 + i, F_LABELS[i]);
  for (i = 0; i < 6; i++) vibe_label(VB_K1 + i, PAGE_NAMES[i]);
  vibe_link_page(PAGE_NAMES[ui_page]);
  for (i = 0; i < 4; i++) {
    int id = page_param(ui_page, i);
    format_value(id, val[i]);
    vibe_link_encoder(VE_1 + i, PARAMS[id].name, val[i]);
  }
}
