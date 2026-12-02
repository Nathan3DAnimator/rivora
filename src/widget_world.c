// Widget Component (N7): widget_world.h. The actors with a Widget found while playing, each a widget instance and a Scene
// Capture slot; their draw lists laid out in the ImGui frame, rendered into the slots' pictures after the main view by a
// pipeline of ImGui's shape (its vertices, its textures' descriptor sets), into an RGBA8 target.
#define CIMGUI_DEFINE_ENUMS_AND_STRUCTS
#include <cimgui.h>

#include "widget_world.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "blueprint.h"
#include "components.h"

#include "interaction.h"
#include "material.h"
#include "platform.h"
#include "render.h"
#include "render_gpu.h"
#include "scene_capture.h"
#include "ui_widget.h"
#include "plugins.h"
#include "vehicle.h" // ((S18) the cab's pointer)
#include "vkctx.h"

static const uint32_t s_ww_vert[] =
#include "widget_world.vert.inc"
    ;
static const uint32_t s_ww_frag[] =
#include "widget_world.frag.inc"
    ;

#define WW_VERTS 65536u   // a frame's vertices for all of them (ImDrawVert: 20 bytes)
#define WW_INDICES 196608u
#define WW_RATE 30.0f

typedef struct WWItem {
    Entity actor, widget;
    uint32_t cls;
    int slot;
    uint32_t w, h;
    ImDrawList* dl;
    bool built;       // its list is this frame's (drawn into its picture next)
    double last;      // its last picture (s)
    bool plane;
    bool shown;       // its material's Capture set (the material compiled: tried each frame until then)
} WWItem;

static struct {
    WWItem it[WW_MAX];
    uint32_t n;
    double next_scan;
    bool ptr_on, ptr_down;
    float ptr_o[3], ptr_d[3];
    VkPipeline pipe;
    VkPipelineLayout layout;
    VkDescriptorSetLayout dsl, dsl_s; // (ImGui's backend's: the texture alone in set 0, the sampler in set 1)
    VkDescriptorPool pool;
    VkDescriptorSet smp_set;
    VkSampler smp;
    bool pipe_failed;
    // (lote 3 fazenda: the cab's 80 ms frame) its pipeline and buffers made on a thread at the start (widget_world_prewarm),
    // not in the first frame that draws one; until it is done the widgets wait a frame
    ReThread* warm;
    volatile int32_t warm_done;
    GpuBuf vb[RE_FRAMES_IN_FLIGHT], ib[RE_FRAMES_IN_FLIGHT];
    WidgetWorldStats st;
} W;

const WidgetWorldStats* widget_world_stats(void) { return &W.st; }
static void scan(World* w);
bool widget_world_active(World* w) {
    double t = re_time_seconds();
    if (t >= W.next_scan) scan(w), W.next_scan = t + (W.n ? 0.5 : 0.25);
    return W.n > 0;
}
void widget_world_set_pointer(bool on, const float o[3], const float d[3], bool down) {
    W.ptr_on = on, W.ptr_down = down;
    if (on) memcpy(W.ptr_o, o, 12), memcpy(W.ptr_d, d, 12);
}
Entity widget_world_widget(World* w, Entity actor) {
    for (uint32_t i = 0; i < W.n; i++)
        if (W.it[i].actor == actor && ecs_alive(w, W.it[i].widget)) return W.it[i].widget;
    return ENTITY_NONE;
}

static void item_drop(uint32_t i) {
    scene_capture_release(W.it[i].slot);
    if (W.it[i].dl) ImDrawList_destroy(W.it[i].dl);
    W.it[i] = W.it[--W.n];
}
void widget_world_end_play(void) {
    while (W.n) item_drop(W.n - 1);
    W.next_scan = 0.0, W.ptr_on = false;
    memset(&W.st, 0, sizeof W.st);
}

