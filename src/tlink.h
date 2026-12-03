// (2026-12-02, the user: "LINK Rivora <-> Tlender", the link viewport) The live link between the Tlender and the Rivora,
// both open on the same machine: a Connect button on each side, a small window that lists per model what is the same and
// what differs (mesh, UV, materials, textures, skeleton, each animation), single items sent either way, closing the file
// in the Tlender closes the link, another file + Connect starts again (the Rivora decides "known model" or "first send").
// The whole protocol, the reasons and the Tlender's share: notas-dev/link-tlender.md.
//
// THIS FILE HAS TWO PARTS:
//   PART 1 (the wire): byte layout of every frame, message and record. The Tlender COPIES this part (as it does with
//          io_rasset.h, the other way): nothing in it depends on the Rivora. Little-endian, natural alignment, every
//          size locked by _Static_assert. Changing a record = TLINK_PROTO_VERSION + 1, and the old version still spoken
//          (HELLO carries min/max). Records only grow at their end within a version when the size is in the payload.
//   PART 2 (the Rivora): the link module (tlink*.c), its threads, its files in the project, its UI and its test.
//
// No GPU, no Vulkan here: nothing of this touches a frame's command buffers. The assets it writes are reloaded by the
// editor's existing paths (TlinkHost.assets_changed -> anim_mesh_reload / anim_reload_folder / render meshes reload...).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

// =====================================================================================================================
// PART 1 - THE WIRE (copied by the Tlender)
// =====================================================================================================================
// Transport: one TCP connection on 127.0.0.1 ONLY (the Rivora listens, bound to the loopback address, never 0.0.0.0;
// the Tlender connects). Never a LAN address, never a web service, nothing leaves the machine. A peer whose first 16
// bytes are not a valid TlinkFrame HELLO (an HTTP request from a browser, a port scanner) is closed at once.
// Threat model (notas-dev/link-tlender.md §2): ANOTHER LOCAL USER (another Windows account, a service) is in scope: it
// can take port 47871 on 127.0.0.1 before the Rivora listens. So no low-entropy secret is ever sent: the first pairing
// is an ephemeral X25519 exchange with a hash commitment and a 6-digit comparison code (SAS) that both windows show and
// the person confirms on each side; later connections use the 256-bit pair key, and the SERVER proves it first
// (CHALLENGE.server_mac) before the Tlender sends anything keyed. A process of the SAME user is out of scope (it can
// read that user's files and memory anyway). The pair keys live per user, DPAPI-protected (CryptProtectData), never in
// a project, a repository or a message.
// Platforms: PC only. Android (Tlender Mobile): the link is hidden (the Rivora editor is PC only; the wire is loopback).
#define TLINK_PROTO_VERSION 1u
#define TLINK_PROTO_MIN 1u
#define TLINK_DEFAULT_PORT 47871      // (Rivora MCP 47860, Tlender MCP 47823, mocap 39640/39641)
#define TLINK_MAGIC 0x4B4E4C54u       // bytes 'T' 'L' 'N' 'K' read as a little-endian u32
#define TLINK_MAX_FRAME (1u << 20)    // payload bytes per frame (1 MiB); larger control messages use TLINK_FRAME_MORE
#define TLINK_MAX_MESSAGE (16u << 20) // a control message reassembled (manifest, diff): 16 MiB
#define TLINK_MAX_BLOB_DEFAULT (1ull << 30) // an item's blob: 1 GiB default, settable up to TLINK_MAX_BLOB_HARD
#define TLINK_MAX_BLOB_HARD (4ull << 30)
#define TLINK_MAX_MODELS 4096u        // per manifest
#define TLINK_MAX_ITEMS 262144u       // per manifest (all models)
#define TLINK_NAME_MAX 256            // bytes of a name with its NUL (UTF-8, validated: no control chars)
#define TLINK_SAS_DIGITS 6            // the pairing's comparison number, shown "482 913" on both screens
#define TLINK_PAIR_TIMEOUT_S 60       // a new pairing must be confirmed on both sides within this
#define TLINK_NONE 0xFFFFFFFFu        // "no index" in u32 fields
// Counts are u32 everywhere (bones too: a skeleton may have up to 65535 bones, the skin's u16 index, ANIM_BONE_LIMIT;
// the wire never narrows a bone count or index below u32).

typedef enum TlinkMsg {
    TLINK_MSG_HELLO = 1,      // T->R  TlinkHello                      (first frame of the connection)
    TLINK_MSG_CHALLENGE = 2,  // R->T  TlinkChallenge
    TLINK_MSG_AUTH = 3,       // T->R  TlinkAuth
    TLINK_MSG_WELCOME = 4,    // R->T  TlinkWelcome                    (the link is up after this)
    TLINK_MSG_FILE_OPEN = 5,  // T->R  TlinkFileOpen                   (once, right after WELCOME)
    TLINK_MSG_FILE_CLOSED = 6,// T->R  (empty)                          the file closed: the link ends (BYE follows)
    TLINK_MSG_LIST_REQ = 7,   // either: (empty)                        "send me your manifest"
    TLINK_MSG_LIST = 8,       // either: TlinkListHead + models + items + strings (full manifest)
    TLINK_MSG_CHANGED = 9,    // either: same layout as LIST, flag TLINK_LIST_DELTA: only the items whose hash changed
    TLINK_MSG_DIFF = 10,      // R->T  TlinkDiffHead + models + rows + strings: the Rivora's verdict (both UIs show it)
    TLINK_MSG_PULL = 11,      // either: TlinkPullHead + TlinkRef[] + strings: "send me these items"
    TLINK_MSG_SEND_BEGIN = 12,// either: TlinkSendBegin                 an item's blob starts (frame.request = transfer id)
    TLINK_MSG_SEND_DATA = 13, // either: raw blob bytes, in order        (<= TLINK_MAX_FRAME each)
    TLINK_MSG_SEND_END = 14,  // either: (empty)                         the receiver checks size + blob_hash
    TLINK_MSG_PROGRESS = 15,  // receiver -> sender: TlinkProgress       (at most 10 per second per transfer)
    TLINK_MSG_RESULT = 16,    // receiver -> sender: TlinkResult         (applied, refused, conflict...)
    TLINK_MSG_CANCEL = 17,    // either: (empty)                         frame.request = the transfer or pull; 0 = all
    TLINK_MSG_ERROR = 18,     // either: TlinkError
    TLINK_MSG_PING = 19,      // either: TlinkPing (every 5 s idle); PONG echoes it; 20 s without a frame = dead link
    TLINK_MSG_PONG = 20,
    TLINK_MSG_BYE = 21,       // either: TlinkBye, then the sender closes the socket
    TLINK_MSG_THUMB = 22,     // T->R (TLINK_CAP_THUMBS): TlinkThumbHead + PNG bytes (<= 256 KiB, <= 256x256)
    TLINK_MSG_CONFIRM = 23,   // either (PAIR_NEW only): TlinkConfirm, sent when the person clicked "the numbers match"
    TLINK_MSG_COUNT
} TlinkMsg;

enum { TLINK_FRAME_MORE = 1u << 0 }; // the message continues in the next frame (same type and request)

// Every frame: this header then `size` payload bytes. request: the id of the request / transfer the frame belongs to
// (0: none); ids are chosen by the side that starts the request: the Rivora uses even ids, the Tlender odd ids.
// Ownership: a value on the stack of the network thread that reads / writes it.
typedef struct TlinkFrame {
    uint32_t magic;   // TLINK_MAGIC
    uint16_t type;    // TlinkMsg
    uint16_t flags;   // TLINK_FRAME_*
    uint32_t request;
    uint32_t size;    // <= TLINK_MAX_FRAME
} TlinkFrame;
_Static_assert(sizeof(TlinkFrame) == 16, "tlink frame");

