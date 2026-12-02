// (2026-12-02, LINK Rivora <-> Tlender, stage R1) What tlink_proto.c offers BEYOND the contract's tlink.h: pure helpers (no
// sockets, no threads, no GPU, no globals) that the network module (R2), the store / apply (R3) and the test use. The
// Tlender does not need this file: it is the Rivora's glue around the wire of tlink.h.
// Ownership: every buffer is the caller's; the only allocations are the TlinkStore block (worker) and tlink_hmac's rare
// fallback for a message longer than its stack buffer (never in the handshake).
#pragma once
#include "tlink.h"

// --- Frames and handshake messages ---
// The header of a frame to send (magic filled). Returns it by value.
TlinkFrame tlink_frame_make(uint16_t type, uint16_t flags, uint32_t request, uint32_t size);
// A payload size is acceptable for that message type: the fixed ones exactly, the empty ones 0, the variable ones at
// least their head. False: PROTO.
bool tlink_payload_size_ok(uint16_t type, uint32_t size);
// A message that may be split with TLINK_FRAME_MORE (LIST, CHANGED, DIFF, PULL).
bool tlink_msg_may_continue(uint16_t type);
// HELLO checked field by field and copied out: size == sizeof, texts NUL-terminated and valid, proto_min <= proto_max,
// accept inside TLINK_KINDS_ALL, max_blob > 0 (clamped to TLINK_MAX_BLOB_HARD), app known. false: *err PROTO.
bool tlink_hello_check(const void* payload, size_t n, TlinkHello* out, TlinkErr* err);
// The version both speak: min(a_max, b_max) when >= both mins and <= TLINK_PROTO_VERSION's range; else VERSION.
bool tlink_negotiate(uint32_t peer_max, uint32_t peer_min, uint32_t* proto, TlinkErr* err);
bool tlink_challenge_check(const void* payload, size_t n, TlinkChallenge* out, TlinkErr* err);
bool tlink_auth_check(const void* payload, size_t n, TlinkAuth* out, TlinkErr* err);
// A public key that is all zero or a low-order point is refused by tlink_x25519_shared; this also refuses an all-zero
// peer public key before any work.
bool tlink_pub_plausible(const uint8_t pub[32]);
// PAIR_NEW: the commitment HELLO carried equals tlink_commitment(client_pub, cn) (constant time).
bool tlink_commitment_ok(const uint8_t commit[32], const uint8_t client_pub[32], const uint8_t cn[32]);
// Messages built (every unused byte zero, text cut and terminated).
void tlink_error_make(TlinkError* e, TlinkErr code, bool fatal, const char* detail);
void tlink_result_make(TlinkResult* r, TlinkErr code, TlinkState state, const uint8_t content_hash[32], const char* detail);
const char* tlink_err_name(TlinkErr code); // "PROTO", "AUTH"... (logs; the UI has its own TR() text)

// A SEND_BEGIN acceptable to the RECEIVER whose limit is receiver_max_blob: kind 1..6 and not SKELETON from the
// Tlender's side is the caller's choice; here only what is wrong on the wire: total <= max (TOO_BIG), name valid
// (BAD_NAME), format and ext coherent (RASSET: "rasset"; IMAGE: png jpg tga exr hdr; else BAD_FORMAT), flags known,
// batch != 0, colorspace <= 1, udim 0 or 1001..1999, blob_hash set. *err filled.
bool tlink_send_begin_check(const TlinkSendBegin* b, uint64_t receiver_max_blob, TlinkErr* err);
// A relative path inside a model folder ("Animations/Walk.ranim"): no "..", no ".", no absolute path, no drive letter,
// no backslash, no ':' , no empty segment, no control chars, no segment ending in dot or space, no Windows reserved name,
// every segment a valid name. False: BAD_PATH.
bool tlink_rel_path_ok(const char* rel);
// The blob of a RASSET: the 8-byte magic "RASSET\0\0" and version 1, flags bit 0 (PARTIAL) set, axes 0 and
// meters_per_unit 1 (the wire's promise), source in 1..2. n >= header. False: BAD_FORMAT, why in err text.
bool tlink_rasset_partial_header_ok(const void* head, size_t n, char* err, size_t cap);

