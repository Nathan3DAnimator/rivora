// (2026-11-26, lote 3) Voice chat (voice.h): the microphone, the IMA ADPCM codec, the talkers' jitter buffers played
// through the mixer (audio_wave_generated), push-to-talk and the voice gate, and the loopback test.
#ifdef _WIN32
#define COBJMACROS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#else // (Android: no microphone here yet; the buffers' counters as plain integers)
typedef long LONG;
#define MemoryBarrier() __sync_synchronize()
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "voice.h"

#include "audio.h"
#include "platform.h"

// --- IMA ADPCM ---
static const int16_t g_step[89] = { 7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
                                    130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060,
                                    1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484,
                                    7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767 };
static const int8_t g_index[16] = { -1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8 };

static uint8_t ima_nibble(int* pred, int* index, int s) {
    int step = g_step[*index], diff = s - *pred, code = 0;
    if (diff < 0) code = 8, diff = -diff;
    int dq = step >> 3;
    if (diff >= step) code |= 4, diff -= step, dq += step;
    step >>= 1;
    if (diff >= step) code |= 2, diff -= step, dq += step;
    step >>= 1;
    if (diff >= step) code |= 1, dq += step;
    *pred += (code & 8) ? -dq : dq;
    if (*pred > 32767) *pred = 32767;
    if (*pred < -32768) *pred = -32768;
    *index += g_index[code];
    if (*index < 0) *index = 0;
    if (*index > 88) *index = 88;
    return (uint8_t)code;
}
static int ima_sample(int* pred, int* index, uint8_t code) {
    int step = g_step[*index], dq = step >> 3;
    if (code & 4) dq += step;
    if (code & 2) dq += step >> 1;
    if (code & 1) dq += step >> 2;
    *pred += (code & 8) ? -dq : dq;
    if (*pred > 32767) *pred = 32767;
    if (*pred < -32768) *pred = -32768;
    *index += g_index[code];
    if (*index < 0) *index = 0;
    if (*index > 88) *index = 88;
    return *pred;
}
// A frame: the first sample (16 bits), the step index, then the rest two to a byte. Each frame stands alone (a lost one
// doesn't break the next)
static int start_index(const int16_t* pcm, uint32_t n) { // (a step that fits the frame's first differences)
    int d = 0;
    for (uint32_t i = 1; i < n && i < 9; i++) d += abs(pcm[i] - pcm[i - 1]);
    d /= 8;
    int idx = 0;
    while (idx < 88 && g_step[idx] < d) idx++;
    return idx;
}
uint32_t voice_encode(const int16_t* pcm, uint32_t n, uint8_t* out) {
    if (!n) return 0;
    int pred = pcm[0], index = start_index(pcm, n);
    out[0] = (uint8_t)(pred & 0xFF), out[1] = (uint8_t)((pred >> 8) & 0xFF), out[2] = (uint8_t)index;
    uint32_t o = 3;
    for (uint32_t i = 1; i < n; i += 2) {
        uint8_t a = ima_nibble(&pred, &index, pcm[i]);
        uint8_t b = i + 1 < n ? ima_nibble(&pred, &index, pcm[i + 1]) : 0;
        out[o++] = (uint8_t)(a | (b << 4));
    }
    return o;
}
uint32_t voice_decode(const uint8_t* in, uint32_t len, int16_t* out, uint32_t cap) {
    if (len < 3 || !cap) return 0;
    int pred = (int16_t)(in[0] | (in[1] << 8)), index = in[2] > 88 ? 88 : in[2];
    uint32_t n = 0;
    out[n++] = (int16_t)pred;
    for (uint32_t i = 3; i < len && n < cap; i++) {
        out[n++] = (int16_t)ima_sample(&pred, &index, in[i] & 15);
        if (n < cap) out[n++] = (int16_t)ima_sample(&pred, &index, in[i] >> 4);
    }
    return n;
}

// --- The state ---
#define RING 16384u // samples a talker (1 s at 16 kHz)
#define PREBUFFER 960u // (60 ms before a talker is heard again after silence)
typedef struct Talker {
    int16_t ring[RING];
    volatile LONG w, r;     // (the network writes, the mixer reads)
    volatile LONG buffering;
    double ph;              // (the mixer's resampling phase)
    uint16_t next_seq;
    bool any, muted;
    uint32_t entity, sound;
    float cut, cut_set; // (lote 6 terror) how much quieter (0: full, the default after a memset; 1 silent: the co-op's proximity), the one last given
    AudioHandle h;
    double last_t;
    float level;
} Talker;

