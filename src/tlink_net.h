// (2026-12-02, LINK Rivora <-> Tlender, stage R2) The link's network module, INTERNAL to the Rivora (the Tlender never sees
// this file): what tlink_net.c offers the worker / the apply code (R3-R4), the UI (R5), the simulator and the test, beyond
// the public API of tlink.h (tlink_init / tlink_listen / tlink_frame / tlink_status ... are implemented in tlink_net.c).
// Threads: the network thread owns the sockets and the files being received / sent; everything here is a ring or a flag.
//   events  net -> main: filled by the network thread, drained by tlink_frame (<= 32 per frame), given to the hook.
//   commands main / worker -> net: tlink_net_post_*, tlink_net_send_batch (a full ring answers false = BUSY).
// Buffers that cross (TlinkNetEvent.buf) are allocated by the network thread and freed by it again: tlink_frame hands the
// pointer back through a free queue (no free() in the frame).
#pragma once
#include "tlink.h"

typedef enum TlinkNetEvType {
    TLNE_NONE = 0,
    TLNE_PAIRING,        // a new pairing: small = char sas[8]; both windows show it
    TLNE_PEER_CONFIRMED, // the Tlender clicked "They match" (its CONFIRM was checked)
    TLNE_LOCAL_CONFIRMED,// our CONFIRM went out
    TLNE_WELCOME,        // the link is up: small = TlinkNetPeer, code = 1 when a NEW pairing was made
    TLNE_FILE_OPEN,      // small = TlinkFileOpen
    TLNE_FILE_CLOSED,    // the Tlender closed its file (transfers cancelled, parts removed)
    TLNE_MSG,            // msg_type = TlinkMsg: LIST / CHANGED / PULL / THUMB (buf, len: validated, owned), LIST_REQ / CANCEL /
                         // PROGRESS / RESULT / ERROR (small, small_len). request = the frame's request
    TLNE_XFER_PROGRESS,  // a = done, b = total, request, code = TLINK_DIR_RECEIVE / TLINK_DIR_SEND (<= 10 per second)
    TLNE_RECV_DONE,      // a blob arrived whole and its hash matched: buf = TlinkSendBegin (owned), the file is
                         // tlink_net_part_path(request): the worker stages it, then answers with a RESULT
    TLNE_RECV_FAIL,      // a transfer refused / broken: request, code = TlinkErr (the RESULT was sent by the net thread)
    TLNE_SENT,           // an item's blob went out whole (SEND_END queued): request; the RESULT comes later (TLNE_MSG)
    TLNE_SEND_FAIL,      // an item could not be sent: request, code = TlinkErr
    TLNE_CLOSED,         // the connection ended: code = the TlinkErr that ended it (0 orderly), msg_type = BYE reason + 1
                         // when the peer said BYE (0 none)
    TLNE_LISTEN_FAIL,    // the listener failed after start (rare)
} TlinkNetEvType;

typedef struct TlinkNetPeer {
    uint32_t app, accept, flags, proto;
    uint64_t caps, max_blob;     // the Tlender's receive limit
    uint32_t offer_out, accept_in; // what WELCOME said
    char app_name[64], app_version[32];
    uint8_t pair_id[16];
} TlinkNetPeer;

typedef struct TlinkNetEvent {
    uint32_t type, msg_type, request, code;
    uint64_t a, b;
    void* buf;                   // owned by the net module; valid until the hook returns
    uint32_t len, small_len;
    uint8_t small[256];
} TlinkNetEvent;

// The hook runs on the MAIN thread inside tlink_frame, for every event after the status is updated. NULL: none.
typedef void (*TlinkNetHook)(void* user, const TlinkNetEvent* ev);
void tlink_net_set_hook(TlinkNetHook fn, void* user);

