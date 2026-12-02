// (N26) Structure and Tone: the local tone's bilateral grid (tone.h, shaders/tone_grid.comp)
#include "tone.h"

#include <stdio.h>
#include <string.h>

#include "gi.h"
#include "render.h"
#include "vkctx.h"

static const uint32_t s_tone_comp[] =
#include "tone_grid.comp.inc"
    ;

#define TONE_PUSH_STAGES (VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT) // (render.c's PUSH_STAGES)

static struct {
    ToneGrid g;
    VkPipelineLayout layout;
    ToneStats st;
    uint32_t views; // the grids built since the last collect
    bool ready, last_on;
} T;

bool tone_init(VkCtx* vk, VkPipelineLayout layout) {
    memset(&T, 0, sizeof T);
    T.layout = layout;
    VkShaderModule m = gpu_shader(vk, s_tone_comp, sizeof s_tone_comp);
    for (uint32_t k = 0; k < 2; k++) { // (a pipeline a pass: the specialization leaves each its own code)
        VkSpecializationMapEntry me = { 0, 0, 4 };
        VkSpecializationInfo si = { 1, &me, 4, &k };
        VkComputePipelineCreateInfo ci = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        ci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
        ci.stage.module = m;
        ci.stage.pName = "main";
        ci.stage.pSpecializationInfo = &si;
        ci.layout = layout;
        if (vkCreateComputePipelines(vk->device, vk->pipeline_cache, 1, &ci, NULL, &T.g.pipe[k]) != VK_SUCCESS) T.g.pipe[k] = VK_NULL_HANDLE;
    }
    vkDestroyShaderModule(vk->device, m, NULL);
    T.ready = T.g.pipe[0] && T.g.pipe[1] && gpu_buf_create(vk, &T.g.sums, TONE_SUM_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false) &&
              gpu_buf_create(vk, &T.g.packed, TONE_PACK_BYTES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false);
    if (!T.ready) printf("[RealEngine] aviso: Structure and Tone: its pipelines or buffers were not made (no local tone)\n");
    return T.ready;
}

void tone_shutdown(VkCtx* vk) {
    gpu_buf_destroy(vk, &T.g.sums);
    gpu_buf_destroy(vk, &T.g.packed);
    for (int k = 0; k < 2; k++)
        if (T.g.pipe[k]) vkDestroyPipeline(vk->device, T.g.pipe[k], NULL);
    memset(&T, 0, sizeof T);
}

bool tone_wanted(const GiSettings* gi, const RenderView* rv, int style, bool unlit) {
    return gi && rv && gi->local_tone && !unlit && style != RENDER_STYLE_STYLIZED && (rv->tone.v[0] > 0.001f || rv->tone.v[1] > 0.001f);
}

static float unit(float x) { return x > 0.0f ? x < 1.0f ? x : 1.0f : 0.0f; }

void tone_fill_frame(GpuFrame* fr, const RenderView* rv, bool on) {
    on = on && rv && T.ready;
    fr->tone_grid = on ? T.g.packed.addr : 0;
    fr->style[4][1] = on ? unit(rv->tone.v[0]) : 0.0f;
    fr->style[4][2] = on ? unit(rv->tone.v[1]) : 0.0f;
    T.last_on = on;
}

void tone_record(VkCommandBuffer cmd, VkDescriptorSet set, const Push* push, const GpuFrame* fr) {
    if (!T.ready || !fr->tone_grid) return;
    const VkPipelineStageFlags2 CS = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, FS = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    const VkAccessFlags2 RD = VK_ACCESS_2_SHADER_STORAGE_READ_BIT, WR = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    // (the last composite's read of the grid, the exposure just written, the last view's sums)
    gpu_barrier(cmd, FS | CS, WR, CS, RD | WR | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, T.layout, 0, 1, &set, 0, NULL);
    Push p = *push;
    p.instances = T.g.sums.addr, p.pass = 0, p.pad = 0;
    vkCmdPushConstants(cmd, T.layout, TONE_PUSH_STAGES, 0, sizeof p, &p);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, T.g.pipe[0]);
    vkCmdDispatch(cmd, TONE_GX, TONE_GY, 1);
    gpu_barrier(cmd, CS, WR, CS, RD);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, T.g.pipe[1]);
    vkCmdDispatch(cmd, (TONE_CELLS + 63u) / 64u, 1, 1);
    gpu_barrier(cmd, CS, WR, FS, RD);
    vkCmdPushConstants(cmd, T.layout, TONE_PUSH_STAGES, 0, sizeof *push, push); // (the caller's back)
    T.views++;
}

void tone_collect(double gpu_ms) {
    T.st.gpu_ms = gpu_ms;
    T.st.views = T.views;
    T.views = 0;
}

const ToneStats* tone_stats(void) {
    T.st.on = T.last_on;
    return &T.st;
}