static struct {
    Talker t[VOICE_MAX_TALKERS];
    bool enabled, ptt, held;
    float gate_open_s;          // (the open mic's hangover)
    int16_t acc[VOICE_FRAME * 8];
    uint32_t nacc;
    int16_t feed[VOICE_RATE * 4];
    uint32_t nfeed;
    VoiceStats st;
    double bytes_out_t, bytes_in_t;
    uint32_t bytes_out, bytes_in;
    bool transmitting;
    // WASAPI capture
#ifdef _WIN32
    IMMDeviceEnumerator* en;
    IMMDevice* dev;
    IAudioClient* client;
    IAudioCaptureClient* cap;
#else
    void* cap;
#endif
    uint32_t dev_rate, dev_ch, dev_float;
    double rs_ph;
} V; // (off until the game turns it on: no microphone opened by itself)

#ifdef _WIN32
static const GUID s_clsid_enum = { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
static const GUID s_iid_enum = { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
static const GUID s_iid_client = { 0x1CB9AD4C, 0xDBFA, 0x4C32, { 0xB1, 0x78, 0xC2, 0xF5, 0x68, 0xA7, 0x03, 0xB2 } };
static const GUID s_iid_capture = { 0xC8ADBD64, 0xE71E, 0x48A0, { 0xA4, 0xDE, 0x18, 0x5C, 0x39, 0x5C, 0xD3, 0x17 } };
static const GUID s_float_sub = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 } };
#endif

const VoiceStats* voice_stats(void) { return &V.st; }
void voice_set_enabled(bool on) { V.enabled = on; }
bool voice_enabled(void) { return V.enabled; }
void voice_set_push_to_talk(bool ptt) { V.ptt = ptt; }
void voice_set_talking(bool held) { V.held = held; }
bool voice_transmitting(void) { return V.transmitting; }

// --- The microphone ---
#ifndef _WIN32
bool voice_capture_start(void) { return false; }
void voice_capture_stop(void) {}
#else
bool voice_capture_start(void) {
    if (V.cap) return true;
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    if (!V.en && FAILED(CoCreateInstance(&s_clsid_enum, NULL, CLSCTX_ALL, &s_iid_enum, (void**)&V.en))) return false;
    if (FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(V.en, eCapture, eCommunications, &V.dev))) return false;
    if (FAILED(IMMDevice_Activate(V.dev, &s_iid_client, CLSCTX_ALL, NULL, (void**)&V.client))) return voice_capture_stop(), false;
    WAVEFORMATEX* mf = NULL;
    if (FAILED(IAudioClient_GetMixFormat(V.client, &mf)) || !mf) return voice_capture_stop(), false;
    V.dev_rate = mf->nSamplesPerSec, V.dev_ch = mf->nChannels;
    V.dev_float = mf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                  (mf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && !memcmp(&((WAVEFORMATEXTENSIBLE*)mf)->SubFormat, &s_float_sub, sizeof(GUID)));
    bool ok = mf->wBitsPerSample == (V.dev_float ? 32 : 16) &&
              SUCCEEDED(IAudioClient_Initialize(V.client, AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, mf, NULL)); // (200 ms buffered)
    CoTaskMemFree(mf);
    if (!ok || FAILED(IAudioClient_GetService(V.client, &s_iid_capture, (void**)&V.cap)) || FAILED(IAudioClient_Start(V.client)))
        return voice_capture_stop(), false;
    return true;
}
void voice_capture_stop(void) {
    if (V.client) IAudioClient_Stop(V.client);
    if (V.cap) IAudioCaptureClient_Release(V.cap);
    if (V.client) IAudioClient_Release(V.client);
    if (V.dev) IMMDevice_Release(V.dev);
    V.cap = NULL, V.client = NULL, V.dev = NULL;
}
#endif
bool voice_capturing(void) { return V.cap != NULL; }

void voice_capture_feed(const int16_t* pcm, uint32_t n) {
    uint32_t room = (uint32_t)(sizeof V.feed / sizeof V.feed[0]) - V.nfeed;
    if (n > room) n = room;
    memcpy(V.feed + V.nfeed, pcm, n * 2u);
    V.nfeed += n;
}

