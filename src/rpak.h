// The packaged game's content files (B15a + C2; notas-dev/jogo.md "Pacote único"): Content.rpak next to the game's
// executable (and mods' / plugins' packs) hold every file of a folder, found by a sorted index. Mounted, the platform's
// file calls (re_fopen to read, re_map_file, re_file_stat, re_dir_walk) answer for the paths under its root from the
// pack, as if the files were there (the same path as loose files: the VFS); the rest go to the disk as before.
//
// Versions (the reader opens both; the writer writes only the newest):
//   v1 (0.52): 48-byte header, files deflated whole, FNV-1a 64 of the index and of ALL the data checked at mount.
//   v2 (C2):   RpakHeader below, files cut in chunks of 1 << chunk_log2 raw bytes, each one a zstd frame / deflate /
//              stored, SHA-256 of each chunk's stored bytes in the chunk table; SHA-256 of the meta (entries + chunks +
//              names, one contiguous region) in the header; ECDSA P-256 (re_crypto.h, the updater's scheme) over the
//              SHA-256 of header bytes [0, RPAK_SIGNED_BYTES). Mount checks only header + meta + signature (O(index));
//              a chunk's hash is checked the first time it is read (a changed data byte: that read fails).
// Ownership: the module owns every mount (one calloc'd RpakMount + its verified-bitset, freed by rpak_unmount /
// rpak_unmount_all); the mapped file belongs to the mount. Readers' buffers belong to the caller.
// Threads: mount/unmount on the main thread, only when no read is in flight (boot, before the job system loads assets;
// exit, after it is idle). Lookups and reads from any thread at once (read-only state + atomic verified bits); a
// RpakReader is one thread's (never shared).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define RPAK_MAGIC 0x4B415052u // "RPAK"
#define RPAK_VERSION 2u        // the writer's; the reader takes 1..RPAK_VERSION
#define RPAK_PUB_LEN 64        // == RE_P256_PUB_LEN (re_crypto.h; asserted in rpak.c)
#define RPAK_SIG_LEN 64        // == RE_P256_SIG_LEN
#define RPAK_MAX_MOUNTS 16     // Content + mods + plugins' packs
#define RPAK_MAX_TRUST_KEYS 4  // the dev's keys of trust in the game's executable
#define RPAK_CHUNK_LOG2_DEFAULT 18u // 256 KiB raw per chunk (12..22 accepted)

// --- On disk (v2), little endian, read in place from the mapping (offsets 8-aligned by the writer) ---
enum { RPAK_HF_SIGNED = 1u << 0 };
enum { RPAK_CODEC_STORE = 0, RPAK_CODEC_DEFLATE = 1, RPAK_CODEC_ZSTD = 2 };
typedef struct RpakHeader {
    uint32_t magic, version, flags, entry_count; // flags: RPAK_HF_
    uint32_t chunk_log2, chunk_count;
    uint64_t entries_off;  // RpakEntry[entry_count]; meta region = [entries_off, names_off + names_bytes)
    uint64_t chunks_off;   // RpakChunk[chunk_count], right after the entries
    uint64_t names_off, names_bytes; // UTF-8 paths ('/', relative to the packed folder), not 0-terminated
    uint64_t data_off, data_bytes;   // the chunks' stored bytes
    uint8_t meta_sha256[32];         // SHA-256 of the meta region
    uint8_t key_id[8];               // (signed) first 8 bytes of SHA-256(the public key): which trusted key to try
    uint8_t sig[RPAK_SIG_LEN];       // (signed) P-256 r||s over SHA-256(header bytes [0, RPAK_SIGNED_BYTES))
    uint8_t reserved[16];            // 0
} RpakHeader;
#define RPAK_SIGNED_BYTES 104u // magic .. meta_sha256 (key_id, sig, reserved outside)
_Static_assert(sizeof(RpakHeader) == 192, "rpak v2 header is 192 bytes");
_Static_assert(offsetof(RpakHeader, meta_sha256) == 72 && offsetof(RpakHeader, key_id) == RPAK_SIGNED_BYTES, "rpak header");
_Static_assert(offsetof(RpakHeader, sig) == 112, "rpak header sig");

typedef struct RpakEntry { // sorted by path, ASCII case-insensitive (the binary search)
    uint32_t name_off;     // into the names region
    uint16_t name_len, flags; // flags: 0 (reserved)
    uint32_t first_chunk, chunk_count; // 0 chunks: an empty file
    uint64_t size;         // raw bytes
} RpakEntry;
_Static_assert(sizeof(RpakEntry) == 24, "rpak entry");

typedef struct RpakChunk {
    uint64_t off;          // from the file's start
    uint32_t stored, raw;  // raw == 1 << chunk_log2 except an entry's last chunk
    uint32_t codec, reserved; // RPAK_CODEC_
    uint8_t sha256[32];    // of the stored bytes
} RpakChunk;
_Static_assert(sizeof(RpakChunk) == 56 && offsetof(RpakChunk, sha256) == 24, "rpak chunk");

// --- Signature policy and keys of trust ---
typedef enum RpakSigPolicy {
    RPAK_SIG_DEV = 0,      // anything mounts; a bad / missing signature only warns (Development, the editor's tests)
    RPAK_SIG_OPTIONAL = 1, // unsigned (and v1) mounts; signed with a bad / unknown key: refused
    RPAK_SIG_REQUIRED = 2, // only signed by a trusted key (v1 and unsigned refused)
} RpakSigPolicy;