// Times and limits (the contract's values by default; the test shortens them). Seconds.
typedef struct TlinkNetTimes {
    double handshake;            // 10: HELLO..WELCOME without the person's part
    double pair;                 // 60: the person's part of a new pairing (TLINK_PAIR_TIMEOUT_S)
    double lock;                 // 60: how long a locked-out Rivora refuses
    double ping;                 // 5: idle before a PING
    double dead;                 // 20: no frame at all = dead link
    uint32_t pair_fails;         // 5 failed pairings in `lock` seconds lock it
    uint32_t key_fails;          // 10 failed keyed auths
} TlinkNetTimes;
void tlink_net_default_times(TlinkNetTimes* t);
void tlink_net_set_times(const TlinkNetTimes* t);

// (R3) The core (tlink.c: the worker, the diff, the staging) runs behind tlink_init / tlink_frame; the network's own
// test turns it off (its hook answers by itself). Set before tlink_init.
void tlink_net_set_core(bool on);
TlinkStatus* tlink_net_status_mut(void); // main thread: the core fills the counts and the message

// Where the .part files go (default: <content_disk>/.tlink_incoming). Created on use. Call before the first transfer.
void tlink_net_set_incoming_dir(const char* dir_disk);
void tlink_net_part_path(uint32_t request, char* out, size_t cap);
bool tlink_net_listens_on_loopback_only(void); // the listener is bound to 127.0.0.1 (never 0.0.0.0)
int tlink_net_port(void);        // the port the listener got (settings port 0 = any free one); 0 when not listening
// The Rivora's ids are even: the next transfer / request id to use in a command.
uint32_t tlink_net_next_request(void);
const TlinkNetPeer* tlink_net_peer(void); // the Tlender that is linked (valid after TLNE_WELCOME, main thread)
// A pairing kept for pair_id (name for tests): count and presence. Main thread.
uint32_t tlink_net_pair_count(void);
bool tlink_net_pair_has(const uint8_t pair_id[16]);

// --- Commands (any thread but the network thread; each returns at once; false = ring full (BUSY) or no link) ---
// A control message: payload copied when n <= 256 (inline), else use _owned.
bool tlink_net_post_msg(uint16_t type, uint32_t request, const void* payload, size_t n);
// buf (malloc'd by the caller, n bytes) is taken over and freed by the network thread; split into frames with MORE.
bool tlink_net_post_msg_owned(uint16_t type, uint32_t request, void* buf, size_t n);
// n blobs on disk (blob_paths[i], begin[i] as filled by the caller: model, item_id, total, hashes, kind, format, name, ext,
// flags). Each gets a fresh even transfer id, batch = *batch_out (the PULL's request id when answering one: pass it in
// *batch_out != 0, else a new one is made), and TLINK_SEND_LAST on the last. All or none. The files are the caller's
// (deleted by the caller on TLNE_SENT / TLNE_SEND_FAIL; ids come back in ids_out[i] when not NULL).
bool tlink_net_send_batch(const TlinkSendBegin* begin, const char* const* blob_paths, uint32_t n, uint32_t* batch_out,
                          uint32_t* ids_out);

// --- Counters of the main thread's own cost (the test: no allocation in the frame) ---
uint32_t tlink_net_frame_allocs(void);

// --- The simulator's side channel for the test (tlink_sim.c) ---
const char* tlink_sim_sas(void);     // the digits the simulated Tlender shows ("" until known)
void tlink_sim_go(void);             // the person on the Tlender side clicked: releases a "wait" step
void tlink_sim_reset(void);          // forgets the simulator's kept pairings (every slot)
uint32_t tlink_sim_pair_count(void);
// (R3) The "serve" step: the simulator stays connected and runs the steps the test posts one at a time ("quit" ends it);
// the item steps ("list_file", "changed_file", "send_item", "recv_item") read their files from the folder set here.
const char* tlink_sim_dir_set(const char* dir);
void tlink_sim_post(const char* step);
bool tlink_sim_done(void);                    // the posted step finished
bool tlink_sim_ok(void);                      // ... and passed
uint32_t tlink_sim_diffs(void);               // DIFF messages received
uint32_t tlink_sim_pulls(void);               // PULL messages received
const TlinkResult* tlink_sim_result(void);    // the last RESULT of "expect_result"
const TlinkSendBegin* tlink_sim_begin(void);  // the last SEND_BEGIN of "recv_item"