uint32_t voice_capture_read(int16_t* out, uint32_t cap) {
    uint32_t n = 0;
    if (V.nfeed) { // (the tests' samples first)
        n = V.nfeed < cap ? V.nfeed : cap;
        memcpy(out, V.feed, n * 2u);
        memmove(V.feed, V.feed + n, (V.nfeed - n) * 2u);
        V.nfeed -= n;
        return n;
    }
    if (!V.cap) return 0;
#ifdef _WIN32
    UINT32 packet = 0;
    while (n < cap && SUCCEEDED(IAudioCaptureClient_GetNextPacketSize(V.cap, &packet)) && packet) {
        BYTE* data;
        UINT32 frames;
        DWORD flags;
        if (FAILED(IAudioCaptureClient_GetBuffer(V.cap, &data, &frames, &flags, NULL, NULL))) break;
        double step = (double)V.dev_rate / VOICE_RATE; // (the device's frames per one of ours: a box average over them)
        for (UINT32 f = 0; f < frames; f++) {
            float s = 0.0f;
            for (uint32_t c = 0; c < V.dev_ch; c++)
                s += V.dev_float ? ((const float*)data)[f * V.dev_ch + c] : ((const int16_t*)data)[f * V.dev_ch + c] / 32768.0f;
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) s = 0.0f;
            V.rs_ph += 1.0;
            if (V.rs_ph >= step && n < cap) {
                V.rs_ph -= step;
                float v = s / (float)V.dev_ch * 32767.0f;
                out[n++] = (int16_t)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
            }
        }
        IAudioCaptureClient_ReleaseBuffer(V.cap, frames);
    }
#endif
    return n;
}

// --- Sending ---
uint32_t voice_take_frames(uint8_t (*out)[VOICE_FRAME_BYTES], uint32_t cap) {
    uint32_t nf = 0;
    V.transmitting = false;
    for (;;) { // (all the input there is: a batch of the accumulator at a time)
    uint32_t got = voice_capture_read(V.acc + V.nacc, (uint32_t)(sizeof V.acc / 2) - V.nacc);
    V.nacc += got;
    if (V.nacc < VOICE_FRAME || nf >= cap) break;
    while (V.nacc >= VOICE_FRAME && nf < cap) {
        double e = 0.0;
        for (uint32_t i = 0; i < VOICE_FRAME; i++) e += (double)V.acc[i] * V.acc[i];
        float rms = (float)sqrt(e / VOICE_FRAME) / 32768.0f;
        bool send;
        if (V.ptt) send = V.held;
        else { // the open mic's gate: above -45 dBFS, kept open 300 ms after
            if (rms > 0.0056f) V.gate_open_s = 0.3f;
            else V.gate_open_s -= (float)VOICE_FRAME / VOICE_RATE;
            send = V.gate_open_s > 0.0f;
        }
        if (send && V.enabled) {
            voice_encode(V.acc, VOICE_FRAME, out[nf++]);
            V.transmitting = true;
            V.st.frames_sent++;
            V.bytes_out += VOICE_FRAME_BYTES;
        }
        memmove(V.acc, V.acc + VOICE_FRAME, (V.nacc - VOICE_FRAME) * 2u);
        V.nacc -= VOICE_FRAME;
    }
    }
    return nf;
}
void voice_write_msg(NetWriter* w, uint8_t talker, uint16_t seq, const uint8_t* frame) {
    nw_u8(w, talker), nw_u16(w, seq), nw_bytes(w, frame, VOICE_FRAME_BYTES);
}
bool voice_read_msg(NetReader* r, uint8_t* talker, uint16_t* seq, uint8_t* frame) {
    *talker = nr_u8(r), *seq = nr_u16(r);
    nr_bytes(r, frame, VOICE_FRAME_BYTES);
    return !r->overflow;
}