// the screen's material on the actor (its own instance), its Capture the slot + 1
static void show_on(World* w, WWItem* it) {
    CStaticMesh* m = ecs_get(w, it->actor, COMP_STATIC_MESH);
    if (!m) return;
    Material* mat = m->material ? mat_find_hash(m->material) : NULL;
    if (!scene_capture_show(w, it->actor, ENTITY_NONE) || !mat) { // (not a screen's: Examples/M_Screen)
        char p[1200];
        snprintf(p, sizeof p, "%s/Materials/Examples/M_Screen.rmat", ui_content_root()); // (the game has no content.c)
        Material* s = mat_load(p);
        if (s) m->material = s->hash;
    }
    mat = m->material ? mat_find_hash(m->material) : NULL;
    if (!mat) return;
    uint32_t slot = mat_dynamic_for(it->actor, mat);
    float v[4] = { (float)(it->slot + 1), 0, 0, 1 }, z[4] = { 0, 0, 0, 1 };
    it->shown = mat_set_param(slot, "Capture", v);
    mat_set_param(slot, "Static", z);
}

// the actors with a Widget: new ones get their widget and a slot; gone ones let theirs go
static void scan(World* w) {
    for (uint32_t i = 0; i < W.n;) {
        const CStaticMesh* m = ecs_alive(w, W.it[i].actor) ? ecs_get(w, W.it[i].actor, COMP_STATIC_MESH) : NULL;
        if (!m || m->widget != W.it[i].cls) item_drop(i);
        else i++;
    }
    for (uint32_t ai = 0; ai < w->archetype_count && W.n < WW_MAX; ai++) {
        EcsArchetype* ar = &w->archetypes[ai];
        if (!(ar->mask & COMP_BIT(COMP_STATIC_MESH)) || !ar->count) continue;
        const CStaticMesh* sm = ecs_arch_column(ar, COMP_STATIC_MESH);
        const Entity* ents = ecs_arch_entities(ar);
        for (uint32_t r = 0; r < ar->count && W.n < WW_MAX; r++) {
            if (!sm[r].widget) continue;
            bool have = false;
            for (uint32_t i = 0; i < W.n && !have; i++) have = W.it[i].actor == ents[r];
            if (have) continue;
            BpAsset* cls = bp_find_hash(sm[r].widget);
            if (!cls) continue;
            Entity actor = ents[r];
            uint32_t mesh = sm[r].mesh, ww = sm[r].widget_w ? sm[r].widget_w : 1024u, wh = sm[r].widget_h ? sm[r].widget_h : 576u;
            int slot = scene_capture_claim(actor);
            if (slot < 0) return;
            Entity widget = ui_create_widget(w, cls); // (its BeginPlay may make actors: the arrays read again after)
            if (!widget) {
                scene_capture_release(slot);
                continue;
            }
            WWItem* it = &W.it[W.n++];
            memset(it, 0, sizeof *it);
            it->actor = actor, it->widget = widget, it->cls = cls->hash, it->slot = slot, it->last = -1e9;
            it->w = ww < 64 ? 64 : ww > 2048 ? 2048 : ww, it->h = wh < 64 ? 64 : wh > 2048 ? 2048 : wh;
            it->plane = mesh == SHAPE_PLANE;
            scene_capture_set_widget(slot, widget);
            show_on(w, it);
            ui_live_world(w, widget, 0.0f);
            return; // (one a scan: the archetypes may have moved)
        }
    }
}

// the ray on a plane actor's face: where on its picture (px), how far along the ray
static bool ray_on(World* w, const WWItem* it, const float o[3], const float d[3], float px[2], float* dist) {
    const CTransform* t = ecs_get(w, it->actor, COMP_TRANSFORM);
    if (!t) return false;
    float r[3][4];
    render_transform_rows(t, r);
    float ax[3] = { r[0][0], r[1][0], r[2][0] }, ay[3] = { r[0][1], r[1][1], r[2][1] }, az[3] = { r[0][2], r[1][2], r[2][2] }, c[3] = { r[0][3], r[1][3], r[2][3] };
    float dn = d[0] * az[0] + d[1] * az[1] + d[2] * az[2];
    if (fabsf(dn) < 1e-6f) return false;
    float s = ((c[0] - o[0]) * az[0] + (c[1] - o[1]) * az[1] + (c[2] - o[2]) * az[2]) / dn;
    if (s < 0.0f) return false;
    float p[3] = { o[0] + d[0] * s - c[0], o[1] + d[1] * s - c[1], o[2] + d[2] * s - c[2] };
    float lx2 = ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2], ly2 = ay[0] * ay[0] + ay[1] * ay[1] + ay[2] * ay[2];
    if (lx2 < 1e-8f || ly2 < 1e-8f) return false;
    float x = (p[0] * ax[0] + p[1] * ax[1] + p[2] * ax[2]) / lx2, y = (p[0] * ay[0] + p[1] * ay[1] + p[2] * ay[2]) / ly2;
    if (x < -50.0f || x > 50.0f || y < -50.0f || y > 50.0f) return false;
    // (the Plane's UVs: u along +X, v down from +Y: the widget's top is the plane's +Y edge)
    px[0] = (x + 50.0f) / 100.0f * (float)it->w, px[1] = (50.0f - y) / 100.0f * (float)it->h;
    *dist = s;
    return true;
}

