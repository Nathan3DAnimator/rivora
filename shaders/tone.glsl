// (N26) Structure and Tone: what tone_grid.comp and composite.frag share (src/tone.h: the same numbers)
#define TONE_GX 64u
#define TONE_GY 36u
#define TONE_GZ 16u
#define TONE_LOG2_MIN (-10.0)
#define TONE_LOG2_RANGE 16.0
float tone_log_lum(vec3 c) {
    return clamp(log2(max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 1e-6)), TONE_LOG2_MIN, TONE_LOG2_MIN + TONE_LOG2_RANGE);
}