// --- Playing ---
static LONG ring_count(const Talker* t) { return t->w - t->r; }
void voice_receive(int talker, uint16_t seq, const uint8_t* frame) {
    if (talker < 0 || talker >= VOICE_MAX_TALKERS) return;
    Talker* t = &V.t[talker];
    V.bytes_in += VOICE_FRAME_BYTES;
    if (t->any) {
        int16_t gap = (int16_t)(seq - t->next_seq);
        if (gap < 0) { V.st.frames_late++; return; }
        V.st.frames_lost += (uint32_t)gap;
    }
    t->any = true, t->next_seq = (uint16_t)(seq + 1u);
    V.st.frames_received++;
    t->last_t = re_time_seconds();
    if (t->muted) return;
    int16_t pcm[VOICE_FRAME];
    uint32_t n = voice_decode(frame, VOICE_FRAME_BYTES, pcm, VOICE_FRAME);
    double e = 0.0;
    for (uint32_t i = 0; i < n; i++) e += (double)pcm[i] * pcm[i];
    t->level = (float)sqrt(e / (n ? n : 1)) / 32768.0f;
    if (ring_count(t) + (LONG)n > (LONG)RING) return; // (full: the mixer fell behind, this frame dropped)
    for (uint32_t i = 0; i < n; i++) t->ring[(uint32_t)(t->w + (LONG)i) % RING] = pcm[i];
    MemoryBarrier();
    t->w += (LONG)n;
}
void voice_pull(int talker, float* out, uint32_t frames, float rate) {
    Talker* t = &V.t[talker];
    double step = VOICE_RATE / (double)(rate > 0.0f ? rate : 48000.0f);
    for (uint32_t i = 0; i < frames; i++) {
        LONG have = ring_count(t);
        if (t->buffering) {
            if (have < (LONG)PREBUFFER) { out[i] = 0.0f; continue; }
            t->buffering = 0;
        }
        if (have < 2) { // (ran dry: silence until it fills again)
            t->buffering = 1, V.st.underruns++;
            out[i] = 0.0f;
            continue;
        }
        float a = t->ring[(uint32_t)t->r % RING] / 32768.0f, b = t->ring[(uint32_t)(t->r + 1) % RING] / 32768.0f;
        out[i] = a + (b - a) * (float)t->ph;
        t->ph += step;
        while (t->ph >= 1.0) t->ph -= 1.0, t->r++;
    }
}
static void talker_gen(void* user, float* out, uint32_t frames, float rate) { voice_pull((int)(intptr_t)user, out, frames, rate); }

void voice_set_talker_volume(int talker, float volume) {
    if (talker >= 0 && talker < VOICE_MAX_TALKERS) V.t[talker].cut = 1.0f - (volume < 0.0f ? 0.0f : volume > 1.0f ? 1.0f : volume);
}
float voice_talker_volume(int talker) { return talker >= 0 && talker < VOICE_MAX_TALKERS ? 1.0f - V.t[talker].cut : 0.0f; }
void voice_set_talker_entity(int talker, uint32_t entity) {
    if (talker >= 0 && talker < VOICE_MAX_TALKERS) V.t[talker].entity = entity;
}
void voice_set_muted(int talker, bool muted) {
    if (talker >= 0 && talker < VOICE_MAX_TALKERS) V.t[talker].muted = muted;
}
bool voice_muted(int talker) { return talker >= 0 && talker < VOICE_MAX_TALKERS && V.t[talker].muted; }
float voice_talker_level(int talker) { return talker >= 0 && talker < VOICE_MAX_TALKERS ? V.t[talker].level : 0.0f; }

void voice_update(float dt) {
    double now = re_time_seconds();
    if (now - V.bytes_out_t >= 1.0) { // the rates over the last second
        V.st.kbps_out = (float)(V.bytes_out * 8.0 / 1000.0 / (now - V.bytes_out_t)), V.st.kbps_in = (float)(V.bytes_in * 8.0 / 1000.0 / (now - V.bytes_out_t));
        V.bytes_out = V.bytes_in = 0, V.bytes_out_t = now;
    }
    (void)dt;
    for (int i = 0; i < VOICE_MAX_TALKERS; i++) { // a talker heard: its voice in the mixer (at its pawn), gone after 2 s of silence
        Talker* t = &V.t[i];
        bool live = t->any && !t->muted && now - t->last_t < 2.0;
        if (live && !t->h) {
            char nm[32];
            snprintf(nm, sizeof nm, "VoiceTalker%d", i);
            if (!t->sound) t->sound = audio_wave_generated(nm, talker_gen, (void*)(intptr_t)i);
            AudioPlay p;
            memset(&p, 0, sizeof p);
            p.sound = t->sound, p.volume = 1.0f - t->cut, p.pitch = 1.0f, p.spatial = t->entity != 0, p.follow = t->entity, p.bone = -1, p.ui = true;
            t->buffering = 1;
            t->h = t->sound ? audio_play(&p) : 0;
        } else if (!live && t->h) {
            audio_stop(t->h, 0.1f);
            t->h = 0;
        }
        if (t->h && t->cut != t->cut_set) audio_set_volume(t->h, 1.0f - t->cut), t->cut_set = t->cut; // (the proximity)
    }
}
void voice_reset(void) {
    for (int i = 0; i < VOICE_MAX_TALKERS; i++) {
        if (V.t[i].h) audio_stop(V.t[i].h, 0.0f);
        bool m = V.t[i].muted;
        uint32_t snd = V.t[i].sound;
        memset(&V.t[i], 0, sizeof V.t[i]);
        V.t[i].muted = m, V.t[i].sound = snd;
    }
}