void widget_world_frame(World* w, float dt) {
    double t0 = re_time_seconds();
    scene_capture_set_widget_hooks(widget_world_render, widget_world_end_play); // (re_render calls back)
    plugins_widget_hook(widget_world_widget); // ((S18) the plugins set its texts, read its clicks)
    widget_world_active(w);
    W.st.widgets = W.n, W.st.hovered = ENTITY_NONE;
    if (!W.n) return;
    // the pointer: a test's or the player's Interactor's ray; the nearest plane it is on
    float o[3], d[3], reach = 1e9f;
    bool down = false, ray = W.ptr_on;
    if (ray) memcpy(o, W.ptr_o, 12), memcpy(d, W.ptr_d, 12), down = W.ptr_down;
    else ray = interaction_player_ray(w, o, d, &down, &reach);
    if (!ray && (ray = vehicle_cab_ray(w, o, d, &down))) reach = 250.0f; // ((S18) driving, from the cab: the dashboard's buttons)
    int hov = -1;
    float hov_px[2] = { 0, 0 }, best = reach;
    for (uint32_t i = 0; ray && i < W.n; i++) {
        float px[2], s;
        if (W.it[i].plane && ray_on(w, &W.it[i], o, d, px, &s) && s < best) best = s, hov = (int)i, hov_px[0] = px[0], hov_px[1] = px[1];
    }
    if (hov >= 0) W.st.hovered = W.it[hov].actor, W.st.hover_px[0] = hov_px[0], W.st.hover_px[1] = hov_px[1];
    ImFontAtlas* atlas = igGetIO_Nil()->Fonts;
    for (uint32_t i = 0; i < W.n; i++) {
        WWItem* it = &W.it[i];
        it->built = false;
        if (!it->shown) show_on(w, it); // (its material not compiled before: again)
        bool due = t0 - it->last >= 1.0 / WW_RATE;
        bool wanted = scene_capture_slot_seen(it->slot) || (int)i == hov || it->last < -1e8; // (its first picture: once)
        if (!due || !wanted || !ecs_alive(w, it->widget)) continue;
        if (!it->dl) it->dl = ImDrawList_ImDrawList(igGetDrawListSharedData()); // (ImGui's: made in its frame)
        ImDrawList__ResetForNewFrame(it->dl);
        ImDrawList_PushTexture(it->dl, atlas->TexRef);
        ImDrawList_PushClipRect(it->dl, (ImVec2){ 0, 0 }, (ImVec2){ (float)it->w, (float)it->h }, false);
        ui_draw_world(w, it->widget, it->dl, (float)it->w, (float)it->h, (int)i == hov ? hov_px : NULL, (int)i == hov && down, dt);
        it->built = true, it->last = t0;
    }
    W.st.cpu_ms = (re_time_seconds() - t0) * 1000.0;
}

