// (2026-12-02, LINK Rivora <-> Tlender, stage R3) INTERNAL to the Rivora: what tlink.c (the worker, the verdict, the view,
// the person's requests), tlink_store.c (the model folders, the manifest, the local hashes), tlink_apply.c (stage and
// commit) and the converter (tlink_rasset.inc, inside tlend_import.c) offer each other, beyond the contract's tlink.h.
// Threads: everything here runs on the link's worker, except what says "main". No GPU, no Vulkan.
#pragma once
#include "tlink.h"
#include "tlink_net.h"
#include "tlink_proto.h"

struct SkelMesh;
struct JsonWriter;

// ---- Paths and the model folder (tlink_store.c) --------------------------------------------------------------------
// "/Content/x" -> "<content_disk>/x". False: not under /Content or too long.
bool tlink_disk_of(const char* content_disk, const char* vpath, char* out, size_t cap);
bool tlink_file_exists(const char* disk);
// "<folder>/.tlink/manifest.rtlink" on disk.
bool tlink_manifest_disk(const char* content_disk, const char* folder_vpath, char* out, size_t cap);
// The model folder with Mesh/ Materials/ Textures/ Animations/ Rig/ .tlink/ (Rig/ is never written after this).
bool tlink_folder_make(const char* content_disk, const char* folder_vpath);
// The dev's name rules applied (only the rules: no file-name cleaning).
void tlink_apply_rules(const char* name, const TlinkSettings* s, char* out, size_t cap);
// The asset's file stem for an item name (rules, clean; a texture loses its own extension).
bool tlink_item_file_name(const char* name, uint32_t kind, const TlinkSettings* s, char* out, size_t cap);
// Known models under root (recursive, depth <= 6); plain: the first level folders without a store are listed too (zero
// uuid, the folder's name as model_name). tlink_scan_models (tlink.h) = plain false.
uint32_t tlink_scan_models_ex(const char* content_disk, const char* root_vpath, TlinkKnownModel* out, uint32_t cap, bool plain);
// Keeps the newest `keep` folders of "<folder>/.tlink/backup".
void tlink_prune_backups(const char* content_disk, const char* folder_vpath, uint32_t keep);
// An entry replaced in place (or added): returns its index, -1 no memory. Strings copied.
int tlink_store_put(TlinkStore* st, uint64_t item_id, uint32_t kind, const char* tl_name, const char* asset, uint32_t flags,
                    const uint8_t base_src[32], const uint8_t base_local[32]);
// The Tlender made a NEW item instead of replacing (RESULT new_item_id): the old entry becomes SUPERSEDED (asset ""), a
// new entry follows the new item with the asset.
bool tlink_store_follow(TlinkStore* st, int old_index, uint64_t new_item_id, const char* new_name,
                        const uint8_t base_src[32], const uint8_t base_local[32]);

// ---- A .rskm read by the link (standalone: never the editor's registry) ---------------------------------------------
// Ownership: tlink_rskm_read mallocs; tlink_rskm_free frees (never anim_skel_release: the bones are a plain block).
struct SkelMesh* tlink_rskm_read(const char* disk);
void tlink_rskm_free(struct SkelMesh* m);
// The skins' .rmesh files of a .rskm (searched in its folder and its Meshes/), in the skins' order; returns how many
// were found; out[i] empty when skin i's file is missing.
uint32_t tlink_rskm_skin_files(const char* content_disk, const char* rskm_vpath, const struct SkelMesh* m,
                               char (*out_disk)[TLINK_PATH_MAX], uint32_t cap);
// tlink_local_hash of files already read from other places (staged temps): for a mesh kind (MESH / UV) the .rmesh files
// in order; for SKELETON the .rskm.
bool tlink_hash_meshes(const char (*disks)[TLINK_PATH_MAX], uint32_t n, uint32_t kind, uint8_t out[32]);

// ---- The converter (tlink_rasset.inc in tlend_import.c) ------------------------------------------------------------
// Ownership: the caller's (worker) values.
typedef struct TlinkConvert {
    const char* content_disk;
    const char* folder_vpath;       // the model's folder
    const char* blob_disk;          // the received blob
    const TlinkSendBegin* begin;
    const TlinkSettings* settings;
    const TlinkStore* store;        // the model's (never NULL; may be empty)
    const TlinkStoreEntry* entry;   // the item's (NULL: new)
    const char* asset_vpath;        // the target asset (UV / SKELETON: the mesh asset)
    bool beside;                    // KEEP_BOTH: a new asset beside
} TlinkConvert;
// Validates the blob whole and writes only "<final>.tlink-new" files inside the model folder; fills out->files, count,
// dropped, detail. Nothing renamed, nothing deleted (but its own temps on failure).
TlinkErr tlink_convert(const TlinkConvert* c, TlinkStageResult* out);
// A staged file added to the result (the temp's path made from the final one). NULL: full or outside the model folder.
TlinkStaged* tlink_stage_add(TlinkStageResult* out, const char* content_disk, const char* folder_vpath, const char* final_disk,
                             const char* vpath);
