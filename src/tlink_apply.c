// (2026-12-02, LINK Rivora <-> Tlender, stage R3) Receiving (tlink.h PART 2): a blob is staged on the worker into
// "<final>.tlink-new" files inside the model's folder (the conflict rules here, the conversion in tlink_rasset.inc), and
// the main thread commits it: the replaced file moved to the backup, the temp renamed into place. Nothing is deleted, no
// asset of the person's is replaced without their choice, nothing is written outside the model folder. No GPU.
#include "tlink_core.h"

#include "platform.h"
#include "platform_files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <errno.h>
#include <unistd.h>
#endif

// The file's bytes on the disk (worker)
static bool flush_file(const char* disk) {
#ifdef _WIN32
    wchar_t w[TLINK_PATH_MAX];
    if (!MultiByteToWideChar(CP_UTF8, 0, disk, -1, w, TLINK_PATH_MAX)) return false;
    for (int attempt = 0; attempt < 40; attempt++) {
        HANDLE h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            bool ok = FlushFileBuffers(h) != 0;
            CloseHandle(h);
            return ok;
        }
        if (GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_ACCESS_DENIED) return false;
        Sleep(5);
    }
    return false;
#else
    FILE* f = re_fopen(disk, "rb+");
    if (!f) return false;
    bool ok = fsync(fileno(f)) == 0;
    fclose(f);
    return ok;
#endif
}

// An atomic rename over dst without write-through and without waiting (main thread). OK, BUSY (held by another program:
// try again later) or IO
static TlinkErr rename_now(const char* src, const char* dst) {
#ifdef _WIN32
    wchar_t a[TLINK_PATH_MAX], b[TLINK_PATH_MAX];
    if (!MultiByteToWideChar(CP_UTF8, 0, src, -1, a, TLINK_PATH_MAX) || !MultiByteToWideChar(CP_UTF8, 0, dst, -1, b, TLINK_PATH_MAX))
        return TLINK_ERR_IO;
    if (MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING)) return TLINK_OK;
    DWORD e = GetLastError();
    return e == ERROR_ACCESS_DENIED || e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION ? TLINK_ERR_BUSY : TLINK_ERR_IO;
#else
    return rename(src, dst) == 0 ? TLINK_OK : errno == EBUSY ? TLINK_ERR_BUSY : TLINK_ERR_IO;
#endif
}

TlinkErr tlink_commit_one(const TlinkStaged* f) { return rename_now(f->temp_disk, f->final_disk); }

// "<backup>/<final relative to the model folder>"
static bool backup_path(const char* backup_dir_disk, const char* final_disk, char* dst, size_t cap) {
    const char* at = strstr(backup_dir_disk, "/.tlink/backup/");
    size_t model_len = at ? (size_t)(at - backup_dir_disk) : 0;
    const char* rel = model_len && !strncmp(final_disk, backup_dir_disk, model_len) ? final_disk + model_len + 1 : NULL;
    if (!rel) {
        rel = strrchr(final_disk, '/');
        rel = rel ? rel + 1 : final_disk;
    }
    return (size_t)snprintf(dst, cap, "%s/%s", backup_dir_disk, rel) < cap;
}

bool tlink_commit_prepare(const TlinkStageResult* r, const char* backup_dir_disk, char* err, size_t cap) {
    for (uint32_t i = 0; i < r->count && i < TLINK_STAGE_MAX_FILES; i++) {
        const TlinkStaged* f = &r->files[i];
        if (!flush_file(f->temp_disk)) return snprintf(err, cap, "a new file could not be written to the disk"), false;
        if (!backup_dir_disk || !tlink_file_exists(f->final_disk)) continue;
        char dst[TLINK_PATH_MAX], dir[TLINK_PATH_MAX];
        if (!backup_path(backup_dir_disk, f->final_disk, dst, sizeof dst)) return snprintf(err, cap, "the backup's path is too long"), false;
        snprintf(dir, sizeof dir, "%s", dst);
        char* sl = strrchr(dir, '/');
        if (sl) *sl = 0;
        re_remove_file(dst);
        if (!re_make_dirs(dir) || !re_copy_file(f->final_disk, dst) || !flush_file(dst))
            return snprintf(err, cap, "the old file could not be copied to the backup"), false;
    }
    return true;
}