// --- the GPU: ImGui's vertices into an RGBA8 target, its textures by their descriptor sets ---
static bool pipe_make(VkCtx* vk) {
    if (W.pipe || W.pipe_failed) return W.pipe != VK_NULL_HANDLE;
    W.pipe_failed = true;
    // the layouts as ImGui's backend makes its own (its textures' sets bind here): the texture, the sampler
    VkDescriptorSetLayoutBinding b = { 0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL };
    VkDescriptorSetLayoutCreateInfo dci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    dci.bindingCount = 1, dci.pBindings = &b;
    if (vkCreateDescriptorSetLayout(vk->device, &dci, NULL, &W.dsl) != VK_SUCCESS) return false;
    b.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    if (vkCreateDescriptorSetLayout(vk->device, &dci, NULL, &W.dsl_s) != VK_SUCCESS) return false;
    VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter = si.minFilter = VK_FILTER_LINEAR, si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.minLod = -1000.0f, si.maxLod = 1000.0f, si.maxAnisotropy = 1.0f;
    if (vkCreateSampler(vk->device, &si, NULL, &W.smp) != VK_SUCCESS) return false;
    VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_SAMPLER, 1 };
    VkDescriptorPoolCreateInfo pi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pi.maxSets = 1, pi.poolSizeCount = 1, pi.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(vk->device, &pi, NULL, &W.pool) != VK_SUCCESS) return false;
    VkDescriptorSetAllocateInfo ai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorPool = W.pool, ai.descriptorSetCount = 1, ai.pSetLayouts = &W.dsl_s;
    if (vkAllocateDescriptorSets(vk->device, &ai, &W.smp_set) != VK_SUCCESS) return false;
    VkDescriptorImageInfo di = { W.smp, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED };
    VkWriteDescriptorSet wr = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    wr.dstSet = W.smp_set, wr.descriptorCount = 1, wr.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, wr.pImageInfo = &di;
    vkUpdateDescriptorSets(vk->device, 1, &wr, 0, NULL);
    VkDescriptorSetLayout sets[2] = { W.dsl, W.dsl_s };
    VkPushConstantRange pc = { VK_SHADER_STAGE_VERTEX_BIT, 0, 16 };
    VkPipelineLayoutCreateInfo lci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    lci.setLayoutCount = 2, lci.pSetLayouts = sets, lci.pushConstantRangeCount = 1, lci.pPushConstantRanges = &pc;
    if (vkCreatePipelineLayout(vk->device, &lci, NULL, &W.layout) != VK_SUCCESS) return false;
    VkShaderModule vs = gpu_shader(vk, s_ww_vert, sizeof s_ww_vert), fs = gpu_shader(vk, s_ww_frag, sizeof s_ww_frag);
    if (vs && fs) {
        VkPipelineShaderStageCreateInfo st[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO },
                                                  { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT, st[0].module = vs, st[0].pName = "main";
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT, st[1].module = fs, st[1].pName = "main";
        VkVertexInputBindingDescription vb = { 0, sizeof(ImDrawVert), VK_VERTEX_INPUT_RATE_VERTEX };
        VkVertexInputAttributeDescription va[3] = { { 0, 0, VK_FORMAT_R32G32_SFLOAT, 0 }, { 1, 0, VK_FORMAT_R32G32_SFLOAT, 8 },
                                                    { 2, 0, VK_FORMAT_R8G8B8A8_UNORM, 16 } };
        VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
        vi.vertexBindingDescriptionCount = 1, vi.pVertexBindingDescriptions = &vb, vi.vertexAttributeDescriptionCount = 3, vi.pVertexAttributeDescriptions = va;
        VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
        rs.polygonMode = VK_POLYGON_MODE_FILL, rs.cullMode = VK_CULL_MODE_NONE, rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
        VkPipelineColorBlendAttachmentState ba = { 0 };
        ba.blendEnable = VK_TRUE;
        ba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, ba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, ba.colorBlendOp = VK_BLEND_OP_ADD;
        ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE, ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, ba.alphaBlendOp = VK_BLEND_OP_ADD;
        ba.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
        cb.attachmentCount = 1, cb.pAttachments = &ba;
        VkDynamicState dyn[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
        dy.dynamicStateCount = 2, dy.pDynamicStates = dyn;
        VkFormat cf = VK_FORMAT_R8G8B8A8_UNORM;
        VkPipelineRenderingCreateInfo ri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
        ri.colorAttachmentCount = 1, ri.pColorAttachmentFormats = &cf;
        VkGraphicsPipelineCreateInfo ci = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, &ri };
        ci.stageCount = 2, ci.pStages = st;
        ci.pVertexInputState = &vi, ci.pInputAssemblyState = &ia, ci.pViewportState = &vp, ci.pRasterizationState = &rs;
        ci.pMultisampleState = &ms, ci.pDepthStencilState = &ds, ci.pColorBlendState = &cb, ci.pDynamicState = &dy;
        ci.layout = W.layout;
        if (vkCreateGraphicsPipelines(vk->device, vk->pipeline_cache, 1, &ci, NULL, &W.pipe) != VK_SUCCESS) W.pipe = VK_NULL_HANDLE;
    }
    if (vs) vkDestroyShaderModule(vk->device, vs, NULL);
    if (fs) vkDestroyShaderModule(vk->device, fs, NULL);
    bool ok = W.pipe != VK_NULL_HANDLE;
    for (uint32_t k = 0; ok && k < RE_FRAMES_IN_FLIGHT; k++)
        ok = gpu_buf_create(vk, &W.vb[k], (VkDeviceSize)WW_VERTS * sizeof(ImDrawVert), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, true) &&
             gpu_buf_create(vk, &W.ib[k], (VkDeviceSize)WW_INDICES * sizeof(ImDrawIdx), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, true);
    if (!ok) {
        printf("[RealEngine] aviso: Widget Component: its pipeline or buffers were not made (the widgets not drawn on meshes)\n");
        return false;
    }
    W.pipe_failed = false;
    return true;
}

