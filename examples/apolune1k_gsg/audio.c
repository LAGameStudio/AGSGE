/*
 * audio.c - everything synthesised, as in the original: no sample files.
 *
 * Effects are short voices with a pitch slide. Music is one eight-second loop
 * at 120 bpm built from nine stems - pad, bass pulse, kick, snare, hats, two
 * arpeggios and two lead lines - and every echelon brings more of them in with
 * a crossfade. Each locale has its own root and its own four-bar lead phrase.
 */
#include "apo.h"

#define RATE GSG_AUDIO_RATE
#define STEP_SAMPLES (RATE / 8)     /* sixteenth notes at 120 bpm */
#define LOOP_STEPS 64               /* four bars: eight seconds */

enum { WV_SQUARE, WV_SAW, WV_TRI, WV_NOISE, WV_SINE };

static void voice(apo_state *s, float freq, float slide, int frames, int wave, float vol)
{
    int best = 0;
    for (int i = 0; i < MAX_VOICES; i++) {
        if (s->voices[i].age >= s->voices[i].len) { best = i; break; }
        if (s->voices[i].age > s->voices[best].age) best = i;
    }
    apo_voice *v = &s->voices[best];
    v->freq = freq; v->slide = slide; v->len = frames; v->age = 0; v->wave = wave; v->vol = vol; v->phase = 0;
}

void sfx(apo_state *s, int id, float pitch)
{
    const int ms = RATE / 1000;
    switch (id) {
    case SFX_SHOT: voice(s, 880 * pitch, -0.9997f, 60 * ms, WV_SQUARE, 0.10f); break;
    case SFX_SHOT_ALT: voice(s, 1320 * pitch, -0.9995f, 80 * ms, WV_SAW, 0.09f); break;
    case SFX_SHOT_HEAVY: voice(s, 220 * pitch, -0.9998f, 180 * ms, WV_SAW, 0.16f); voice(s, 0, 0, 120 * ms, WV_NOISE, 0.06f); break;
    case SFX_HIT: voice(s, 520 * pitch, -0.9994f, 40 * ms, WV_SQUARE, 0.05f); break;
    case SFX_EXPLODE: voice(s, 0, 0, 220 * ms, WV_NOISE, 0.16f * pitch); voice(s, 140 * pitch, -0.9998f, 200 * ms, WV_TRI, 0.12f); break;
    case SFX_EXPLODE_BIG: voice(s, 0, 0, 520 * ms, WV_NOISE, 0.26f); voice(s, 80 * pitch, -0.99992f, 500 * ms, WV_TRI, 0.2f); break;
    case SFX_PICKUP: voice(s, 990 * pitch, 1.0004f, 90 * ms, WV_TRI, 0.12f); break;
    case SFX_COIN: voice(s, 1320, 1.f, 50 * ms, WV_SQUARE, 0.08f); voice(s, 1760, 1.f, 140 * ms, WV_SQUARE, 0.06f); break;
    case SFX_SHIELD: voice(s, 300 * pitch, 1.0003f, 160 * ms, WV_SINE, 0.10f); break;
    case SFX_ECHELON:
        voice(s, 523, 1.f, 220 * ms, WV_SQUARE, 0.10f);
        voice(s, 659, 1.f, 320 * ms, WV_SQUARE, 0.08f);
        voice(s, 784, 1.00002f, 600 * ms, WV_TRI, 0.12f);
        voice(s, 110, 1.0002f, 1400 * ms, WV_SAW, 0.08f); /* riser */
        break;
    case SFX_HURT: voice(s, 180, -0.9996f, 120 * ms, WV_SQUARE, 0.12f); break;
    case SFX_SWITCH: voice(s, 660 * pitch, 1.f, 40 * ms, WV_TRI, 0.08f); break;
    case SFX_CHARGE: voice(s, 220, 1.0005f, 900 * ms, WV_SINE, 0.07f); break;
    case SFX_BEAM: voice(s, 70 * pitch, 1.f, 300 * ms, WV_SAW, 0.12f); break;
    case SFX_JUMP: voice(s, 200, 1.0009f, 200 * ms, WV_SAW, 0.12f); voice(s, 0, 0, 160 * ms, WV_NOISE, 0.08f); break;
    case SFX_REBIRTH: voice(s, 392, 1.0002f, 700 * ms, WV_TRI, 0.14f); voice(s, 0, 0, 600 * ms, WV_NOISE, 0.2f); break;
    case SFX_DIE: voice(s, 0, 0, 1400 * ms, WV_NOISE, 0.3f); voice(s, 110, -0.99995f, 1400 * ms, WV_SAW, 0.2f); break;
    case SFX_MENU: voice(s, 740 * pitch, 1.f, 50 * ms, WV_SQUARE, 0.07f); break;
    case SFX_WAVE: voice(s, 330 * pitch, -0.9997f, 260 * ms, WV_SINE, 0.16f); break;
    default: break;
    }
}