// Capabilities (HELLO offers, CHALLENGE answers with the intersection)
enum {
    TLINK_CAP_THUMBS = 1u << 0,    // THUMB messages
    TLINK_CAP_MAT_NODES = 1u << 1, // a MATERIAL blob may carry the "TLND" chunk (the node tree in .tlend text)
    TLINK_CAP_CHANGED = 1u << 2,   // CHANGED pushes (else the other side asks LIST_REQ when its window gets focus)
    TLINK_CAP_MORPHS = 1u << 3,    // MRPH / MWGT inside MESH and ANIMATION blobs
    TLINK_CAP_UDIM = 1u << 4,      // textures with a UDIM tile (TlinkSendBegin.udim)
};
enum { TLINK_APP_TLENDER = 1, TLINK_APP_RIVORA = 2, TLINK_APP_SIM = 3 }; // SIM: the Rivora's test simulator
enum { TLINK_AUTH_PAIR_NEW = 1, TLINK_AUTH_PAIR_KEY = 2 };

// THE HANDSHAKE (every value below is computed by the tlink_* crypto helpers at the end of PART 1):
//   Known pairing (PAIR_KEY; pk = the kept 256-bit pair key of pair_id):
//     T->R HELLO (cn, pair_id, commit)          R->T CHALLENGE (sn, server_mac = tlink_server_mac(pk, cn, sn, pair_id))
//     the Tlender CHECKS server_mac FIRST: wrong -> it closes without sending anything keyed
//     T->R AUTH (mac = tlink_client_mac(pk, cn, sn, pair_id))   R->T WELCOME
//   New pairing (PAIR_NEW: no pair_id, or the Rivora doesn't know it), ephemeral X25519 + commitment + SAS:
//     T->R HELLO (cn, commit = tlink_commitment(client_pub, cn))   R->T CHALLENGE (sn, server_pub)
//     T->R AUTH (client_pub: the Rivora checks it against commit)
//     both: shared = X25519, (h, K) = tlink_pair_derive(...), the 6 digits = tlink_sas(K) shown on BOTH screens
//     the person compares and clicks "They match" on each side -> CONFIRM (tlink_confirm_mac(K, h, server)) each way,
//     each checked; "They differ" or 60 s -> ERROR AUTH, closed. Then R->T WELCOME (pair_id new, NEW_PAIR) and both
//     keep tlink_pair_key(K, pair_id) (DPAPI file).
//   The commitment makes the MITM pick its key before seeing the other's, so a forced SAS match is 1 in 10^6 per try;
//   nothing low-entropy ever crosses, so there is nothing to break offline.

// HELLO (T->R). The client nonce and the X25519 key pair are new per connection (tlink_random). commit is always
// filled (the Rivora may answer PAIR_NEW even when pair_id is set: it forgot it). max_blob: the largest blob the
// TLENDER accepts (it reads a received blob whole into memory): the Rivora never sends more. accept: the kinds the
// Tlender takes (TLINK_KIND_BIT), flags TLINK_HELLO_*.
// Ownership: payload bytes in the network thread's receive buffer; copied out field by field, never kept by pointer.
enum { TLINK_HELLO_MESH_NEW_ONLY = 1u << 0 }; // a MESH from the Rivora only as a NEW object (never replaces one)
typedef struct TlinkHello {
    uint32_t proto_max, proto_min;
    uint64_t caps;            // TLINK_CAP_*
    uint8_t client_nonce[32];
    uint8_t pair_id[16];      // zeros: no pairing kept
    uint8_t commit[32];       // tlink_commitment(client_pub, client_nonce)
    uint64_t max_blob;        // the client's receive limit
    uint32_t app;             // TLINK_APP_*
    uint32_t accept;          // kinds the client accepts (the Tlender: ANIMATION, TEXTURE, MATERIAL, UV, MESH)
    uint32_t flags;           // TLINK_HELLO_*
    uint32_t reserved;
    char app_version[32];     // "0.47" (display)
    char app_name[64];        // "Tlender" (display)
} TlinkHello;
_Static_assert(sizeof(TlinkHello) == 216 && offsetof(TlinkHello, client_nonce) == 16 &&
               offsetof(TlinkHello, pair_id) == 48 && offsetof(TlinkHello, commit) == 64 &&
               offsetof(TlinkHello, max_blob) == 96 && offsetof(TlinkHello, app_version) == 120, "tlink hello");

// CHALLENGE (R->T). PAIR_KEY: server_mac filled, server_pub zero. PAIR_NEW: server_pub filled, server_mac zero.
// max_blob: the largest blob the RIVORA accepts (its setting). Ownership: as TlinkHello.
typedef struct TlinkChallenge {
    uint32_t proto;           // the version both speak (min(max_a, max_b), >= both mins; none: ERROR VERSION)
    uint32_t auth_mode;       // TLINK_AUTH_*
    uint64_t caps;            // intersection
    uint8_t server_nonce[32];
    uint8_t server_pub[32];   // PAIR_NEW: the Rivora's ephemeral X25519 public key
    uint8_t server_mac[32];   // PAIR_KEY: tlink_server_mac (the server proves itself first)
    uint64_t max_blob;        // the server's receive limit
    char project[64];         // the Rivora project's name (display)
    char app_version[32];
} TlinkChallenge;
_Static_assert(sizeof(TlinkChallenge) == 216 && offsetof(TlinkChallenge, server_nonce) == 16 &&
               offsetof(TlinkChallenge, server_pub) == 48 && offsetof(TlinkChallenge, server_mac) == 80 &&
               offsetof(TlinkChallenge, max_blob) == 112 && offsetof(TlinkChallenge, project) == 120, "tlink challenge");

// AUTH (T->R). PAIR_KEY: mac = tlink_client_mac, client_pub zero. PAIR_NEW: client_pub (the commitment's), mac zero.
// An AUTH before the CHALLENGE was sent, or a second one: PROTO, closed. Ownership: as TlinkHello.
typedef struct TlinkAuth {
    uint8_t client_pub[32];
    uint8_t mac[32];
} TlinkAuth;
_Static_assert(sizeof(TlinkAuth) == 64 && offsetof(TlinkAuth, mac) == 32, "tlink auth");

// CONFIRM (PAIR_NEW, each way, after the person said the 6 digits match on THAT side). Ownership: as TlinkHello.
typedef struct TlinkConfirm {
    uint8_t mac[32];          // tlink_confirm_mac(K, h, sender_is_server)
} TlinkConfirm;
_Static_assert(sizeof(TlinkConfirm) == 32, "tlink confirm");

// WELCOME (R->T): the link is up. NEW_PAIR: both keep tlink_pair_key(K, pair_id) now. Ownership: as TlinkHello.
enum { TLINK_WELCOME_NEW_PAIR = 1u << 0 };
typedef struct TlinkWelcome {
    uint8_t pair_id[16];      // the pairing (new, or the one HELLO named)
    uint32_t max_frame;       // TLINK_MAX_FRAME
    uint32_t accept_in;       // kinds the Rivora accepts from the Tlender (the dev's setting)
    uint32_t offer_out;       // kinds the Rivora may send (its setting AND HELLO.accept)
    uint32_t flags;           // TLINK_WELCOME_*
    uint32_t session;         // random, display / logs only
    uint32_t reserved;
} TlinkWelcome;
_Static_assert(sizeof(TlinkWelcome) == 40 && offsetof(TlinkWelcome, max_frame) == 16, "tlink welcome");

// FILE_OPEN (T->R): the open .tlend. file_uid: from the file's `link` block (.tlend 109, see the notes); a file without
// one gets a new id now (flags UNSAVED until saved). Only the file NAME crosses, never a folder. Only the ACTIVE
// scene's models are listed. The Tlender sends FILE_CLOSED (then BYE) on New, Open, Revert and Quit.
// Ownership: as TlinkHello.
enum { TLINK_FILE_UNSAVED = 1u << 0 };
typedef struct TlinkFileOpen {
    uint8_t file_uid[16];
    uint32_t model_count;
    uint32_t flags;           // TLINK_FILE_*
    char file_name[128];      // "Tiger Female.tlend"
} TlinkFileOpen;
_Static_assert(sizeof(TlinkFileOpen) == 152, "tlink file open");