TlinkStaged* tlink_stage_add(TlinkStageResult* out, const char* content_disk, const char* folder_vpath, const char* final_disk,
                             const char* vpath) {
    char folder[TLINK_PATH_MAX], dir[TLINK_PATH_MAX];
    if (out->count >= TLINK_STAGE_MAX_FILES || !tlink_disk_of(content_disk, folder_vpath, folder, sizeof folder)) return NULL;
    TlinkStaged* f = &out->files[out->count];
    memset(f, 0, sizeof *f);
    if (snprintf(f->final_disk, sizeof f->final_disk, "%s", final_disk) >= (int)sizeof f->final_disk ||
        snprintf(f->temp_disk, sizeof f->temp_disk, "%s.tlink-new", final_disk) >= (int)sizeof f->temp_disk)
        return NULL;
    snprintf(f->vpath, sizeof f->vpath, "%s", vpath ? vpath : "");
    snprintf(dir, sizeof dir, "%s", f->final_disk);
    char* sl = strrchr(dir, '/');
    if (!sl) return NULL;
    *sl = 0;
    char rig[TLINK_PATH_MAX + 8];
    snprintf(rig, sizeof rig, "%s/Rig/", folder);
    if (!strncmp(f->final_disk, rig, strlen(rig))) return NULL; // (Rig/ is the person's: never written)
    if (!tlink_path_inside(folder, f->final_disk) || !re_make_dirs(dir) || !tlink_path_inside(folder, f->temp_disk)) return NULL;
    f->replaces = tlink_file_exists(f->final_disk);
    out->count++;
    return f;
}

static void drop_temps(TlinkStageResult* out) {
    for (uint32_t i = 0; i < out->count; i++) re_remove_file(out->files[i].temp_disk);
    out->count = 0;
}

static TlinkErr refuse(TlinkStageResult* out, TlinkErr e, const char* detail) {
    out->err = e;
    snprintf(out->detail, sizeof out->detail, "%s", detail);
    return e;
}

static bool ends_with(const char* s, const char* tail) {
    size_t n = strlen(s), t = strlen(tail);
    return n >= t && !strcmp(s + n - t, tail);
}

// The mesh entry a UV / SKELETON item lives in (-1: none)
static int mesh_entry_of(const TlinkStore* st, const TlinkSendBegin* b, bool need_skin) {
    int by_name = -1, only = -1, count = 0;
    for (uint32_t i = 0; i < st->head.entry_count; i++) {
        const TlinkStoreEntry* e = &st->entries[i];
        const char* asset = tlink_store_string(st, e->asset);
        if (e->kind != TLINK_KIND_MESH || !*asset || (e->flags & (TLINK_ENTRY_BESIDE | TLINK_ENTRY_SUPERSEDED))) continue;
        if (need_skin && !ends_with(asset, ".rskm")) continue;
        if (b->kind == TLINK_KIND_UV && e->item_id && tlink_uv_item_id(e->item_id) == b->item_id) return (int)i;
        if (by_name < 0 && !strcmp(tlink_store_string(st, e->tl_name), b->name)) by_name = (int)i;
        only = (int)i, count++;
    }
    if (by_name >= 0) return by_name;
    if (b->kind == TLINK_KIND_SKELETON) return only;
    return count == 1 ? only : -1;
}

// "<folder>/<Sub>/<stem>.<ext>" free of files: the stem, "<stem>_2"... (a mesh: neither .rmesh nor .rskm)
static bool free_vpath(const char* content, const char* vpath, char* out, size_t cap) {
    char stem[512], ext[16];
    snprintf(stem, sizeof stem, "%s", vpath);
    char* dot = strrchr(stem, '.');
    if (!dot) return false;
    snprintf(ext, sizeof ext, "%s", dot + 1);
    *dot = 0;
    bool mesh = !strcmp(ext, "rmesh") || !strcmp(ext, "rskm");
    for (int k = 1; k < 1000; k++) {
        char v[560], d[TLINK_PATH_MAX], o[560], od[TLINK_PATH_MAX];
        if (k == 1) snprintf(v, sizeof v, "%s.%s", stem, ext);
        else snprintf(v, sizeof v, "%s_%d.%s", stem, k, ext);
        if (!tlink_disk_of(content, v, d, sizeof d)) return false;
        bool taken = tlink_file_exists(d);
        if (mesh && !taken) {
            snprintf(o, sizeof o, "%.*s%s", (int)(strlen(v) - strlen(ext)), v, !strcmp(ext, "rmesh") ? "rskm" : "rmesh");
            taken = tlink_disk_of(content, o, od, sizeof od) && tlink_file_exists(od);
        }
        if (!taken) return (size_t)snprintf(out, cap, "%s", v) < cap;
    }
    return false;
}

