// (2026-11-26, lote 3) Voice chat (notas-dev/online.md "Chat de voz"): the microphone by WASAPI (16 kHz mono, pulled each
// frame), IMA ADPCM 4:1 frames of 20 ms (an own codec: Opus isn't in the repository), sent on the network's own
// unreliable channel (NET_VOICE: sequenced, an old frame dropped) and played per talker through the mixer, at the
// talker's pawn (3D) or flat, after a small jitter buffer. Push-to-talk or an open mic with a voice gate; mute per player.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "net.h"

#define VOICE_RATE 16000
#define VOICE_FRAME 320       // samples a frame (20 ms)
#define VOICE_MAX_TALKERS 16
#define VOICE_FRAME_BYTES (3 + VOICE_FRAME / 2) // (predictor, index, then two samples a byte)

// --- The codec (IMA ADPCM): a frame's samples into bytes and back; the state starts from the frame's first sample ---
uint32_t voice_encode(const int16_t* pcm, uint32_t n, uint8_t* out);
uint32_t voice_decode(const uint8_t* in, uint32_t len, int16_t* out, uint32_t cap);

// --- The microphone (WASAPI capture: the default communications device) ---
bool voice_capture_start(void);
void voice_capture_stop(void);
bool voice_capturing(void);
// Its samples since the last call at 16 kHz mono (resampled from the device); the tests feed their own instead
uint32_t voice_capture_read(int16_t* out, uint32_t cap);
void voice_capture_feed(const int16_t* pcm, uint32_t n); // (the tests: as if the microphone said it)

// --- Sending: push-to-talk (held) or an open mic gated by the voice's level ---
void voice_set_enabled(bool on); // (off by default: the microphone opens in a session once it is on)
bool voice_enabled(void);
void voice_set_push_to_talk(bool ptt);
void voice_set_talking(bool held);     // the push-to-talk key (Blueprint, the input)
bool voice_transmitting(void);         // sending now
// The frames ready to send (each VOICE_FRAME samples encoded: VOICE_FRAME_BYTES); count
uint32_t voice_take_frames(uint8_t (*out)[VOICE_FRAME_BYTES], uint32_t cap);
// A message: M_VOICE's body (the talker, the frame's number, the frame) and back
void voice_write_msg(NetWriter* w, uint8_t talker, uint16_t seq, const uint8_t* frame);
bool voice_read_msg(NetReader* r, uint8_t* talker, uint16_t* seq, uint8_t* frame);

// --- Playing: each talker's jitter buffer, played through the mixer (3D at the entity, else flat) ---
void voice_receive(int talker, uint16_t seq, const uint8_t* frame); // (muted: dropped)
void voice_set_talker_entity(int talker, uint32_t entity);          // its pawn (0: flat)
void voice_set_talker_volume(int talker, float volume);             // (lote 6 terror) 0-1 (1 by default: the co-op's proximity voice lowers it)
float voice_talker_volume(int talker);
void voice_set_muted(int talker, bool muted);
bool voice_muted(int talker);
float voice_talker_level(int talker); // the last frames' loudness (0-1: the UI's meter)
void voice_update(float dt);          // every frame: the talkers' voices started or stopped
void voice_reset(void);               // (a session's end)
// The talker's jitter buffer read as the mixer reads it (out: mono at rate); the tests read it directly
void voice_pull(int talker, float* out, uint32_t frames, float rate);

typedef struct VoiceStats {
    uint32_t frames_sent, frames_received, frames_lost, frames_late, underruns;
    float kbps_out, kbps_in;
} VoiceStats;
const VoiceStats* voice_stats(void);

// --net-voice-test (the suite's net_voice): two hosts over the loopback, a tone through the codec and the channel
bool voice_selftest(void);