// What an item is. A MODEL (TlinkModel) holds items of these kinds.
typedef enum TlinkKind {
    TLINK_KIND_NONE = 0,
    TLINK_KIND_MESH = 1,      // one mesh OBJECT's geometry (triangulated), normals, 4 weights per vertex, morph targets
    TLINK_KIND_UV = 2,        // that mesh's UVs (1 set; parent = the MESH item): applied only when the topology is the same
    TLINK_KIND_MATERIAL = 3,  // one material
    TLINK_KIND_TEXTURE = 4,   // one image (one UDIM tile per item)
    TLINK_KIND_SKELETON = 5,  // the armature: bones, rest pose
    TLINK_KIND_ANIMATION = 6, // one action, sampled
    TLINK_KIND_COUNT
} TlinkKind;
#define TLINK_KIND_BIT(k) (1u << (k))
#define TLINK_KINDS_ALL 0x7Eu // bits 1..6

// --- LIST / CHANGED: TlinkListHead, TlinkModel[model_count], TlinkItem[item_count], then string_bytes of strings
// (UTF-8, each ending in 0; offset 0 is ""). Names are offsets into the strings. Validated whole by tlink_list_view.
enum { TLINK_LIST_DELTA = 1u << 0 }; // CHANGED: only changed items (and removed ones: TLINK_ITEM_REMOVED)
typedef struct TlinkListHead {
    uint32_t model_count, item_count, string_bytes, flags;
} TlinkListHead;
_Static_assert(sizeof(TlinkListHead) == 16, "tlink list head");

// A model: the Tlender's root object (an armature or a mesh without parent) with its descendants and the meshes its
// armature deforms; or a collection the person marked as one model; only the ACTIVE scene's. uuid: random v4, kept in
// the .tlend's `link` block (.tlend 109) and in the Rivora's store: the identity that survives renames.
// Ownership: inside the message buffer (as TlinkHello).
enum { TLINK_MODEL_UUID_NEW = 1u << 0, TLINK_MODEL_SKINNED = 1u << 1 };
typedef struct TlinkModel {
    uint8_t uuid[16];
    uint32_t name;            // string offset ("Tiger")
    uint32_t first_item, item_count; // its items in the item array
    uint32_t flags;           // TLINK_MODEL_*
    uint32_t bone_count;      // display (0: no armature)
    uint32_t reserved[3];
} TlinkModel;
_Static_assert(sizeof(TlinkModel) == 48 && offsetof(TlinkModel, name) == 16, "tlink model");

// An item. item_id: random non-zero u64 kept for the item in its file (the Tlender: its `link` block, by name, since
// none of its structs has an id; a MESH's id is the OBJECT's, so a mesh data shared by several objects gives one item
// per object; a UV's id is never stored: tlink_uv_item_id(mesh id); paste / append / import / duplicate zero the id.
// The Rivora: its store), 0 = none yet (matched by kind + name). hash: SHA-256 of the item's CANONICAL content as its
// owner defines it: equal hash = equal content, and it never depends on the playhead, the selection or the time:
// MESH / UV / SKELETON in REST pose with the object's own (unanimated) transform; ANIMATION sampled over its own
// range in a temporary scene (not the action on layer 0 at the current frame); TEXTURE the encoded image; MATERIAL its
// PBR terms + texture names. The other side never recomputes it; it only compares it with the hash it stored.
// detail[] per kind: MESH vertices, triangles, submeshes, morphs | UV vertices, uv sets, 0, 0 | MATERIAL textures,
// flags, 0, 0 | TEXTURE width, height, channels, udim | SKELETON bones, deform bones, roots, 0 | ANIMATION frames,
// fps x 1000, bone tracks, morph tracks.
enum {
    TLINK_ITEM_HASH_PENDING = 1u << 0, // still hashing (a CHANGED follows): shown "..." never compared
    TLINK_ITEM_ID_NEW = 1u << 1,       // id made in this session (the file not saved yet)
    TLINK_ITEM_SKINNED = 1u << 2,
    TLINK_ITEM_READONLY = 1u << 3,     // its owner does not take updates of it (a linked library...)
    TLINK_ITEM_REMOVED = 1u << 4,      // CHANGED only: it is gone
};
typedef struct TlinkItem {
    uint64_t item_id;
    uint32_t kind;            // TlinkKind
    uint32_t name;            // string offset ("Walk", "Body", "T_Skin.1001.png")
    uint32_t parent;          // UV: the MESH item's index (in the item array); else TLINK_NONE
    uint32_t flags;           // TLINK_ITEM_*
    uint64_t size_hint;       // blob bytes it would take (0: unknown)
    uint8_t hash[32];
    uint32_t detail[4];
} TlinkItem;
_Static_assert(sizeof(TlinkItem) == 80 && offsetof(TlinkItem, size_hint) == 24 && offsetof(TlinkItem, hash) == 32 &&
               offsetof(TlinkItem, detail) == 64, "tlink item");

// --- DIFF (R->T): TlinkDiffHead, TlinkDiffModel[model_count], TlinkDiffRow[row_count], strings. The Rivora computes the
// three-way state of every item (tlink_state_of) and sends it, so both windows show the same verdicts.
typedef enum TlinkVerdict {
    TLINK_MODEL_NEW = 0,      // first send: nothing in the Rivora has this uuid (a folder will be made)
    TLINK_MODEL_KNOWN = 1,    // the Rivora has it (folder = where)
    TLINK_MODEL_ADOPT_ASK = 2,// no uuid match, but a folder with the same model name / file name exists: "same model?"
    TLINK_MODEL_IGNORED = 3,  // the person chose not to link it
} TlinkVerdict;
typedef enum TlinkState {
    TLINK_SAME = 0,           // equal on both sides
    TLINK_TL_NEWER,           // only the Tlender changed it since the last sync -> receive
    TLINK_RV_NEWER,           // only the Rivora changed it -> send
    TLINK_CONFLICT,           // both changed it: the person chooses (TlinkResolve)
    TLINK_ONLY_TL,            // the Tlender has it, the Rivora not (new in the Tlender, or deleted in the Rivora)
    TLINK_ONLY_RV,            // the Rivora has it, the Tlender not (made in the Rivora, or deleted in the Tlender)
    TLINK_INCOMPATIBLE,       // can't be applied as it is (reason says why)
    TLINK_PENDING,            // a hash is still being computed
    TLINK_STATE_COUNT
} TlinkState;
typedef enum TlinkReason {
    TLINK_REASON_NONE = 0,
    TLINK_REASON_TOPOLOGY,    // UV: the mesh's vertices changed (send the MESH first)
    TLINK_REASON_SKELETON,    // ANIMATION: fewer than half its tracks' bones exist on the other side
    TLINK_REASON_KIND_OFF,    // the dev's settings refuse this kind (this direction)
    TLINK_REASON_TOO_BIG,     // size_hint > the receiver's max_blob
    TLINK_REASON_NAME,        // its name can't become a file name even after cleaning
    TLINK_REASON_READONLY,
    TLINK_REASON_LOCKED,      // the Rivora's entry is locked ("always keep mine")
    TLINK_REASON_NOT_SUPPORTED, // the receiver can't take this kind this way (the Tlender: a SKELETON, or a MESH
                                // replacing an existing object: HELLO's MESH_NEW_ONLY)
    TLINK_REASON_SUPERSEDED,  // a Tlender action replaced by the "<name>_rivora" one it got (shown greyed, not compared)
} TlinkReason;
typedef struct TlinkDiffHead {
    uint32_t model_count, row_count, string_bytes, flags;
} TlinkDiffHead;
_Static_assert(sizeof(TlinkDiffHead) == 16, "tlink diff head");
typedef struct TlinkDiffModel {
    uint8_t uuid[16];
    uint32_t verdict;         // TlinkVerdict
    uint32_t folder;          // string: "/Content/Tlender/Tiger" (display; the Tlender never writes there)
    uint32_t first_row, row_count;
} TlinkDiffModel;
_Static_assert(sizeof(TlinkDiffModel) == 32, "tlink diff model");
typedef struct TlinkDiffRow {
    uint64_t item_id;         // the Tlender's id (0: ONLY_RV items, or none yet)
    uint32_t kind;
    uint32_t name;            // string: the Tlender's name ("" for ONLY_RV)
    uint32_t state;           // TlinkState
    uint32_t reason;          // TlinkReason
    uint32_t rv_asset;        // string: the Rivora asset ("/Content/Tlender/Tiger/Animations/Walk.ranim", "" none)
    uint32_t flags;           // 0
} TlinkDiffRow;
_Static_assert(sizeof(TlinkDiffRow) == 32, "tlink diff row");