// --- The test: a tone through the codec, the loopback with loss, the gate, push-to-talk and mute ---
static int g_vf;
static void vchk(bool ok, const char* what, double got, double want) {
    printf("[RealEngine] net_voice: %-48s %10.2f (expected %.2f) %s\n", what, got, want, ok ? "ok" : "FAIL");
    if (!ok) g_vf++;
}
static void tone(int16_t* out, uint32_t n, uint32_t at, float amp) {
    for (uint32_t i = 0; i < n; i++)
        out[i] = (int16_t)(amp * sinf(2.0f * 3.14159265f * 440.0f * (float)(at + i) / VOICE_RATE) + 0.4f * amp * sinf(2.0f * 3.14159265f * 1250.0f * (float)(at + i) / VOICE_RATE));
}

bool voice_selftest(void) {
    g_vf = 0;
    memset(&V.st, 0, sizeof V.st);
    // 1. the codec: a second of a voice-like tone, frame by frame
    static int16_t src[VOICE_RATE], dec[VOICE_RATE];
    tone(src, VOICE_RATE, 0, 9000.0f);
    double t0 = re_time_seconds(), es = 0.0, en = 0.0;
    uint8_t fr[VOICE_FRAME_BYTES];
    for (uint32_t f = 0; f + VOICE_FRAME <= VOICE_RATE; f += VOICE_FRAME) {
        uint32_t b = voice_encode(src + f, VOICE_FRAME, fr);
        uint32_t n = voice_decode(fr, b, dec + f, VOICE_FRAME);
        if (b != VOICE_FRAME_BYTES || n != VOICE_FRAME) g_vf++;
    }
    double codec_ms = (re_time_seconds() - t0) * 1000.0;
    for (uint32_t i = 0; i < VOICE_RATE; i++) es += (double)src[i] * src[i], en += ((double)src[i] - dec[i]) * ((double)src[i] - dec[i]);
    double snr = 10.0 * log10(es / (en > 1.0 ? en : 1.0));
    vchk(snr > 20.0, "codec SNR (dB, 4 bits a sample)", snr, 20);
    printf("[RealEngine] net_voice: measure: a second encoded and decoded in %.3f ms; %d bytes a 20 ms frame: %.1f kbps\n", codec_ms, VOICE_FRAME_BYTES,
           VOICE_FRAME_BYTES * 8.0 * 50.0 / 1000.0);
    // 2. push-to-talk and the open mic's gate
    voice_set_enabled(true), voice_set_push_to_talk(true), voice_set_talking(false);
    static uint8_t frames[64][VOICE_FRAME_BYTES];
    int16_t chunk[VOICE_FRAME * 10];
    tone(chunk, VOICE_FRAME * 10, 0, 9000.0f);
    V.nacc = 0, V.nfeed = 0;
    voice_capture_feed(chunk, VOICE_FRAME * 10);
    uint32_t ptt_off = voice_take_frames(frames, 64);
    voice_set_talking(true);
    voice_capture_feed(chunk, VOICE_FRAME * 10);
    uint32_t ptt_on = voice_take_frames(frames, 64);
    vchk(ptt_off == 0 && ptt_on == 10, "push-to-talk: released 0, held 10 frames", ptt_on, 10);
    voice_set_push_to_talk(false), V.gate_open_s = 0.0f;
    int16_t quiet[VOICE_FRAME * 30];
    memset(quiet, 0, sizeof quiet);
    voice_capture_feed(quiet, VOICE_FRAME * 30);
    uint32_t gate_quiet = voice_take_frames(frames, 64);
    voice_capture_feed(chunk, VOICE_FRAME * 10);
    uint32_t gate_voice = voice_take_frames(frames, 64);
    vchk(gate_quiet == 0 && gate_voice == 10, "open mic: silence 0, voice 10 frames", gate_voice, 10);
    // 3. two hosts over the loopback, 10 % loss on the client's side: 100 frames of the tone on NET_VOICE
    NetTransport ts, tc;
    if (!net_loop_open(&ts, 61) || !net_loop_open(&tc, 62)) return vchk(false, "loopback", 0, 1), false;
    NetHost* s = net_host_create(&ts, true, 4, 777);
    NetHost* c = net_host_create(&tc, false, 1, 777);
    NetSim sim = { 20.0f, 5.0f, 0.10f, 0.0f };
    net_set_sim(c, &sim);
    net_set_seed(c, 5);
    NetAddr sa = { NET_ADDR_LOOP, 0, 0, 61 };
    net_connect(c, &sa);
    voice_reset();
    memset(&V.st, 0, sizeof V.st);
    int peer = -1;
    uint32_t sent = 0, at = 0;
    uint16_t seq = 0;
    double t = 0.0;
    for (int step = 0; step < 600; step++, t += 0.01) {
        net_update(s, t), net_update(c, t);
        NetEvent ev;
        while (net_poll(s, &ev)) {
            if (ev.type == NET_EV_CONNECTED) peer = ev.peer;
            if (ev.type == NET_EV_MESSAGE && ev.channel == NET_VOICE) {
                NetReader r = { ev.data, ev.len, 0, false };
                uint8_t talker, f2[VOICE_FRAME_BYTES];
                uint16_t sq;
                if (voice_read_msg(&r, &talker, &sq, f2)) voice_receive(talker, sq, f2);
            }
        }
        while (net_poll(c, &ev)) {
        }
        if (net_connected(c, 0) && sent < 100 && step % 2 == 0) { // (a frame each 20 ms)
            int16_t pcm[VOICE_FRAME];
            tone(pcm, VOICE_FRAME, at, 9000.0f);
            at += VOICE_FRAME;
            voice_encode(pcm, VOICE_FRAME, fr);
            uint8_t buf[256];
            NetWriter w = { buf, 0, sizeof buf, false };
            voice_write_msg(&w, 1, seq++, fr);
            net_send(c, 0, NET_VOICE, buf, w.len);
            sent++;
        }
        net_flush(s, t), net_flush(c, t);
    }
    const VoiceStats* st = voice_stats();
    printf("[RealEngine] net_voice: loopback: %u sent, %u received, %u lost, %u late (10 %% loss on the way)\n", sent, st->frames_received, st->frames_lost, st->frames_late);
    vchk(peer >= 0 && sent == 100, "the client connected and sent 100 frames", sent, 100);
    vchk(st->frames_received + st->frames_lost == 100 || st->frames_received + st->frames_lost == 99, "received + lost (all accounted)", st->frames_received + st->frames_lost, 100);
    vchk(st->frames_received >= 80 && st->frames_received < 100, "received under 10 % loss", st->frames_received, 90);
    // the talker's jitter buffer, read as the mixer reads it at 48 kHz: the tone back (its energy), then dry: silence
    static float out48[48000 * 3];
    voice_pull(1, out48, 48000u * 2u, 48000.0f);
    double e = 0.0;
    for (uint32_t i = 0; i < 48000u * 2u; i++) e += (double)out48[i] * out48[i];
    float rms = (float)sqrt(e / (48000.0 * 2.0));
    vchk(rms > 0.08f, "played back at 48 kHz (its loudness)", rms, 0.2);
    // muted: a frame from talker 1 isn't played
    voice_set_muted(1, true);
    LONG before = ring_count(&V.t[1]);
    voice_receive(1, (uint16_t)(V.t[1].next_seq), fr);
    vchk(ring_count(&V.t[1]) == before, "muted: nothing into its buffer", (double)(ring_count(&V.t[1]) - before), 0);
    voice_set_muted(1, false);
    net_host_destroy(s), net_host_destroy(c);
    voice_reset();
    printf("[RealEngine] net_voice: %s (%d failures)\n", g_vf ? "FAILED" : "PASSED", g_vf);
    return g_vf == 0;
}