// Embedded in the game's executable (rpak.c defines it, volatile so LTO keeps it; re_core is linked into the game); Package Game patches the copy in
// the package (found by magic, must be unique in the file) with Project Settings' keys and policies. Public keys only.
// Owner: static storage of the executable; never freed. Read once at boot (main thread).
#define RPAK_TRUST_MAGIC "RIVORA-PAKTRUST" // 15 chars + 0
typedef struct RpakTrust {
    char magic[16];
    uint32_t version;         // 1
    uint32_t content_policy;  // RpakSigPolicy for Content.rpak
    uint32_t mods_policy;     // RpakSigPolicy for Mods/*.rpak and plugins' packs
    uint32_t key_count;       // 0..RPAK_MAX_TRUST_KEYS
    uint8_t keys[RPAK_MAX_TRUST_KEYS][RPAK_PUB_LEN]; // X||Y big-endian (re_crypto.h)
} RpakTrust;
_Static_assert(sizeof(RpakTrust) == 32 + RPAK_MAX_TRUST_KEYS * RPAK_PUB_LEN, "rpak trust block");

// Finds the block in an executable file's bytes and writes trust into it (Package Game, on its worker; false: no / two
// magics). The file is the caller's; no allocation kept.
bool rpak_trust_patch(const char* exe_path, const RpakTrust* trust);
// (C2 addition) The public key of the signing key file (key_path; NULL: env REALENGINE_PAK_KEY): Package Game adds it to the
// executable's keys of trust. The private key is read into a stack buffer and zeroed. False: none given or unreadable.
bool rpak_key_public(const char* key_path, uint8_t pub[RPAK_PUB_LEN]);

// --- Writing (editor's Package Game worker, the rivora_pak tool; never in a frame) ---
typedef struct RpakBuildOptions {
    uint32_t codec;           // RPAK_CODEC_ZSTD (default; DEFLATE when built without zstd, STORE: none)
    int level;                // zstd 1..19 (0: 9); deflate ignores
    uint32_t chunk_log2;      // 0: RPAK_CHUNK_LOG2_DEFAULT
    uint32_t min_saving_pct;  // a chunk is stored when compressing saves less (0: 10)
    const char* store_exts;   // ";"-separated extensions never compressed (".png;.ogg;.ktx2;.mp4"); NULL: that default
    const char* include_exts; // ";"-separated, only these packed; NULL: every file
    const char* key_path;     // private key file (realengine_updater --keygen's); NULL: env REALENGINE_PAK_KEY; neither:
                              // unsigned. The key is read into a stack buffer, used, zeroed; never written anywhere.
    bool (*cancel)(void* user); void* user; // polled per chunk (async card's Cancel)
} RpakBuildOptions;          // the caller's (stack); NULL options = the defaults
typedef struct RpakStats { uint32_t files, chunks; uint64_t raw, packed; double ms; bool signed_; } RpakStats;

// Every file under dir (recursively) into out (v2; paths relative to dir, '/'); writes out.tmp then renames (a failed
// pack never leaves a half file). Allocations: the walk's list and one compress buffer, freed before returning.
bool rpak_build(const char* dir, const char* out, const RpakBuildOptions* opt, RpakStats* st);
bool rpak_write_dir(const char* dir, const char* out, RpakStats* st); // (B15a) = rpak_build(dir, out, NULL, st)

// --- Mounting ---
typedef struct RpakMount RpakMount; // the module's (calloc at mount, freed at unmount)
typedef struct RpakOpenInfo { uint32_t version, files; bool signed_, trusted, verified_all; double ms; } RpakOpenInfo;
// pack answers for the paths under root; a later mount wins over an earlier one for the same path (mods over Content).
// trust NULL: the executable's embedded block; verify_all: every chunk hashed now (the tool's verify, the tests).
// NULL: not a pack, refused by the policy, a v2 meta/signature or v1 hash that fails, or RPAK_MAX_MOUNTS reached.
RpakMount* rpak_mount_ex(const char* pack, const char* root, RpakSigPolicy policy, const RpakTrust* trust, bool verify_all,
                         RpakOpenInfo* info);
bool rpak_mount(const char* pack, const char* root); // (B15a) = rpak_mount_ex(.., the embedded content_policy, NULL, false)
void rpak_unmount(RpakMount* m);
void rpak_unmount_all(void);
bool rpak_mounted(void);
const RpakTrust* rpak_embedded_trust(void); // the executable's block (all zero keys in the editor)

// --- The platform's file calls (platform_files.c, platform_win32.c): every mount, newest first ---
bool rpak_has(const char* path, uint64_t* size, bool* is_dir);
// malloc'd, the caller frees; NULL: not in a pack, or a chunk failed its hash ("aviso: pacote alterado" logged once).
// Load time only (asset workers), never in a frame: frames use rpak_read_into with a RpakReader.
uint8_t* rpak_read(const char* path, uint64_t* size);
// A stored entry (every chunk STORE) checked and contiguous: its bytes in the mapping, no copy (valid until unmount).
bool rpak_view(const char* path, const uint8_t** data, uint64_t* size);
struct ReDirEntry;
bool rpak_walk(const char* dir, void (*fn)(void* user, const struct ReDirEntry* e), void* user); // folders by the index

// --- Reading without allocating (streaming: audio, textures' mips, the frame's loads) ---
// One thread's decompression context (zstd DCtx, ~160 KB). Created / destroyed outside the frame by the thread that
// uses it (job workers at their start); never shared between threads.
typedef struct RpakReader RpakReader;
RpakReader* rpak_reader_create(void);
void rpak_reader_destroy(RpakReader* r);
// [offset, offset + n) of a file into dst (the caller's: arena / staging); only the chunks covering it decoded, each
// hashed on its first read. Returns the bytes written (< n at the end of the file); -1: not in a pack / bad chunk.
int64_t rpak_read_into(RpakReader* r, const char* path, uint64_t offset, void* dst, uint64_t n);