// --- PULL: TlinkPullHead, TlinkRef[count], strings. Each item answered by its own SEND_BEGIN..END (TlinkSendBegin.batch
// = the PULL's request id), one transfer at a time per direction, in the order asked; the last one has
// TLINK_SEND_LAST. A PULL (or an unasked send of several items) is one BATCH: the Tlender applies a batch as ONE undo step.
typedef struct TlinkPullHead {
    uint32_t count, string_bytes;
} TlinkPullHead;
_Static_assert(sizeof(TlinkPullHead) == 8, "tlink pull head");
typedef struct TlinkRef {
    uint8_t model[16];        // uuid
    uint64_t item_id;         // 0: by kind + name
    uint32_t kind;
    uint32_t name;            // string offset (the asking side's view of the name; ONLY_RV items: the Rivora's name)
} TlinkRef;
_Static_assert(sizeof(TlinkRef) == 32 && offsetof(TlinkRef, item_id) == 16, "tlink ref");

// --- SEND_BEGIN: an item's blob follows in SEND_DATA frames (total bytes), then SEND_END.
// format RASSET: a PARTIAL .rasset v1 (io_rasset.h; header.flags bit 0 = TLINK_RASSET_PARTIAL, axes 0, meters_per_unit
// 1 always: the Rivora converts back to the Tlender's axes and meters before sending; header.source 1 Tlender, 2 Rivora)
// with only the chunks of that kind (the notes' table). format IMAGE: an ENCODED image whose format `ext` declares
// (png, jpg, tga, exr, hdr): the file's bytes when the image is a file in one of these; a generated / painted image
// without a file, a DDS or any other format is encoded as PNG (EXR when float) at send time. Checked by magic
// (tlink_image_magic_ok). blob_hash: SHA-256 of the blob bytes (the receiver checks at END); content_hash: the item's
// manifest hash (what the receiver stores as the source's hash after applying). total <= the RECEIVER's max_blob
// (HELLO.max_blob for the Tlender, CHALLENGE.max_blob for the Rivora): a larger item is never started (diff TOO_BIG).
enum { TLINK_FMT_RASSET = 1, TLINK_FMT_IMAGE = 2 };
#define TLINK_RASSET_PARTIAL 1u            // RAssetHeader.flags bit
#define TLINK_RASSET_SOURCE_RIVORA 2u      // RAssetHeader.source
#define TLINK_CHUNK_MAT_NODES "TLND"       // MATERIAL blob, TLINK_CAP_MAT_NODES: the node tree as .tlend text (DATA only)
enum {
    TLINK_SEND_UV_ONLY = 1u << 0,          // UV item: a MESH-layout blob of which only the UVs are applied
    TLINK_SEND_FIRST = 1u << 1,            // part of a model's first send
    TLINK_SEND_KEEP_BOTH = 1u << 2,        // conflict resolved "keep both": the receiver writes it beside, "<name>_tlender"
    TLINK_SEND_LAST = 1u << 3,             // the last item of its batch (the receiver closes the batch: one undo step)
    TLINK_SEND_AS_NEW = 1u << 4,           // R->T MESH: create a NEW object (the Tlender never replaces a mesh from the Rivora)
};
typedef struct TlinkSendBegin {
    uint8_t model[16];
    uint64_t item_id;
    uint64_t total;           // blob bytes (<= the receiver's max_blob)
    uint8_t blob_hash[32];
    uint8_t content_hash[32];
    uint32_t kind;            // TlinkKind
    uint32_t format;          // TLINK_FMT_*
    uint32_t flags;           // TLINK_SEND_*
    uint32_t colorspace;      // TEXTURE: 0 sRGB, 1 Non-Color
    uint32_t udim;            // TEXTURE: 0 none, 1001..1999
    uint32_t batch;           // the PULL request this answers, or the sender's batch id for unasked sends (never 0)
    char name[TLINK_NAME_MAX];// the item's name on the sending side (UTF-8, validated)
    char ext[8];              // IMAGE: "png", "jpg", "tga", "exr", "hdr"; RASSET: "rasset"
} TlinkSendBegin;
_Static_assert(sizeof(TlinkSendBegin) == 384 && offsetof(TlinkSendBegin, blob_hash) == 32 &&
               offsetof(TlinkSendBegin, kind) == 96 && offsetof(TlinkSendBegin, name) == 120, "tlink send begin");

typedef enum TlinkStage {
    TLINK_STAGE_RECEIVING = 0, TLINK_STAGE_VALIDATING, TLINK_STAGE_CONVERTING, TLINK_STAGE_BACKUP, TLINK_STAGE_WRITING,
    TLINK_STAGE_APPLIED, TLINK_STAGE_COUNT
} TlinkStage;
typedef struct TlinkProgress {
    uint64_t done, total;     // bytes (RECEIVING) or steps (the others)
    uint32_t stage;           // TlinkStage
    uint32_t reserved;
} TlinkProgress;
_Static_assert(sizeof(TlinkProgress) == 24, "tlink progress");

typedef enum TlinkErr {
    TLINK_OK = 0,
    TLINK_ERR_PROTO,          // a malformed frame / message: fatal
    TLINK_ERR_VERSION,        // no common version: fatal
    TLINK_ERR_AUTH,           // wrong key / MAC / commitment, numbers said to differ, 60 s without both confirms: fatal
    TLINK_ERR_AUTH_LOCKED,    // 5 failed pairings or 10 failed keyed auths in 60 s: the Rivora refuses for 60 s
    TLINK_ERR_TOO_BIG,
    TLINK_ERR_BAD_NAME,       // a name with control chars / invalid UTF-8 / too long
    TLINK_ERR_BAD_PATH,       // a path would leave the model's folder
    TLINK_ERR_BAD_FORMAT,     // the blob is not what SEND_BEGIN said (damaged .rasset, image magic wrong...)
    TLINK_ERR_HASH,           // blob_hash differs at END
    TLINK_ERR_KIND_REFUSED,   // the receiver's settings refuse this kind
    TLINK_ERR_INCOMPATIBLE,   // topology / skeleton (detail says what)
    TLINK_ERR_CONFLICT,       // both sides changed it and no choice was made: nothing written
    TLINK_ERR_BUSY,           // queue full (64 transfers waiting)
    TLINK_ERR_CANCELLED,
    TLINK_ERR_IO,             // disk full, file locked by another program
    TLINK_ERR_NO_MEMORY,
    TLINK_ERR_NOT_FOUND,      // PULL of an item that is not there
    TLINK_ERR_FILE_CLOSED,
    TLINK_ERR_TIMEOUT,
    TLINK_ERR_INTERNAL,
    TLINK_ERR_COUNT
} TlinkErr;