// --- Ids ---
bool tlink_random_id64(uint64_t* out);          // random, never 0
bool tlink_random_uuid(uint8_t out[16]);        // RFC 4122 v4
// SHA-256 of a whole file (re_sha256_file) and of a memory block (re_sha256): the per-item hash helpers.
bool tlink_hash_file(const char* path_utf8, uint8_t out[32]);
bool tlink_hash_bytes(const void* data, size_t n, uint8_t out[32]);
bool tlink_hash_is_zero(const uint8_t h[32]);

// --- The manifest (store) beyond load / save / free ---
// A fresh empty store (version TLINK_STORE_VERSION, magic, uuid, strings with the "" at 0). Allocates the block.
bool tlink_store_init(TlinkStore* st, const uint8_t uuid[16]);
// Copies a string in (deduplicated against nothing: the caller adds what it needs); returns its offset, 0 for "" or on
// failure (no memory / too long; then *ok false when ok is not NULL).
uint32_t tlink_store_str(TlinkStore* st, const char* s, bool* ok);
// An entry added (strings copied); returns its index or -1. The pointers of the store may move: re-read them.
int tlink_store_add(TlinkStore* st, uint64_t item_id, uint32_t kind, const char* tl_name, const char* asset, uint32_t flags,
                    const uint8_t base_src[32], const uint8_t base_local[32], uint64_t synced_unix);
// Finds the entry of an item: by item_id when != 0 (and the kind), else by kind + tl_name (the match by name that the
// first link of an old model uses). -1 none.
int tlink_store_find(const TlinkStore* st, uint32_t kind, uint64_t item_id, const char* tl_name);
const char* tlink_store_string(const TlinkStore* st, uint32_t off); // "" when 0 / out of range

// The state of one Tlender item against its store entry and the Rivora's side. e: NULL = no entry (never synced).
// rv_exists / rv_hash / rv_dirty: the Rivora's asset (rv_dirty: the editor holds unsaved edits: counts as changed).
// Context: the settings and the peer's limits. Writes *reason. SUPERSEDED entries come out SAME with that reason.
typedef struct TlinkClassifyCtx {
    uint32_t accept_in;       // kinds taken from the Tlender (settings)
    uint32_t offer_out;       // kinds sent to the Tlender (settings AND HELLO.accept)
    uint64_t rv_max_blob;     // the Rivora's receive limit (CHALLENGE.max_blob)
    uint32_t hello_flags;     // TLINK_HELLO_*
} TlinkClassifyCtx;
TlinkState tlink_classify_item(const TlinkItem* it, const TlinkStoreEntry* e, bool rv_exists, const uint8_t* rv_hash,
                               bool rv_dirty, const char* name_utf8, const TlinkClassifyCtx* cx, TlinkReason* reason);
// An entry the Tlender no longer lists: its Rivora side state (ONLY_RV, or SAME-ish when the asset is gone too: -1).
// The Rivora's own change test: local hash against base_local.
bool tlink_rv_changed(const TlinkStoreEntry* e, const uint8_t rv_hash[32], bool rv_dirty);

// --- The model's verdict (first send / already exists / adopt?) ---
// known: what tlink_scan_models found under the root (a plain folder without a store may be listed with a zero uuid and
// its folder name in model_name). ignored: the person chose "do not link" this session. The verdict, and in *index the
// known entry it matched (uuid match, or the candidate to adopt), -1 none.
//   uuid matches (non zero)            -> KNOWN
//   else same file_uid (non zero), or same model name / file name (case-insensitive, file name only when non-empty)
//                                      -> ADOPT_ASK
//   else                               -> NEW
TlinkVerdict tlink_model_verdict(const uint8_t uuid[16], const char* model_name, const char* file_name,
                                 const uint8_t file_uid[16], const TlinkKnownModel* known, uint32_t n, bool ignored,
                                 int* index);
// A folder name not taken: base, else "<base>_2", "_3"... (exists(user, name) tells). False: out too small.
bool tlink_folder_unique(const char* base, bool (*exists)(void* user, const char* name), void* user, char* out, size_t cap);