static float osc(int wave, uint32_t phase, uint32_t noise)
{
    float t = (float)phase / 4294967296.f;
    switch (wave) {
    case WV_SQUARE: return t < 0.5f ? 0.8f : -0.8f;
    case WV_SAW: return 2.f * t - 1.f;
    case WV_TRI: return t < 0.5f ? 4.f * t - 1.f : 3.f - 4.f * t;
    case WV_SINE: return sinf(t * TAU_F);
    default: return (float)(int32_t)noise / 2147483648.f;
    }
}

static float note_hz(int semis) { return 55.f * powf(2.f, (float)semis / 12.f); }

/* Minor key, i - VI - III - VII; each locale shifts the root. */
static const int PROG[4] = {0, 8, 3, 10};
static const int SCALE[7] = {0, 2, 3, 5, 7, 8, 10};

static float stem_sample(apo_state *s, int stem, uint32_t pos, int root)
{
    int step = (int)((pos / STEP_SAMPLES) % LOOP_STEPS);
    int bar = step / 16, beat_step = step % 16;
    float in_step = (float)(pos % STEP_SAMPLES) / STEP_SAMPLES;
    float t_sec = (float)pos / RATE;
    int chord = root + PROG[bar];
    uint32_t biome = (uint32_t)s->biome;
    switch (stem) {
    case 0: { /* pad: soft triad */
        float v = 0;
        static const int tri[3] = {0, 3, 7};
        for (int k = 0; k < 3; k++) v += sinf(t_sec * TAU_F * note_hz(chord + 24 + tri[k])) * 0.5f + 0.25f * sinf(t_sec * TAU_F * note_hz(chord + 36 + tri[k]) * 1.003f);
        return v * 0.07f;
    }
    case 1: { /* bass pulse on eighths */
        if (beat_step % 2) return 0;
        float env = expf(-in_step * 3.f);
        float ph = fmodf(t_sec * note_hz(chord + 12), 1.f);
        return (ph < 0.5f ? 1.f : -1.f) * env * 0.12f;
    }
    case 2: { /* kick on the beat */
        if (beat_step % 4) return 0;
        float tt = in_step * STEP_SAMPLES / (float)RATE;
        return sinf(TAU_F * (55.f * tt + 90.f * (1.f - expf(-tt * 30.f)) / 30.f)) * expf(-tt * 18.f) * 0.32f;
    }
    case 3: { /* snare on two and four */
        if (beat_step != 4 && beat_step != 12) return 0;
        float n = (float)(int32_t)hash32(pos * 2654435761u) / 2147483648.f;
        return n * expf(-in_step * 5.f) * 0.12f;
    }
    case 4: { /* hats on every sixteenth, accents on off-beats */
        float n = (float)(int32_t)hash32(pos * 40503u + 7) / 2147483648.f;
        float acc = (beat_step % 4 == 2) ? 1.f : 0.45f;
        return n * expf(-in_step * 14.f) * 0.05f * acc;
    }
    case 5: case 6: { /* arpeggios */
        static const int arp[4] = {0, 3, 7, 12};
        int idx = stem == 5 ? beat_step % 4 : 3 - (beat_step % 4);
        int oct = stem == 5 ? 36 : 48;
        if (stem == 6 && (beat_step % 2)) return 0;
        float ph = fmodf(t_sec * note_hz(chord + oct + arp[idx]), 1.f);
        float tri = ph < 0.5f ? 4.f * ph - 1.f : 3.f - 4.f * ph;
        return tri * expf(-in_step * 4.f) * (stem == 5 ? 0.06f : 0.045f);
    }
    default: { /* lead lines: a four-bar phrase that belongs to the locale */
        int slot = step / 2;
        uint32_t h = hash32(biome * 7919u + (uint32_t)slot * 31u + (uint32_t)(stem - 7) * 104729u);
        if ((h & 3) == 0) return 0;
        int deg = (int)((h >> 4) % 7);
        int note = root + SCALE[deg] + 48 + (stem == 8 ? 12 : 0);
        if (s->p.echelon > 12) note += 12 * (bar >= 2);
        float hold = ((step % 2) + in_step) / 2.f;
        float env = (1.f - expf(-hold * 40.f)) * expf(-hold * 1.6f);
        float f = note_hz(note) * (1.f + 0.004f * sinf(t_sec * 30.f));
        float ph = fmodf(t_sec * f, 1.f);
        float sq = (ph < 0.5f ? 1.f : -1.f) * 0.5f + (2.f * ph - 1.f) * 0.5f;
        return sq * env * (stem == 7 ? 0.05f : 0.035f);
    }
    }
}