// RESULT (receiver -> sender), frame.request = the transfer. content_hash: the receiver's hash of the item AFTER
// applying (the Tlender: its new canonical hash; the Rivora: SendBegin.content_hash) -> both stores mark it SAME.
// new_item_id / new_name: the receiver made a NEW item instead of replacing (the Tlender: an animation from the Rivora
// becomes baked keys in a new action "<name>_rivora", a mesh a new object): the Rivora's store entry then follows the
// new item, and the old Tlender item is kept in the store as SUPERSEDED. 0 / "": replaced in place.
typedef struct TlinkResult {
    uint32_t code;            // TlinkErr
    uint32_t state;           // TlinkState after (SAME when applied)
    uint8_t content_hash[32];
    uint32_t dropped;         // tracks / bones / morphs left out (their names in detail, cut)
    uint32_t reserved;
    uint64_t new_item_id;
    char new_name[64];
    char detail[136];         // English, short; the UI shows its own TR() text by code, detail under it
} TlinkResult;
_Static_assert(sizeof(TlinkResult) == 256 && offsetof(TlinkResult, content_hash) == 8 &&
               offsetof(TlinkResult, new_item_id) == 48 && offsetof(TlinkResult, detail) == 120, "tlink result");

typedef struct TlinkError {
    uint32_t code;            // TlinkErr
    uint32_t fatal;           // 1: the sender closes after it
    char detail[248];
} TlinkError;
_Static_assert(sizeof(TlinkError) == 256, "tlink error");

typedef struct TlinkPing {
    uint64_t time_us;
} TlinkPing;
_Static_assert(sizeof(TlinkPing) == 8, "tlink ping");

enum { TLINK_BYE_USER = 0, TLINK_BYE_FILE_CLOSED, TLINK_BYE_APP_EXIT, TLINK_BYE_ERROR, TLINK_BYE_TIMEOUT };
typedef struct TlinkBye {
    uint32_t reason;          // TLINK_BYE_*
    uint32_t reserved;
} TlinkBye;
_Static_assert(sizeof(TlinkBye) == 8, "tlink bye");

typedef struct TlinkThumbHead {
    uint8_t model[16];
    uint32_t width, height;   // <= 256
    uint32_t png_bytes;       // <= 256 KiB, follows this head
    uint32_t reserved;
} TlinkThumbHead;
_Static_assert(sizeof(TlinkThumbHead) == 32, "tlink thumb head");

// --- Pure helpers of the wire (tlink_proto.c; no sockets, no globals, any thread; the Tlender may copy them) ---
// A frame header is acceptable: magic, a known type, size <= max_payload. False: *err (PROTO / TOO_BIG).
bool tlink_frame_check(const TlinkFrame* f, uint32_t max_payload, TlinkErr* err);
// The crypto (tlink_crypto.c on the Rivora; the Tlender's stage T0 builds the same, with the same test vectors in the
// notes): SHA-256 (re_sha256), HMAC-SHA256, constant-time compare, the OS CSPRNG, X25519 (RFC 7748, a small public-domain
// C implementation copied into each repository, never shared code). Every label below is ASCII without its NUL;
// "||" is concatenation. Caller's buffers; nothing allocated; any thread.
void tlink_hmac(const uint8_t* key, size_t key_len, const void* const* parts, const size_t* lens, int n, uint8_t out[32]);
bool tlink_mac_equal(const uint8_t a[32], const uint8_t b[32]); // constant time
bool tlink_random(void* out, size_t n); // CSPRNG (BCryptGenRandom): nonces, ids, uuids, X25519 keys. False: none
// X25519: pub = X25519(priv, 9); shared = X25519(priv, peer_pub). False when shared is all zero (a low-order point:
// AUTH refused).
void tlink_x25519_keypair(uint8_t priv[32], uint8_t pub[32]); // priv from tlink_random, clamped
bool tlink_x25519_shared(const uint8_t priv[32], const uint8_t peer_pub[32], uint8_t shared[32]);
// commit = SHA-256("TLNK1-commit" || client_pub || cn)
void tlink_commitment(const uint8_t client_pub[32], const uint8_t cn[32], uint8_t out[32]);
// h = SHA-256("TLNK1-h" || cn || sn || client_pub || server_pub || shared); K = HMAC(shared, "TLNK1-k" || h)
void tlink_pair_derive(const uint8_t cn[32], const uint8_t sn[32], const uint8_t client_pub[32],
                       const uint8_t server_pub[32], const uint8_t shared[32], uint8_t h[32], uint8_t K[32]);
// The 6 digits both screens show: (first 4 bytes of HMAC(K, "TLNK1-sas") as a little-endian u32) % 1000000, written
// "482 913" (zero padded). out: 8 bytes.
void tlink_sas(const uint8_t K[32], char out[8]);
// CONFIRM: HMAC(K, "TLNK1-ok-s" || h) from the Rivora, HMAC(K, "TLNK1-ok-c" || h) from the Tlender
void tlink_confirm_mac(const uint8_t K[32], const uint8_t h[32], bool server, uint8_t out[32]);
// pair key = HMAC(K, "TLNK1-pair" || pair_id) (computed by both sides, never sent)
void tlink_pair_key(const uint8_t K[32], const uint8_t pair_id[16], uint8_t out[32]);
// PAIR_KEY mode: CHALLENGE.server_mac = HMAC(pk, "TLNK1-s" || cn || sn || pair_id) (the server first);
// AUTH.mac = HMAC(pk, "TLNK1-c" || sn || cn || pair_id)
void tlink_server_mac(const uint8_t pk[32], const uint8_t cn[32], const uint8_t sn[32], const uint8_t pair_id[16],
                      uint8_t out[32]);
void tlink_client_mac(const uint8_t pk[32], const uint8_t cn[32], const uint8_t sn[32], const uint8_t pair_id[16],
                      uint8_t out[32]);
// A UV item's id, never stored: the first 8 bytes (little-endian) of SHA-256("TLNK1-uv" || mesh_id as 8 LE bytes),
// 0 when mesh_id is 0.
uint64_t tlink_uv_item_id(uint64_t mesh_id);

// A LIST / CHANGED / DIFF / PULL payload checked whole (every offset, count, index and string inside the buffer, strings
// NUL-terminated valid UTF-8 without control chars, item.parent valid, counts <= TLINK_MAX_*). The view points INTO buf
// (no copy): it lives as long as the caller keeps buf. False: err filled.
typedef struct TlinkListView {
    const TlinkListHead* head;
    const TlinkModel* models;
    const TlinkItem* items;
    const char* strings;
    uint32_t string_bytes;
} TlinkListView;
bool tlink_list_view(const void* buf, size_t n, TlinkListView* v, char* err, size_t cap);
typedef struct TlinkDiffView {
    const TlinkDiffHead* head;
    const TlinkDiffModel* models;
    const TlinkDiffRow* rows;
    const char* strings;
    uint32_t string_bytes;
} TlinkDiffView;
bool tlink_diff_view(const void* buf, size_t n, TlinkDiffView* v, char* err, size_t cap);
typedef struct TlinkPullView {
    const TlinkPullHead* head;
    const TlinkRef* refs;
    const char* strings;
    uint32_t string_bytes;
} TlinkPullView;
bool tlink_pull_view(const void* buf, size_t n, TlinkPullView* v, char* err, size_t cap);
const char* tlink_str(const char* strings, uint32_t string_bytes, uint32_t off); // "" when off is 0 / out of range
bool tlink_name_valid(const char* s, size_t cap); // NUL inside cap, valid UTF-8, no control chars, not empty

// The three-way state. tl / rv: the item exists on that side; hashes NULL when absent. base_*: what the store kept at
// the last sync (NULL: never synced). Pure.
TlinkState tlink_state_of(bool tl, bool rv, const uint8_t* tl_hash, const uint8_t* base_src, const uint8_t* rv_hash,
                          const uint8_t* base_local);
// The image's first bytes match its extension (png 89 50 4E 47, jpg FF D8 FF, exr 76 2F 31 01, hdr "#?", tga: footer /
// header sanity). False: refused (BAD_FORMAT).
bool tlink_image_magic_ok(const void* head, size_t n, const char* ext);