// Has the Rivora changed that entry's asset since the last sync (a missing asset: no)
static bool rv_changed_now(const char* content, const TlinkStore* st, const TlinkStoreEntry* e, const TlinkSettings* set) {
    const char* asset = tlink_store_string(st, e->asset);
    char d[TLINK_PATH_MAX];
    if (!*asset || !tlink_disk_of(content, asset, d, sizeof d) || !tlink_file_exists(d)) return false;
    uint8_t h[32];
    bool ok = tlink_local_hash(content, asset, e->kind, set->keep_notifies, h);
    return tlink_rv_changed(e, ok ? h : NULL, false);
}

TlinkErr tlink_stage_blob(const TlinkStageReq* rq, TlinkStageResult* out) {
    memset(out, 0, sizeof *out);
    const TlinkSendBegin* b = rq->begin;
    const TlinkSettings* set = rq->settings;
    memcpy(out->content_hash, b->content_hash, 32);
    if (b->kind < TLINK_KIND_MESH || b->kind >= TLINK_KIND_COUNT) return refuse(out, TLINK_ERR_BAD_FORMAT, "unknown kind");
    if (!(set->accept_in & TLINK_KIND_BIT(b->kind))) return refuse(out, TLINK_ERR_KIND_REFUSED, "this kind is switched off");
    if (!tlink_name_valid(b->name, sizeof b->name)) return refuse(out, TLINK_ERR_BAD_NAME, "the item's name");
    if (b->kind != TLINK_KIND_TEXTURE && b->format != TLINK_FMT_RASSET) return refuse(out, TLINK_ERR_BAD_FORMAT, "this kind comes as a .rasset");
    char folder[TLINK_PATH_MAX], man[TLINK_PATH_MAX], err[128];
    if (!tlink_disk_of(rq->content_disk, rq->folder_vpath, folder, sizeof folder) || !tlink_rel_path_ok(rq->folder_vpath + 1) ||
        !tlink_path_inside(rq->content_disk, folder))
        return refuse(out, TLINK_ERR_BAD_PATH, "the model folder is outside the project");
    if (!tlink_folder_make(rq->content_disk, rq->folder_vpath)) return refuse(out, TLINK_ERR_IO, "the model folder cannot be made");
    TlinkStore st;
    if (!tlink_manifest_disk(rq->content_disk, rq->folder_vpath, man, sizeof man)) return refuse(out, TLINK_ERR_BAD_PATH, "path too long");
    if (tlink_file_exists(man)) {
        if (!tlink_store_load(man, &st, err, sizeof err)) return refuse(out, TLINK_ERR_IO, err);
    } else if (!tlink_store_init(&st, b->model)) return refuse(out, TLINK_ERR_NO_MEMORY, "no memory");

    uint32_t resolve = rq->resolve != TLINK_RESOLVE_ASK ? rq->resolve : set->conflict;
    if (b->flags & TLINK_SEND_KEEP_BOTH) resolve = TLINK_RESOLVE_KEEP_BOTH;
    const TlinkStoreEntry* entry = rq->entry;
    if (entry && (entry->flags & TLINK_ENTRY_SUPERSEDED)) entry = NULL;
    TlinkErr res = TLINK_OK;
    char asset[560] = "", disk[TLINK_PATH_MAX], name[80];
    bool beside = false;
    const TlinkStoreEntry* mesh = NULL;
    if (b->kind == TLINK_KIND_UV || b->kind == TLINK_KIND_SKELETON) {
        int mi = mesh_entry_of(&st, b, b->kind == TLINK_KIND_SKELETON);
        if (mi < 0) {
            res = refuse(out, TLINK_ERR_INCOMPATIBLE, "send the Mesh first: this lives in the mesh's asset");
            goto done;
        }
        mesh = &st.entries[mi];
        snprintf(asset, sizeof asset, "%s", tlink_store_string(&st, mesh->asset));
    } else if (entry && *tlink_store_string(&st, entry->asset)) {
        snprintf(asset, sizeof asset, "%s", tlink_store_string(&st, entry->asset));
    } else {
        char want[560];
        if (!tlink_item_file_name(b->name, b->kind, set, name, sizeof name) ||
            !tlink_asset_vpath(rq->folder_vpath, b->kind, name, false,
                               b->kind == TLINK_KIND_TEXTURE && b->format == TLINK_FMT_IMAGE ? b->ext : NULL, want, sizeof want) ||
            !free_vpath(rq->content_disk, want, asset, sizeof asset)) {
            res = refuse(out, TLINK_ERR_BAD_NAME, "the name cannot become a file name");
            goto done;
        }
        entry = NULL;
    }
    // never over an asset of the person's without their choice
    if (!tlink_disk_of(rq->content_disk, asset, disk, sizeof disk) || !tlink_rel_path_ok(asset + 1) || !tlink_path_inside(folder, disk)) {
        res = refuse(out, TLINK_ERR_BAD_PATH, "the asset is outside the model folder");
        goto done;
    }
    if (tlink_file_exists(disk)) {
        bool locked = entry && (entry->flags & TLINK_ENTRY_LOCKED);
        bool changed = entry ? rv_changed_now(rq->content_disk, &st, entry, set) : false;
        // (UVs are rebuilt on the geometry last received: a mesh edited here counts too)
        if (b->kind == TLINK_KIND_UV && mesh) changed = changed || rv_changed_now(rq->content_disk, &st, mesh, set);
        if (resolve == TLINK_RESOLVE_KEEP_BOTH) {
            char want[600], *dot = strrchr(asset, '.');
            if (!dot) {
                res = refuse(out, TLINK_ERR_BAD_PATH, "asset without extension");
                goto done;
            }
            snprintf(want, sizeof want, "%.*s_tlender%s", (int)(dot - asset), asset, dot);
            if (!free_vpath(rq->content_disk, want, asset, sizeof asset)) {
                res = refuse(out, TLINK_ERR_IO, "no free name beside");
                goto done;
            }
            beside = true;
        } else if (resolve != TLINK_RESOLVE_TAKE_THEIRS && (locked || changed || resolve == TLINK_RESOLVE_KEEP_MINE || resolve == TLINK_RESOLVE_LOCK)) {
            res = refuse(out, TLINK_ERR_CONFLICT, locked ? "locked: the Rivora keeps its own" : "changed in the Rivora too: choose which one stays");
            goto done;
        }
    }
    TlinkConvert c = { rq->content_disk, rq->folder_vpath, rq->blob_disk, b, set, &st, entry, asset, beside };
    res = tlink_convert(&c, out);
    memcpy(out->content_hash, b->content_hash, 32);
    if (res != TLINK_OK) {
        out->err = res;
        drop_temps(out);
        goto done;
    }
    // the new content's local hash, from the temps (the worker computes the siblings' after the commit)
    if (b->kind == TLINK_KIND_ANIMATION || b->kind == TLINK_KIND_MATERIAL || b->kind == TLINK_KIND_TEXTURE) {
        for (uint32_t i = 0; i < out->count; i++) {
            char v[600];
            snprintf(v, sizeof v, "%s.tlink-new", out->files[i].vpath);
            if (out->files[i].vpath[0]) tlink_local_hash(rq->content_disk, v, b->kind, set->keep_notifies, out->files[i].local_hash);
        }
    }
done:
    tlink_store_free(&st);
    return res;
}