// The kept copy of an item's last applied MESH blob: "<folder>/.tlink/source/<id hex | name>.rasset" (UV updates and
// the way back, R4).
bool tlink_kept_blob_path(const char* content_disk, const char* folder_vpath, uint64_t mesh_item_id, const char* mesh_name,
                          char* out, size_t cap);

// ---- Exporting (tlink_export.c) ------------------------------------------------------------------------------------
// tlink_export_item with what the link knows: begin->name / item_id in (the item's; "" name: the asset's), format, ext,
// flags, colorspace, hashes and total out. set NULL: defaults; max_blob 0: no limit. note: why it failed, or what did not
// fit in what was sent ("" nothing). Worker.
bool tlink_export_run(const char* content_disk, const char* vpath, uint32_t kind, const char* out_blob, const TlinkSettings* set,
                      uint64_t max_blob, TlinkSendBegin* begin, char* note, size_t note_cap, TlinkErr* err);
// ---- Committing (tlink_apply.c) ------------------------------------------------------------------------------------
// Worker, after tlink_stage_blob: the temps flushed to the disk and (backup_dir_disk not NULL) the files to be replaced
// copied there and flushed, so the main thread's commit is one rename a file, without write-through. False: err filled.
bool tlink_commit_prepare(const TlinkStageResult* r, const char* backup_dir_disk, char* err, size_t cap);
// Main: one prepared file renamed over its final (tlink_commit's rules: OK, BUSY, IO).
TlinkErr tlink_commit_one(const TlinkStaged* f);
// A stand-in exporter (tests): writes the blob and fills begin. NULL: tlink_export_run.
typedef bool (*TlinkExporter)(const char* content_disk, const char* vpath, uint32_t kind, const char* out_blob,
                              TlinkSendBegin* begin, TlinkErr* err);
void tlink_core_set_exporter(TlinkExporter fn);

// ---- The core's life, called by tlink_net.c (main thread) ----------------------------------------------------------
void tlink_core_start(const TlinkHost* host, const TlinkSettings* s);
void tlink_core_stop(void);                 // the worker joined, the view and the staged temps freed / removed
void tlink_core_settings(const TlinkSettings* s);
// Every event of the network; may take ev->buf (sets it NULL: the worker frees it).
void tlink_core_event(TlinkNetEvent* ev);
void tlink_core_frame(double now);          // results of the worker: view swap, commits (<= 8 files), RESULTs
// The test: jobs not finished yet (0: the worker is idle and nothing waits for the main thread).
// The periodic look at the files only counts when it found a change (until the new view is out).
uint32_t tlink_core_busy(void);

// ---- The .tlend 109 `link` block (tlend_import.c writes the stores of what a file import made) ----------------------
typedef struct TlinkFileLink {
    uint8_t file_uid[16];
    char file_name[128];
    uint8_t model_uuid[16];
    char model_name[128];
} TlinkFileLink;
// The imported folder becomes a known model: a store with the MESH items matched to their assets (base_src unknown: the
// first link shows them as to be chosen). items[i]: id, object name, asset vpath ("" skipped).
typedef struct TlinkFileItem {
    uint64_t id;
    char name[128];
    char asset[512];
} TlinkFileItem;
bool tlink_store_from_import(const char* content_disk, const char* folder_vpath, const TlinkFileLink* link,
                             const TlinkFileItem* items, uint32_t n);

// ---- Tests (tlink_apply_test.c; the blobs are made by tlink_rasset.inc) ---------------------------------------------
typedef struct TlinkTestBlob {
    uint32_t kind;              // TLINK_KIND_MESH / UV / MATERIAL / TEXTURE / SKELETON / ANIMATION
    uint32_t bones;             // SKELETON / MESH / ANIMATION: bones in a chain ("Root", "B1", ...)
    uint32_t extra_bones;       // ANIMATION: tracks of bones the Rivora lacks ("X0", ...)
    uint32_t frames;            // ANIMATION
    uint32_t quads;             // MESH / UV: a strip of quads
    float uv_shift;             // UV / MESH: the UVs moved
    float move;                 // positions / pose offset (a change)
    const char* name;           // the item's name
    const char* tex_name;       // MATERIAL: its base color texture ("" none)
    float turn;                 // the armature's node turned (radians about Z) and moved (m)
} TlinkTestBlob;
bool tlink_test_make_blob(const TlinkTestBlob* b, const char* path);
bool tlink_apply_test_run(const char* temp_project_disk, char* report, size_t cap);