// =====================================================================================================================
// PART 2 - THE RIVORA'S LINK MODULE (tlink.c, tlink_net.c, tlink_store.c, tlink_apply.c, tlink_export.c, tlink_ui.c)
// =====================================================================================================================
// THREADS AND OWNERSHIP
//   - Network thread (1, started by tlink_listen, joined by tlink_listen(false) / tlink_shutdown): accept, handshake,
//     frames in/out, SEND_DATA streamed to "<model>/.tlink/incoming/<id>.part" on disk (never the whole blob in RAM),
//     outgoing blobs streamed from ".tlink/outgoing/<id>.blob". Talks to the others through two fixed rings allocated in
//     tlink_init (inbox: 256 events, outbox: 256 commands); a full ring = BUSY answered, never a wait on the main thread.
//   - Worker thread (1, low priority, started by tlink_init): hashing (re_sha256_file), the diff, staging received blobs
//     into "<final>.tlink-new" files (tlink_stage_blob), exporting outgoing blobs (tlink_export_item). It allocates what
//     it builds (diff arrays, view arrays) and frees what the main thread hands back.
//   - Main thread: tlink_frame (UI events, commit of staged files, host callbacks), the UI, every TlinkHost call.
//     NO malloc / free in tlink_frame: the view arrays come built from the worker (pointer swap), the replaced ones go
//     back to the worker's free queue. Budget: tlink_frame <= 0.2 ms (measured: TlinkStatus.frame_ms_*); at most 32
//     events and 8 file commits per frame, the rest next frame.
//   - Files: written only by the worker (".tlink-new", ".part", backups' copies) and renamed into place only by the main
//     thread (tlink_commit), so the editor's own Save / reload never race a half-written asset.
// SYNC: no GPU objects here. The editor reloads the committed assets through its existing reload paths, which already
// wait for the frames in flight before freeing GPU buffers (render meshes reload, gi BLAS keys): tlink never frees GPU data.

#define TLINK_PATH_MAX 1024
#define TLINK_MAX_RULES 32
#define TLINK_MAX_PAIRS 16
#define TLINK_STAGE_MAX_FILES 16

// Name mapping (modular): a Tlender name prefix / text replaced before matching and before naming files
// ("mixamorig:" -> ""; "DEF-" -> ""). Value inside TlinkSettings.
typedef struct TlinkNameRule {
    char from[64], to[64];
} TlinkNameRule;

typedef enum TlinkResolve {
    TLINK_RESOLVE_ASK = 0,    // the conflict waits for the person (default)
    TLINK_RESOLVE_KEEP_MINE,  // the Rivora's stays; the store takes the Tlender's hash as seen (state RV_NEWER)
    TLINK_RESOLVE_TAKE_THEIRS,// the Tlender's replaces it (the Rivora's copied to the backup first)
    TLINK_RESOLVE_KEEP_BOTH,  // the Tlender's written beside as "<name>_tlender" (a new asset, nothing replaced)
    TLINK_RESOLVE_LOCK,       // KEEP_MINE and lock the entry (always mine, until unlocked)
} TlinkResolve;

// The dev's choices (modular, per project: tlink_write_prefs / tlink_read_pref in the editor's project settings).
// Ownership: a value struct of the caller; tlink_init / tlink_settings_set copy it.
typedef struct TlinkSettings {
    uint32_t accept_in;       // kinds accepted from the Tlender (default TLINK_KINDS_ALL)
    uint32_t offer_out;       // kinds the Rivora sends (default ANIMATION | TEXTURE | MATERIAL | UV | MESH; always ANDed
                              // with HELLO.accept: the Tlender takes no SKELETON, and a MESH only as a new object)
    uint32_t auto_in;         // kinds received automatically when ONLY the Tlender changed them (default 0: manual)
    uint32_t auto_out;        // kinds sent automatically when ONLY the Rivora changed them (default 0)
    uint32_t conflict;        // TlinkResolve used without asking (default ASK)
    uint32_t backups;         // backups kept per model (default 5; 0: none)
    uint32_t port;            // TLINK_DEFAULT_PORT
    uint32_t rule_count;
    uint64_t max_blob;        // TLINK_MAX_BLOB_DEFAULT (clamped to TLINK_MAX_BLOB_HARD)
    bool wait_at_start;       // listen when the editor opens (default false: only the Connect button)
    bool place_first;         // first send: the model also placed in the open level (default false)
    bool keep_notifies;       // an animation update keeps the Rivora's notifies, curves, sync markers (default true)
    bool keep_sockets;        // a mesh update keeps the Rivora's sockets and material slots (default true)
    char root[128];           // "/Content/Tlender"
    TlinkNameRule rules[TLINK_MAX_RULES];
} TlinkSettings;
void tlink_settings_default(TlinkSettings* s);

// What the editor gives the link. Ownership: the caller's struct, copied by tlink_init; the strings must live until
// tlink_shutdown. Every callback runs on the MAIN thread, inside tlink_frame. NULL callbacks: skipped.
typedef struct TlinkHost {
    void* user;
    const char* content_disk;   // the disk folder /Content maps to (content_root())
    const char* project_name;   // shown to the Tlender (CHALLENGE.project)
    const char* pairs_disk;     // the kept pair keys: NULL = %APPDATA%\RealEngine\tlink_pairs.bin, the whole file
                                // encrypted with DPAPI (CryptProtectData, this Windows user, CRYPTPROTECT_UI_FORBIDDEN;
                                // never plain text, never in a project or repository); the test gives a temp file
    // Assets the link just replaced / created (committed): the editor reloads them (anim_mesh_reload, anim_reload_folder,
    // render meshes reload, material / texture reload, content_mark_dirty). vpaths valid only during the call.
    void (*assets_changed)(void* user, const char (*vpaths)[512], uint32_t n);
    // The editor holds unsaved edits of that asset: it counts as "the Rivora changed it" (never overwritten silently).
    bool (*asset_dirty)(void* user, const char* vpath);
    // First send with place_first: the model's main asset placed in the open level. False: msg says why.
    bool (*place_model)(void* user, const char* main_vpath, char* msg, size_t cap);
    // The link window should come forward (numbers to compare, a conflict to choose, a first connection).
    void (*show_window)(void* user);
} TlinkHost;

typedef enum TlinkLinkState {
    TLINK_OFF = 0,            // not listening
    TLINK_LISTENING,          // waiting for the Tlender (Connect pressed / wait_at_start)
    TLINK_PAIRING,            // a new pairing: the 6 digits shown, waiting for both "They match" (60 s)
    TLINK_CONNECTED,          // FILE_OPEN received: the diff is live
    TLINK_TRANSFERRING,       // CONNECTED with a transfer running
    TLINK_CLOSED,             // the Tlender closed its file / disconnected: back to LISTENING after 2 s if still on
    TLINK_FAILED,             // the port is taken, sockets failed (last_error / message)
    TLINK_LINK_STATE_COUNT
} TlinkLinkState;

// Ownership: a block inside the module (main thread); valid until the next tlink_frame. Read-only for the UI.
typedef struct TlinkStatus {
    uint32_t state;           // TlinkLinkState
    uint32_t last_error;      // TlinkErr
    char sas[8];              // "482 913" while PAIRING
    double pair_expires;      // re_time_seconds() when the pairing gives up (60 s)
    bool pair_confirmed_here, pair_confirmed_peer; // which side has clicked "They match"
    char peer_name[64], peer_version[32], file_name[128];
    uint32_t models, items, differing, conflicts;
    uint32_t transfer;        // the running transfer's id (0: none)
    uint32_t transfer_stage;  // TlinkStage
    uint64_t transfer_done, transfer_total;
    char transfer_name[TLINK_NAME_MAX];
    uint32_t queued;          // transfers waiting
    double frame_ms_last, frame_ms_max; // tlink_frame's own cost
    char message[256];        // the last message for the person, already TR()'d
} TlinkStatus;