static int warm_thread(void* arg) {
    pipe_make((VkCtx*)arg);
    re_atomic_store(&W.warm_done, 1);
    return 0;
}
void widget_world_prewarm(VkCtx* vk) {
    if (vk && vk->device && !W.warm && !W.pipe) W.warm = re_thread_start(warm_thread, vk);
}
static bool warm_ready(void) { // (the thread's work done: joined once)
    if (!W.warm) return true;
    if (!re_atomic_load(&W.warm_done)) return false;
    re_thread_join(W.warm), W.warm = NULL;
    return true;
}

void widget_world_shutdown(VkCtx* vk) {
    if (!vk || !vk->device) return;
    if (W.warm) re_thread_join(W.warm), W.warm = NULL;
    vkDeviceWaitIdle(vk->device);
    for (uint32_t k = 0; k < RE_FRAMES_IN_FLIGHT; k++) gpu_buf_destroy(vk, &W.vb[k]), gpu_buf_destroy(vk, &W.ib[k]);
    if (W.pipe) vkDestroyPipeline(vk->device, W.pipe, NULL);
    if (W.layout) vkDestroyPipelineLayout(vk->device, W.layout, NULL);
    if (W.dsl) vkDestroyDescriptorSetLayout(vk->device, W.dsl, NULL);
    if (W.dsl_s) vkDestroyDescriptorSetLayout(vk->device, W.dsl_s, NULL);
    if (W.pool) vkDestroyDescriptorPool(vk->device, W.pool, NULL);
    if (W.smp) vkDestroySampler(vk->device, W.smp, NULL);
    W.pipe = VK_NULL_HANDLE, W.layout = VK_NULL_HANDLE, W.dsl = W.dsl_s = VK_NULL_HANDLE, W.pool = VK_NULL_HANDLE, W.smp = VK_NULL_HANDLE;
    W.smp_set = VK_NULL_HANDLE, W.pipe_failed = false;
}

static VkDescriptorSet tex_of(const ImDrawCmd* c) {
    ImTextureID id = c->TexRef._TexData ? c->TexRef._TexData->TexID : c->TexRef._TexID;
    return (VkDescriptorSet)(uintptr_t)id;
}