TlinkErr tlink_commit(const TlinkStageResult* r, const char* backup_dir_disk) {
    for (uint32_t i = 0; i < r->count && i < TLINK_STAGE_MAX_FILES; i++) {
        const TlinkStaged* f = &r->files[i];
        TlinkErr e = TLINK_OK;
        if (backup_dir_disk && tlink_file_exists(f->temp_disk) && tlink_file_exists(f->final_disk)) {
            char dst[TLINK_PATH_MAX], dir[TLINK_PATH_MAX];
            if (!backup_path(backup_dir_disk, f->final_disk, dst, sizeof dst)) e = TLINK_ERR_IO;
            else if (!tlink_file_exists(dst)) { // (not prepared by the worker: the old file MOVED, same volume)
                snprintf(dir, sizeof dir, "%s", dst);
                char* sl = strrchr(dir, '/');
                if (sl) *sl = 0;
                e = re_make_dirs(dir) ? rename_now(f->final_disk, dst) : TLINK_ERR_IO;
            }
        }
        if (e == TLINK_OK) e = rename_now(f->temp_disk, f->final_disk);
        if (e == TLINK_ERR_BUSY && i == 0) return e; // (nothing of this call replaced: the caller may try again)
        if (e != TLINK_OK) { // the files already moved stay (each is whole), the rest are removed
            for (uint32_t k = i; k < r->count && k < TLINK_STAGE_MAX_FILES; k++) re_remove_file(r->files[k].temp_disk);
            return TLINK_ERR_IO;
        }
    }
    return TLINK_OK;
}