// The window's lists. Ownership: built and allocated by the worker, swapped in by tlink_frame (main), the replaced
// block freed by the worker; valid until the next tlink_frame. generation changes on every swap.
typedef struct TlinkViewModel {
    uint8_t uuid[16];
    char name[128];
    char folder[512];         // "/Content/Tlender/Tiger" (NEW: the folder it will get)
    uint32_t verdict;         // TlinkVerdict
    uint32_t first_row, row_count;
    uint32_t bone_count;
} TlinkViewModel;
typedef struct TlinkViewRow {
    uint64_t item_id;
    uint32_t kind, state, reason, flags; // TlinkKind, TlinkState, TlinkReason, TLINK_ITEM_*
    uint32_t model;           // index in models
    uint32_t detail[4];       // the Tlender's TlinkItem.detail (or the Rivora's for ONLY_RV)
    uint64_t tl_size;
    char name[TLINK_NAME_MAX];// the Tlender's name ("" ONLY_RV)
    char asset[512];          // the Rivora asset ("" ONLY_TL)
} TlinkViewRow;
typedef struct TlinkView {
    const TlinkViewModel* models;
    const TlinkViewRow* rows;
    uint32_t model_count, row_count, generation;
} TlinkView;

// --- Life (main thread) ---
// Copies host and settings, loads the pairings (DPAPI file, TlinkHost.pairs_disk), allocates the rings, the transfer
// slots and the worker; listens when wait_at_start. Freed by tlink_shutdown. False: no memory / no randomness.
// PC only (the Android build compiles none of this: the link is hidden there).
bool tlink_init(const TlinkHost* host, const TlinkSettings* s);
void tlink_shutdown(void);                 // BYE sent, threads joined, temp files (.part, .tlink-new) removed
void tlink_settings_set(const TlinkSettings* s); // applied now (port: the listener restarts)
const TlinkSettings* tlink_settings(void);
// The "Connect to the Tlender" button: on = listen on 127.0.0.1:port; off = BYE + stop. False: the port is taken
// (TLINK_FAILED; the message says another program holds it: the Tlender's link never listens, so it is not the Tlender).
bool tlink_listen(bool on);
// The person's answer to the 6 digits (PAIRING): true "They match" (CONFIRM sent), false "They differ" (ERROR AUTH,
// closed, nothing kept).
void tlink_pair_answer(bool match);
void tlink_disconnect(void);               // BYE(USER), back to LISTENING
void tlink_forget_pairings(void);          // every kept pair key erased (file rewritten); the next connection pairs anew
// Every editor frame, after the UI's (main.c, beside mcp_server_frame). now: re_time_seconds().
void tlink_frame(double now);
const TlinkStatus* tlink_status(void);
const TlinkView* tlink_view(void);

// --- What the person asks (main thread; each only queues work, returns at once) ---
enum { TLINK_DIR_RECEIVE = 0, TLINK_DIR_SEND = 1 };
// The rows (indices of the view with that generation) received from / sent to the Tlender. False: the generation is
// stale, the link is down or a row's state does not allow it (the message says which).
bool tlink_request(int dir, const uint32_t* rows, uint32_t n, uint32_t generation);
bool tlink_request_all_changed(int dir);   // every TL_NEWER (receive) / RV_NEWER (send) row
void tlink_cancel(uint32_t transfer);      // 0: every transfer and pull
bool tlink_resolve(uint32_t row, uint32_t generation, TlinkResolve choice);
bool tlink_unlock(uint32_t row, uint32_t generation);
// ADOPT_ASK: the existing folder is this model (its store made from what is there: every row TLINK_PENDING then the
// hashes) or not (a new folder "<Name>_2"). IGNORED: not linked this session.
bool tlink_adopt(uint32_t model, uint32_t generation, bool same_model);
bool tlink_ignore(uint32_t model, uint32_t generation);

// --- The project's store of a model (tlink_store.c): "<root>/<Model>/.tlink/manifest.rtlink" ---
// The folder of a model: "<root>/<Model>/" with Mesh/ (.rmesh, .rskm: geometry, UVs, skin, skeleton, morphs), Materials/
// (.rmat), Textures/ (images), Animations/ (.ranim), Rig/ (what the person derives from the skeleton: IK Rig, Physics
// Asset, Retargeter, Pose Assets: the link NEVER writes or deletes there, it only warns when bones they name are gone)
// and the hidden .tlink/ (manifest, incoming/, outgoing/, backup/<yyyymmdd-hhmmss>/ keeping the last `backups`).
// UV and SKELETON have no files of their own: they live in the Mesh/ asset (applied into it).
#define TLINK_STORE_MAGIC "RTLINKM"         // 8 bytes with the NUL
#define TLINK_STORE_VERSION 1u              // a change: + 1, and tlink_store_load keeps reading every older version
typedef struct TlinkStoreHead {
    char magic[8];
    uint32_t version;
    uint32_t entry_count;
    uint8_t uuid[16];         // the model's
    uint32_t string_bytes;
    uint32_t flags;           // 0
    uint64_t updated_unix;
    uint32_t model_name;      // strings: the Tlender's model name at the last sync
    uint32_t file_name;       //          the .tlend's name (ADOPT_ASK matching), file uid below
    uint32_t folder;          //          "/Content/Tlender/Tiger"
    uint32_t reserved;
    uint8_t file_uid[16];
} TlinkStoreHead;
_Static_assert(sizeof(TlinkStoreHead) == 80 && offsetof(TlinkStoreHead, uuid) == 16 &&
               offsetof(TlinkStoreHead, updated_unix) == 40 && offsetof(TlinkStoreHead, file_uid) == 64, "tlink store head");
enum {
    TLINK_ENTRY_LOCKED = 1u << 0,   // "always keep mine"
    TLINK_ENTRY_MAPPED = 1u << 1,   // the person linked this Tlender name to this asset by hand
    TLINK_ENTRY_BESIDE = 1u << 2,   // a "_tlender" copy made by KEEP_BOTH (not the item's main asset)
    TLINK_ENTRY_SUPERSEDED = 1u << 3, // an old Tlender item replaced there by the "<name>_rivora" one it got (RESULT
                                      // new_item_id): asset "", never compared, shown greyed (reason SUPERSEDED)
};
// One item as last synced. base_src: the Tlender's content hash then; base_local: the Rivora's local hash then
// (tlink_local_hash of the asset at that moment). Ownership: inside the store block (below).
typedef struct TlinkStoreEntry {
    uint64_t item_id;
    uint32_t kind;
    uint32_t tl_name;         // string
    uint32_t asset;           // string: the vpath ("/Content/Tlender/Tiger/Animations/Walk.ranim")
    uint32_t flags;           // TLINK_ENTRY_*
    uint8_t base_src[32];
    uint8_t base_local[32];
    uint64_t synced_unix;
} TlinkStoreEntry;
_Static_assert(sizeof(TlinkStoreEntry) == 96 && offsetof(TlinkStoreEntry, base_src) == 24 &&
               offsetof(TlinkStoreEntry, synced_unix) == 88, "tlink store entry");
// A store in memory. Ownership: tlink_store_load mallocs ONE block (entries + strings) on the WORKER; tlink_store_free
// frees it (worker). Saved atomically (temp + re_replace_file) by the worker after each commit the main thread reports.
typedef struct TlinkStore {
    TlinkStoreHead head;
    TlinkStoreEntry* entries;
    char* strings;
    uint32_t entry_cap, string_cap;
} TlinkStore;
bool tlink_store_load(const char* manifest_disk, TlinkStore* st, char* err, size_t cap); // worker; checks like list_view
bool tlink_store_save(const char* manifest_disk, const TlinkStore* st, char* err, size_t cap); // worker
void tlink_store_free(TlinkStore* st);
// The model folder of every store under root (uuid -> folder), read on the worker at connect: "known" vs "first send".
// Ownership: out is the caller's array; returns the count (up to cap).
typedef struct TlinkKnownModel {
    uint8_t uuid[16], file_uid[16];
    char model_name[128], file_name[128];
    char folder[512];
} TlinkKnownModel;
uint32_t tlink_scan_models(const char* content_disk, const char* root_vpath, TlinkKnownModel* out, uint32_t cap);