void widget_world_render(VkCtx* vk, void* cmdp, World* w) {
    (void)w;
    W.st.drawn = W.st.vertices = 0;
    bool any = false;
    for (uint32_t i = 0; i < W.n && !any; i++) any = W.it[i].built;
    if (!any || !warm_ready() || !pipe_make(vk)) return;
    VkCommandBuffer cmd = (VkCommandBuffer)cmdp;
    uint32_t f = vk->frame, vo = 0, io = 0;
    ImDrawVert* vdst = W.vb[f].mapped;
    ImDrawIdx* idst = W.ib[f].mapped;
    gpu_mark_detail(cmd, "Widget Component");
    for (uint32_t i = 0; i < W.n; i++) {
        WWItem* it = &W.it[i];
        if (!it->built) continue;
        it->built = false;
        ImDrawList* dl = it->dl;
        uint32_t nv = (uint32_t)dl->VtxBuffer.Size, ni = (uint32_t)dl->IdxBuffer.Size;
        if (!nv || !ni || vo + nv > WW_VERTS || io + ni > WW_INDICES) continue;
        GpuImage* img = render_capture_image(vk, (uint32_t)it->slot, it->w, it->h);
        if (!img) continue;
        memcpy(vdst + vo, dl->VtxBuffer.Data, nv * sizeof(ImDrawVert));
        memcpy(idst + io, dl->IdxBuffer.Data, ni * sizeof(ImDrawIdx));
        // the picture: the screens' reads before, a color target now, sampled again after (GENERAL throughout)
        gpu_barrier(cmd, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
        ca.imageView = img->view, ca.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        ca.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ca.clearValue.color = (VkClearColorValue){ { 0.012f, 0.014f, 0.018f, 1.0f } };
        VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
        ri.renderArea.extent.width = it->w, ri.renderArea.extent.height = it->h;
        ri.layerCount = 1, ri.colorAttachmentCount = 1, ri.pColorAttachments = &ca;
        vkCmdBeginRendering(cmd, &ri);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, W.pipe);
        VkDeviceSize off = (VkDeviceSize)vo * sizeof(ImDrawVert);
        vkCmdBindVertexBuffers(cmd, 0, 1, &W.vb[f].buffer, &off);
        vkCmdBindIndexBuffer(cmd, W.ib[f].buffer, (VkDeviceSize)io * sizeof(ImDrawIdx), sizeof(ImDrawIdx) == 2 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32);
        VkViewport vp = { 0, 0, (float)it->w, (float)it->h, 0, 1 };
        vkCmdSetViewport(cmd, 0, 1, &vp);
        // (the engine's Plane shows its texture's u mirrored from its face: the widget drawn mirrored there reads right)
        float pc[4] = { (it->plane ? -2.0f : 2.0f) / (float)it->w, 2.0f / (float)it->h, it->plane ? 1.0f : -1.0f, -1.0f };
        vkCmdPushConstants(cmd, W.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof pc, pc);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, W.layout, 1, 1, &W.smp_set, 0, NULL); // (the sampler)
        VkDescriptorSet bound = VK_NULL_HANDLE;
        for (int c = 0; c < dl->CmdBuffer.Size; c++) {
            const ImDrawCmd* dc = &dl->CmdBuffer.Data[c];
            if (dc->UserCallback || !dc->ElemCount) continue;
            VkDescriptorSet ds = tex_of(dc);
            if (!ds) continue;
            float x0 = fmaxf(dc->ClipRect.x, 0.0f), y0 = fmaxf(dc->ClipRect.y, 0.0f);
            float x1 = fminf(dc->ClipRect.z, (float)it->w), y1 = fminf(dc->ClipRect.w, (float)it->h);
            if (x1 <= x0 || y1 <= y0) continue;
            if (it->plane) { // (mirrored: the clip rectangle too)
                float m0 = (float)it->w - x1, m1 = (float)it->w - x0;
                x0 = m0, x1 = m1;
            }
            VkRect2D sc = { { (int32_t)x0, (int32_t)y0 }, { (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) } };
            vkCmdSetScissor(cmd, 0, 1, &sc);
            if (ds != bound) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, W.layout, 0, 1, &ds, 0, NULL), bound = ds;
            vkCmdDrawIndexed(cmd, dc->ElemCount, 1, dc->IdxOffset, (int32_t)dc->VtxOffset, 0);
        }
        vkCmdEndRendering(cmd);
        gpu_barrier(cmd, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        vo += nv, io += ni;
        W.st.drawn++, W.st.total++, W.st.vertices += nv;
    }
    gpu_mark_detail(cmd, "(depois do Widget Component)");
}
