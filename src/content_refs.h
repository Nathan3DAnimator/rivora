// (2026-11-26, Q23-9) The Content Browser's references and conveniences (content_refs.c, notas-dev/content-browser.md
// "Referências, Duplicar, Migrar, Reimportar"):
//  - an index of who uses whom, read from the assets' own files (a "/Content/..." path, or an asset's name as the
//    Blueprints, the animations and the levels name them), with the hidden files beside each asset (".<file>.mat",
//    ".<file>.rtex") counted as its own; built on a worker when the Content changed;
//  - the Reference Viewer (Unreal's: who uses it on the left, what it uses on the right) and Find References;
//  - Duplicate (a copy beside it, a Blueprint renamed inside), Migrate (an asset and everything it uses into another
//    project's Content, at the same paths);
//  - each import's source kept (".<file>.rsrc" beside a copied texture, ".import.rsrc" in a converted model's folder)
//    for Reimport (Static Mesh, texture, material, sound, Skeletal Mesh) and the optional Auto Reimport when it changes.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// --- the index ---
bool refs_build_now(const char* content_dir, double* ms); // synchronous (the tests', Migrate's); false: no folder
void refs_request(void);                  // rebuilt on a worker if the Content changed since (content_mark_dirty)
bool refs_ready(void);                    // an index of the current Content
int refs_asset_count(void);
int refs_edge_count(void);
// what it uses / what uses it ("/Content/..." paths, valid until the next index); the count
int refs_dependencies(const char* vpath, const char** out, int cap);
int refs_referencers(const char* vpath, const char** out, int cap);
// it and everything it uses, all the way down (Migrate's list); the count
int refs_closure(const char* vpath, const char** out, int cap);

// --- the Reference Viewer (drawn each frame by content_import_options' caller) ---
void refs_viewer_open(const char* vpath);
void refs_viewer_draw(void);

// --- Duplicate, Migrate ---
// a copy beside it: "<name>_Copy" (then _Copy2...), its hidden files too, a Blueprint's name inside; out: its path
bool content_duplicate(const char* vpath, char* out, size_t cap);
// it and its dependencies into dst_content (another project's Content folder) at the same paths; existing files kept
// unless overwrite. The number of files copied (-1: none could be), msg says what happened
int content_migrate(const char* vpath, const char* dst_content, bool overwrite, char* msg, size_t mcap);

// --- sources and Reimport ---
void content_source_record(const char* owner_abs, const char* src, bool folder); // an import's source (owner: the file or the folder)
bool content_source_of(const char* vpath, char* src, size_t cap, bool* folder_owner, char* owner_vpath, size_t ocap);
// Reimport, every kind: a texture copied again (its materials baked again), a model's / a sound's importer run again
// into its folder (its meshes, materials and sounds written again). False when it has no source and none was picked
bool content_reimport_any(const char* vpath, bool ask);
void content_set_auto_reimport(bool on);
bool content_auto_reimport(void);
void content_refs_poll(void); // each frame: the index's rebuild, the Auto Reimport's check (one source a frame)
int content_refs_selftest(const char* scratch_dir); // --content-refs-test: failures (ctest content_refs)