void audio_tick(apo_state *s, const gsg_host *host)
{
    int16_t buf[GSG_AUDIO_FRAMES_PER_TICK * 2];
    /* Which stems should be playing. */
    int stems;
    if (s->mode == MODE_PLAY || s->mode == MODE_PAUSE) stems = 2 + (s->p.echelon * 7 + 19) / 20;
    else stems = s->mode == MODE_TITLE ? 6 : 3;
    if (stems > 9) stems = 9;
    static const int order[9] = {0, 1, 2, 4, 5, 3, 7, 6, 8};
    for (int k = 0; k < 9; k++) s->music_target[order[k]] = k < stems ? 1.f : 0.f;
    float duck = (s->warp_t > 0) ? 0.2f : (s->mode == MODE_PAUSE ? 0.35f : 1.f);
    int root = (int)(hash32((uint32_t)s->biome * 13u) % 7u) - 2;
    for (int i = 0; i < GSG_AUDIO_FRAMES_PER_TICK; i++) {
        float mix = 0;
        if ((i & 63) == 0)
            for (int k = 0; k < 9; k++) s->music_level[k] += (s->music_target[k] * duck - s->music_level[k]) * 0.004f;
        for (int k = 0; k < 9; k++)
            if (s->music_level[k] > 0.001f) mix += stem_sample(s, k, s->music_pos, root) * s->music_level[k];
        mix *= 0.8f;
        for (int v = 0; v < MAX_VOICES; v++) {
            apo_voice *vc = &s->voices[v];
            if (vc->age >= vc->len) continue;
            float env = 1.f - (float)vc->age / vc->len;
            env *= env;
            uint32_t noise = hash32((uint32_t)vc->age * 2654435761u + (uint32_t)v);
            if (vc->wave == WV_NOISE && (vc->age & 1)) noise = hash32(vc->phase++);
            mix += osc(vc->wave, vc->phase, noise) * vc->vol * env;
            float f = vc->freq;
            if (vc->slide > 0) vc->freq *= vc->slide;
            else if (vc->slide < 0) vc->freq *= -vc->slide;
            if (vc->wave != WV_NOISE) vc->phase += (uint32_t)(f * 4294967296.0 / RATE);
            vc->age++;
        }
        float x = mix * 0.9f;
        x = x / (1.f + fabsf(x));  /* soft clip */
        int16_t smp = (int16_t)(x * 30000.f);
        buf[i * 2] = smp;
        buf[i * 2 + 1] = smp;
        s->music_pos++;
    }
    host->audio_push(buf, GSG_AUDIO_FRAMES_PER_TICK);
}