// The Rivora's own content hash of an item's asset (worker): MESH the positions + indices + weights arrays, UV the
// UVs, SKELETON the bone names + parents + rest, MATERIAL the .rmat bytes, TEXTURE the image bytes, ANIMATION the
// tracks (notifies / curves excluded when keep_notifies). Loading the asset to hash it happens on the worker, never on
// the main thread. False: the asset is missing / unreadable.
bool tlink_local_hash(const char* content_disk, const char* vpath, uint32_t kind, bool keep_notifies, uint8_t out[32]);

// --- Names and paths (pure, any thread) ---
// A Tlender name to a file name: the settings' rules applied, < > : " / \ | ? * and control chars -> '_', trailing dots
// and spaces cut, Windows' reserved names (CON, PRN, AUX, NUL, COM1-9, LPT1-9) get "_", at most 64 bytes (cut on a
// UTF-8 boundary), empty -> "Model". Never "." or "..". Returns false only when out is too small.
bool tlink_file_name(const char* name, const TlinkSettings* s, char* out, size_t cap);
// path (absolute, disk) is root or inside it, after resolving "..", "." and links (the final path of the existing
// parent: a junction pointing out is refused). Every write of the link passes here first.
bool tlink_path_inside(const char* root_disk, const char* path_disk);
// The asset vpath of an item in a model folder ("/Content/Tlender/Tiger" + ANIMATION "Walk" -> ".../Animations/Walk.ranim";
// MESH skinned -> ".../Mesh/<name>.rskm"; UV / SKELETON -> their mesh's asset). False: name refused (BAD_NAME).
bool tlink_asset_vpath(const char* folder_vpath, uint32_t kind, const char* file_name, bool skinned, const char* ext,
                       char* out, size_t cap);

// --- Receiving: stage (worker) then commit (main) ---
// Ownership: TlinkStageReq is the caller's (worker) value; TlinkStageResult is one of the 4 result slots allocated by
// tlink_init (no allocation per transfer), filled by the worker, read and released by the main thread in tlink_frame.
typedef struct TlinkStageReq {
    const char* content_disk;
    const char* folder_vpath;     // the model's folder ("/Content/Tlender/Tiger")
    const char* blob_disk;        // ".tlink/incoming/<id>.part" (complete, hash checked)
    const TlinkSendBegin* begin;  // what the sender said
    const TlinkStoreEntry* entry; // the stored entry (NULL: new item)
    const TlinkSettings* settings;
    uint32_t resolve;             // TlinkResolve chosen for a conflict (ASK: a conflict is refused with CONFLICT)
} TlinkStageReq;
typedef struct TlinkStaged {
    char final_disk[TLINK_PATH_MAX];  // the asset's place
    char temp_disk[TLINK_PATH_MAX];   // "<final>.tlink-new"
    char vpath[512];
    uint8_t local_hash[32];           // tlink_local_hash of the new content (the store's base_local after commit)
    bool replaces;                    // an existing file is replaced (it goes to the backup first)
} TlinkStaged;
typedef struct TlinkStageResult {
    uint32_t err;                     // TlinkErr
    uint32_t count;                   // files staged
    uint32_t dropped;                 // tracks / bones / morphs left out
    uint32_t reserved;
    uint8_t content_hash[32];         // = begin->content_hash on success
    TlinkStaged files[TLINK_STAGE_MAX_FILES];
    char detail[208];
} TlinkStageResult;
// Worker. Validates the blob (rasset_view-like full check of the partial .rasset: offsets, counts, bone count through
// anim_bones_check, names; image magic and decoded size <= 16384 px a side), converts it as the .rasset importer does
// (Tlender axes and meters -> the Rivora's; nothing executed: drivers / scripts / expressions in the data are ignored)
// and writes only ".tlink-new" files inside the model folder (tlink_path_inside). UV: only the UVs replaced in the
// mesh asset, refused (INCOMPATIBLE) when the vertex count / source map differs. ANIMATION: tracks bound by bone NAME
// (after the rules), missing bones dropped and counted; keep_notifies keeps the Rivora's notifies / curves. MESH:
// keep_sockets keeps sockets and slot materials by slot name. MATERIAL: an edited .rmat is never replaced without a
// resolve. Nothing renamed, nothing deleted here.
TlinkErr tlink_stage_blob(const TlinkStageReq* rq, TlinkStageResult* out);
// Main thread (tlink_frame). For each staged file: one atomic rename of the temp over the final, WITHOUT write-through;
// then host->assets_changed with the vpaths. The worker made it safe before (stage R4): the temps flushed to the disk
// (FlushFileBuffers) and, when backups > 0, each file to be replaced copied to ".tlink/backup/<stamp>/<relative>" and
// flushed; the link then passes backup_dir_disk NULL. A caller that passes a folder not so prepared gets the old file
// MOVED (rename, same volume) there first. TLINK_ERR_BUSY: the first file is held by another program, nothing replaced
// (try again next frame). On a failure halfway the files already moved stay (each is whole) and the rest are removed:
// err IO, the store not updated for them. Cost: file renames only (never a copy on the main thread); the link stops a
// frame's commits past its time budget (the rest next frame); pruning old backups is the worker's.
TlinkErr tlink_commit(const TlinkStageResult* r, const char* backup_dir_disk);

// --- Sending (worker) ---
// The blob of a Rivora asset for the Tlender, written to out_blob_disk: ANIMATION / MESH / UV / MATERIAL as a partial
// .rasset (converted back to the Tlender's axes and meters; MESH triangulated, 1 UV set, 4 weights per vertex, sent only
// with TLINK_SEND_AS_NEW; UV by the mesh's `source` map; MATERIAL: PBR terms, RMAT_APPROXIMATED when the graph does
// more), TEXTURE as an encoded image (png / jpg / tga / exr / hdr as is; anything else encoded as PNG). SKELETON is
// never sent (the Tlender takes none). Canonical: the same asset gives the same bytes whatever the editor shows (the
// preview's time, the selection): blob_hash is stable. content_hash: the Rivora's local hash (tlink_local_hash).
// Ownership: the file is the caller's (deleted after the transfer). False: err filled (NOT_FOUND, IO, BAD_FORMAT).
bool tlink_export_item(const char* content_disk, const char* vpath, uint32_t kind, const char* out_blob_disk,
                       uint8_t blob_hash[32], uint8_t content_hash[32], uint64_t* size, TlinkErr* err);

// --- Preferences (main thread): editor.ini's project section ("tlink_*" keys) ---
void tlink_write_prefs(FILE* f);
bool tlink_read_pref(const char* key, const char* value);

// --- UI (tlink_ui.c, main thread): Window > Tlender Link, the toolbar's "Connect to the Tlender" ---
struct Editor;
void tlink_ui_draw(struct Editor* ed);
bool* tlink_ui_show_flag(void);
void tlink_toolbar_button(struct Editor* ed); // the button + its tooltip; its color shows TlinkLinkState

// --- The test (tlink_test.c + tlink_sim.c; --tlink-test, ctest "tlink"; headless, no GPU, no window) ---
// A Tlender simulator (TLINK_APP_SIM) in a thread of the same process speaks the wire against the real listener on a
// free port, in a temp project; cases in notas-dev/link-tlender.md "Testes". Writes one line per case to report.
// Returns true when every case passed.
bool tlink_test_run(const char* temp_project_disk, char* report, size_t cap);
// The simulator alone (the tests and a developer's manual check): connects to 127.0.0.1:port and runs a script of
// steps ("pair match", "pair differ", "hello key", "max_blob 1048576", "file Tiger.tlend", "send anim Walk",
// "close"...). Ownership: script is the caller's.
bool tlink_sim_run(int port, const char* script, char* log, size_t cap);
// A FAKE server (the port squatter of the threat model) for the client-side cases: it answers HELLO with a CHALLENGE
// whose server_mac is wrong (PAIR_KEY) or with its own key (PAIR_NEW); the simulator's client must close without
// sending AUTH (PAIR_KEY) / must show different digits (PAIR_NEW). The Tlender's client mirrors this logic.
bool tlink_sim_fake_server(int port, int mode, char* log, size_t cap);
