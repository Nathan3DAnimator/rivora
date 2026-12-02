// (2026-12-02, LINK Rivora <-> Tlender, stage R1) Unit test of tlink_proto.c: CPU only, no GPU, no window, no sockets.
// Vectors: SHA-256 (FIPS 180-2 "abc"), HMAC-SHA256 (RFC 4231 cases 1, 2, 6), X25519 (RFC 7748 5.2, 6.1 and the 1 000-less
// 1-iteration ladder), plus the handshake vector computed independently with Python's hashlib / hmac (notas-dev/
// link-tlender.md "Vetor do handshake"): the Tlender's T0 must reproduce the same bytes.
#include "../src/tlink_proto.h"
#include "../src/re_crypto.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

static int g_fail = 0, g_checks = 0;
#define CHECK(c) do { g_checks++; if (!(c)) { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static void hex(const char* s, uint8_t* out, size_t n) { if (re_hex_decode(s, out, n) != (int)n) { printf("bad hex in test\n"); exit(2); } }
static bool eqhex(const uint8_t* got, const char* want, size_t n) {
    uint8_t w[64];
    hex(want, w, n);
    return !memcmp(got, w, n);
}

static void test_crypto(void) {
    uint8_t out[32];
    CHECK(tlink_hash_bytes("abc", 3, out) && eqhex(out, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", 32));
    // RFC 4231 case 1
    uint8_t k1[20];
    memset(k1, 0x0b, 20);
    const void* p1[1] = { "Hi There" };
    size_t l1[1] = { 8 };
    tlink_hmac(k1, 20, p1, l1, 1, out);
    CHECK(eqhex(out, "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7", 32));
    // case 2, the data in two parts
    const void* p2[2] = { "what do ya want ", "for nothing?" };
    size_t l2[2] = { 16, 12 };
    tlink_hmac((const uint8_t*)"Jefe", 4, p2, l2, 2, out);
    CHECK(eqhex(out, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", 32));
    // case 6: a key longer than the block
    uint8_t k6[131];
    memset(k6, 0xaa, sizeof k6);
    const char* d6 = "Test Using Larger Than Block-Size Key - Hash Key First";
    const void* p6[1] = { d6 };
    size_t l6[1] = { strlen(d6) };
    tlink_hmac(k6, sizeof k6, p6, l6, 1, out);
    CHECK(eqhex(out, "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54", 32));
    uint8_t a[32], b[32];
    memset(a, 7, 32), memcpy(b, a, 32);
    CHECK(tlink_mac_equal(a, b));
    b[31] ^= 1;
    CHECK(!tlink_mac_equal(a, b));
    b[31] ^= 1, b[0] ^= 0x80;
    CHECK(!tlink_mac_equal(a, b));

    // X25519, RFC 7748 5.2 (first vector)
    uint8_t sc[32], u[32], r[32];
    hex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", sc, 32);
    hex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c", u, 32);
    CHECK(tlink_x25519_shared(sc, u, r) && eqhex(r, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552", 32));
    // 5.2 second vector
    hex("4b66e9d4d1b4673c5ad22691957d6af5c11b6421e0ea01d42ca4169e7918ba0d", sc, 32);
    hex("e5210f12786811d3f4b7959d0538ae2c31dbe7106fc03c3efc4cd549c715a493", u, 32);
    CHECK(tlink_x25519_shared(sc, u, r) && eqhex(r, "95cbde9476e8907d7aade45cb4b873f88b595a68799fa152e6f8f7647aac7957", 32));
    // the ladder, 1 iteration (k = u = 9)
    uint8_t k[32] = { 9 }, uu[32] = { 9 };
    CHECK(tlink_x25519_shared(k, uu, r) && eqhex(r, "422c8e7a6227d7bca1350b3e2bb7279f7897b87bb6854b783c60e80311ae3079", 32));
    // 6.1: Alice and Bob
    uint8_t ap[32], bp[32], apub[32], bpub[32], s1[32], s2[32];
    hex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", ap, 32);
    hex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", bp, 32);
    static const uint8_t BASE[32] = { 9 };
    CHECK(tlink_x25519_shared(ap, BASE, apub) && eqhex(apub, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", 32));
    CHECK(tlink_x25519_shared(bp, BASE, bpub) && eqhex(bpub, "de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f", 32));
    CHECK(tlink_x25519_shared(ap, bpub, s1) && tlink_x25519_shared(bp, apub, s2) && !memcmp(s1, s2, 32) &&
          eqhex(s1, "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", 32));
    // a low-order point (all zero, and the point of order 2) gives an all-zero secret: refused
    uint8_t zero[32] = { 0 }, one[32] = { 1 };
    CHECK(!tlink_x25519_shared(ap, zero, r));
    CHECK(!tlink_x25519_shared(ap, one, r));
    CHECK(!tlink_pub_plausible(zero) && tlink_pub_plausible(apub));
    // random keypairs agree
    uint8_t pa[32], pb[32], qa[32], qb[32];
    tlink_x25519_keypair(pa, qa), tlink_x25519_keypair(pb, qb);
    CHECK(tlink_x25519_shared(pa, qb, s1) && tlink_x25519_shared(pb, qa, s2) && !memcmp(s1, s2, 32));
    CHECK(!tlink_hash_is_zero(qa) && (pa[0] & 7) == 0 && (pa[31] & 0x80) == 0 && (pa[31] & 0x40));
    uint8_t r1[32], r2[32];
    CHECK(tlink_random(r1, 32) && tlink_random(r2, 32) && memcmp(r1, r2, 32) != 0);
    uint8_t uuid[16];
    CHECK(tlink_random_uuid(uuid) && (uuid[6] >> 4) == 4 && (uuid[8] >> 6) == 2);
    uint64_t id = 0;
    CHECK(tlink_random_id64(&id) && id != 0);
}

// The whole handshake vector (the same bytes go to the Tlender): nonces 00..1f / 20..3f, pair_id 40..4f, the RFC 7748
// 6.1 keys (Alice = the Tlender, Bob = the Rivora). Expected values computed with Python hashlib / hmac.
static void test_handshake_vector(void) {
    uint8_t cn[32], sn[32], pid[16], cpub[32], spub[32], sh[32], c[32], h[32], K[32], o[32];
    for (int i = 0; i < 32; i++) cn[i] = (uint8_t)i, sn[i] = (uint8_t)(32 + i);
    for (int i = 0; i < 16; i++) pid[i] = (uint8_t)(64 + i);
    hex("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", cpub, 32);
    hex("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f", spub, 32);
    hex("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", sh, 32);
    tlink_commitment(cpub, cn, c);
    CHECK(eqhex(c, "663936c090247aeda85afd2204214442329107ba9f5073e9ab9be8eb7a7a09d2", 32));
    CHECK(tlink_commitment_ok(c, cpub, cn));
    c[5] ^= 1;
    CHECK(!tlink_commitment_ok(c, cpub, cn));
    tlink_pair_derive(cn, sn, cpub, spub, sh, h, K);
    CHECK(eqhex(h, "32e43fb56faa8910b934d9e9005fc149beebdae7a06c63406ac94ec3c72bb1da", 32));
    CHECK(eqhex(K, "db60da886b01ac495d09f2a21524229a1b80d13aeb1d2ff5a5136f6fbaa8fbed", 32));
    char sas[8];
    tlink_sas(K, sas);
    CHECK(!strcmp(sas, "329 379"));
    tlink_confirm_mac(K, h, true, o);
    CHECK(eqhex(o, "8872f4e750168869323d50c38def6e45b4edf1b73e8517be72aa707b266263f4", 32));
    tlink_confirm_mac(K, h, false, o);
    CHECK(eqhex(o, "6c3c4fa856eb61222c982fe35794df3eb302f7a0a3a0981dbddbdeba2ab3b84f", 32));
    uint8_t pk[32];
    tlink_pair_key(K, pid, pk);
    CHECK(eqhex(pk, "b75265b918c154ebc8afc936eeea837c71adf0c60b726c6cf471bbfc54fe4a0f", 32));
    tlink_server_mac(pk, cn, sn, pid, o);
    CHECK(eqhex(o, "e247bfa57f1106614b78e0d3cee2016ec6e15a1718e5010c841a0308bfd21161", 32));
    tlink_client_mac(pk, cn, sn, pid, o);
    CHECK(eqhex(o, "75378da0d01bae1bda226ed4ecefbe93718f4b3624f366da937796032b50f0b4", 32));
    uint64_t uv = tlink_uv_item_id(0x1122334455667788ull);
    CHECK(uv == 0x998c74d6eb25c766ull && tlink_uv_item_id(0) == 0);
    // a different server nonce changes every value (no field is ignored)
    uint8_t sn2[32], h2[32], K2[32];
    memcpy(sn2, sn, 32), sn2[0] ^= 1;
    tlink_pair_derive(cn, sn2, cpub, spub, sh, h2, K2);
    CHECK(memcmp(h, h2, 32) && memcmp(K, K2, 32));
    // the SAS formatting: 7 chars, digits and one space
    CHECK(strlen(sas) == 7 && sas[3] == ' ');
    printf("handshake vector: SAS %s\n", sas);
}

static void test_frames(void) {
    TlinkErr e;
    TlinkFrame f = tlink_frame_make(TLINK_MSG_HELLO, 0, 1, sizeof(TlinkHello));
    CHECK(sizeof f == 16 && f.magic == TLINK_MAGIC);
    CHECK(!memcmp(&f.magic, "TLNK", 4)); // the bytes on the wire (little-endian): 'T' 'L' 'N' 'K'
    CHECK(tlink_frame_check(&f, TLINK_MAX_FRAME, &e) && e == TLINK_OK);
    TlinkFrame g = f;
    g.magic = 0x54544547; // "GET "
    CHECK(!tlink_frame_check(&g, TLINK_MAX_FRAME, &e) && e == TLINK_ERR_PROTO);
    g = f, g.type = 0;
    CHECK(!tlink_frame_check(&g, TLINK_MAX_FRAME, &e) && e == TLINK_ERR_PROTO);
    g = f, g.type = TLINK_MSG_COUNT;
    CHECK(!tlink_frame_check(&g, TLINK_MAX_FRAME, &e) && e == TLINK_ERR_PROTO);
    g = f, g.flags = 2;
    CHECK(!tlink_frame_check(&g, TLINK_MAX_FRAME, &e) && e == TLINK_ERR_PROTO);
    g = f, g.size = TLINK_MAX_FRAME + 1;
    CHECK(!tlink_frame_check(&g, 0xFFFFFFFFu, &e) && e == TLINK_ERR_TOO_BIG);
    g = f, g.size = 300; // a HELLO's limit is tighter during the handshake
    CHECK(!tlink_frame_check(&g, 256, &e) && e == TLINK_ERR_TOO_BIG);
    CHECK(tlink_frame_check(&f, 256, &e));
    CHECK(tlink_payload_size_ok(TLINK_MSG_HELLO, 216) && !tlink_payload_size_ok(TLINK_MSG_HELLO, 215));
    CHECK(tlink_payload_size_ok(TLINK_MSG_SEND_END, 0) && !tlink_payload_size_ok(TLINK_MSG_SEND_END, 1));
    CHECK(tlink_payload_size_ok(TLINK_MSG_LIST, 16) && !tlink_payload_size_ok(TLINK_MSG_LIST, 8));
    CHECK(tlink_payload_size_ok(TLINK_MSG_SEND_BEGIN, 384) && tlink_payload_size_ok(TLINK_MSG_RESULT, 256));
    CHECK(!tlink_payload_size_ok(99, 0));
    CHECK(tlink_msg_may_continue(TLINK_MSG_LIST) && !tlink_msg_may_continue(TLINK_MSG_HELLO));

    // HELLO
    TlinkHello h;
    memset(&h, 0, sizeof h);
    h.proto_max = 1, h.proto_min = 1, h.caps = TLINK_CAP_THUMBS, h.max_blob = 1u << 20, h.app = TLINK_APP_TLENDER;
    h.accept = TLINK_KIND_BIT(TLINK_KIND_ANIMATION) | TLINK_KIND_BIT(TLINK_KIND_TEXTURE);
    strcpy(h.app_name, "Tlender"), strcpy(h.app_version, "0.47");
    TlinkHello o;
    CHECK(tlink_hello_check(&h, sizeof h, &o, &e) && !strcmp(o.app_name, "Tlender"));
    CHECK(!tlink_hello_check(&h, sizeof h - 1, &o, &e) && e == TLINK_ERR_PROTO);
    TlinkHello bad = h;
    memset(bad.app_name, 'x', sizeof bad.app_name); // no NUL
    CHECK(!tlink_hello_check(&bad, sizeof bad, &o, &e));
    bad = h, bad.proto_min = 2;
    CHECK(!tlink_hello_check(&bad, sizeof bad, &o, &e));
    bad = h, bad.accept = 1;
    CHECK(!tlink_hello_check(&bad, sizeof bad, &o, &e));
    bad = h, bad.max_blob = 0;
    CHECK(!tlink_hello_check(&bad, sizeof bad, &o, &e));
    bad = h, bad.max_blob = 100ull << 30;
    CHECK(tlink_hello_check(&bad, sizeof bad, &o, &e) && o.max_blob == TLINK_MAX_BLOB_HARD);
    bad = h, bad.app = 9;
    CHECK(!tlink_hello_check(&bad, sizeof bad, &o, &e));
    bad = h, strcpy(bad.app_name, "a\x01z"); // a control char
    CHECK(!tlink_hello_check(&bad, sizeof bad, &o, &e));
    uint32_t proto = 0;
    CHECK(tlink_negotiate(1, 1, &proto, &e) && proto == 1);
    CHECK(tlink_negotiate(5, 1, &proto, &e) && proto == 1); // a newer peer that still speaks 1
    CHECK(!tlink_negotiate(5, 2, &proto, &e) && e == TLINK_ERR_VERSION); // it needs at least 2
    CHECK(!tlink_negotiate(0, 0, &proto, &e));

    // CHALLENGE
    TlinkChallenge c;
    memset(&c, 0, sizeof c);
    c.proto = 1, c.auth_mode = TLINK_AUTH_PAIR_KEY, c.max_blob = 1ull << 30;
    memset(c.server_mac, 1, 32);
    strcpy(c.project, "Farm");
    TlinkChallenge co;
    CHECK(tlink_challenge_check(&c, sizeof c, &co, &e));
    TlinkChallenge cb = c;
    memset(cb.server_mac, 0, 32);
    CHECK(!tlink_challenge_check(&cb, sizeof cb, &co, &e)); // PAIR_KEY without a server_mac
    cb = c, cb.auth_mode = TLINK_AUTH_PAIR_NEW;
    CHECK(!tlink_challenge_check(&cb, sizeof cb, &co, &e)); // PAIR_NEW without a server_pub
    memset(cb.server_pub, 2, 32);
    CHECK(tlink_challenge_check(&cb, sizeof cb, &co, &e));
    cb = c, cb.proto = 7;
    CHECK(!tlink_challenge_check(&cb, sizeof cb, &co, &e));
    TlinkAuth au;
    CHECK(tlink_auth_check(&c, sizeof(TlinkAuth), &au, &e) && !tlink_auth_check(&c, 63, &au, &e));

    // messages built
    TlinkError er;
    tlink_error_make(&er, TLINK_ERR_AUTH, true, "wrong mac");
    CHECK(er.code == TLINK_ERR_AUTH && er.fatal == 1 && !strcmp(er.detail, "wrong mac"));
    char longtxt[400];
    memset(longtxt, 'q', sizeof longtxt), longtxt[399] = 0;
    tlink_error_make(&er, TLINK_ERR_PROTO, false, longtxt);
    CHECK(strlen(er.detail) == 247);
    TlinkResult rs;
    uint8_t hh[32] = { 5 };
    tlink_result_make(&rs, TLINK_OK, TLINK_SAME, hh, "ok");
    CHECK(rs.content_hash[0] == 5 && rs.state == TLINK_SAME && !strcmp(rs.detail, "ok"));
    CHECK(!strcmp(tlink_err_name(TLINK_ERR_HASH), "HASH") && !strcmp(tlink_err_name((TlinkErr)999), "?"));
}

static void test_send_begin(void) {
    TlinkSendBegin b;
    TlinkErr e;
    memset(&b, 0, sizeof b);
    b.total = 1000, b.kind = TLINK_KIND_ANIMATION, b.format = TLINK_FMT_RASSET, b.batch = 2;
    memset(b.blob_hash, 3, 32);
    strcpy(b.name, "Walk"), strcpy(b.ext, "rasset");
    CHECK(tlink_send_begin_check(&b, 1u << 20, &e));
    TlinkSendBegin x = b;
    x.total = (1u << 20) + 1;
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e) && e == TLINK_ERR_TOO_BIG);
    x = b, strcpy(x.name, "Wa\nlk");
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e) && e == TLINK_ERR_BAD_NAME);
    x = b, x.name[0] = 0;
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e) && e == TLINK_ERR_BAD_NAME);
    x = b, x.batch = 0;
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e) && e == TLINK_ERR_PROTO);
    x = b, memset(x.blob_hash, 0, 32);
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e));
    x = b, strcpy(x.ext, "png");
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e) && e == TLINK_ERR_BAD_FORMAT);
    x = b, x.kind = TLINK_KIND_TEXTURE, x.format = TLINK_FMT_IMAGE, strcpy(x.ext, "PNG");
    CHECK(tlink_send_begin_check(&x, 1u << 20, &e));
    strcpy(x.ext, "dds");
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e) && e == TLINK_ERR_BAD_FORMAT);
    x = b, x.format = 9;
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e));
    x = b, x.udim = 5;
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e));
    x = b, x.flags = 0x80;
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e));
    x = b, x.total = 0;
    CHECK(!tlink_send_begin_check(&x, 1u << 20, &e));
    x = b, x.total = 5ull << 30;
    CHECK(!tlink_send_begin_check(&x, 8ull << 30, &e) && e == TLINK_ERR_TOO_BIG);

    // paths inside the model's folder
    CHECK(tlink_rel_path_ok("Animations/Walk.ranim") && tlink_rel_path_ok("a/b/c.png") && tlink_rel_path_ok("Mesh/Árvore.rskm"));
    CHECK(!tlink_rel_path_ok("") && !tlink_rel_path_ok("..\\x") && !tlink_rel_path_ok("../x") && !tlink_rel_path_ok("a/../b"));
    CHECK(!tlink_rel_path_ok("/abs") && !tlink_rel_path_ok("C:/x") && !tlink_rel_path_ok("a\\b") && !tlink_rel_path_ok("a//b"));
    CHECK(!tlink_rel_path_ok("a/") && !tlink_rel_path_ok("./a") && !tlink_rel_path_ok("CON") && !tlink_rel_path_ok("x/nul.txt"));
    CHECK(!tlink_rel_path_ok("a/b.") && !tlink_rel_path_ok("a/b ") && !tlink_rel_path_ok("a:b") && !tlink_rel_path_ok("x\x01y"));

    // image magic
    CHECK(tlink_image_magic_ok("\x89PNG\r\n\x1a\n", 8, "png") && !tlink_image_magic_ok("\x89PNG", 4, "png"));
    CHECK(tlink_image_magic_ok("\xFF\xD8\xFF\xE0", 4, "jpg") && !tlink_image_magic_ok("\x89PNG\r\n\x1a\n", 8, "jpg"));
    CHECK(tlink_image_magic_ok("\x76\x2f\x31\x01", 4, "exr") && tlink_image_magic_ok("#?RADIANCE", 10, "hdr"));
    uint8_t tga[18] = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 4, 0, 32, 0 };
    CHECK(tlink_image_magic_ok(tga, 18, "tga"));
    tga[16] = 7;
    CHECK(!tlink_image_magic_ok(tga, 18, "tga"));
    CHECK(!tlink_image_magic_ok("GIF89a", 6, "gif") && !tlink_image_magic_ok(NULL, 0, "png"));

    // the partial .rasset header
    uint8_t rh[64] = { 0 };
    memcpy(rh, "RASSET\0\0", 8);
    uint32_t ver = 1, flags = 1, src = 1;
    float mpu = 1.0f;
    memcpy(rh + 8, &ver, 4);
    memcpy(rh + 28, &mpu, 4);
    memcpy(rh + 32, &src, 4);
    memcpy(rh + 36, &flags, 4);
    char err[64];
    CHECK(tlink_rasset_partial_header_ok(rh, sizeof rh, err, sizeof err));
    flags = 0, memcpy(rh + 36, &flags, 4);
    CHECK(!tlink_rasset_partial_header_ok(rh, sizeof rh, err, sizeof err)); // not partial
    flags = 1, memcpy(rh + 36, &flags, 4);
    mpu = 0.01f, memcpy(rh + 28, &mpu, 4);
    CHECK(!tlink_rasset_partial_header_ok(rh, sizeof rh, err, sizeof err));
    CHECK(!tlink_rasset_partial_header_ok(rh, 10, err, sizeof err));
}

// ---- views ----
typedef struct Blob { uint64_t pad; uint8_t b[4096]; } Blob; // 8-aligned storage

static size_t build_list(Blob* bl, uint32_t flags) {
    uint8_t* p = bl->b;
    TlinkListHead h = { 1, 2, 0, flags };
    const char strs[] = "\0Tiger\0Walk\0Body";
    h.string_bytes = sizeof strs;
    TlinkModel m;
    memset(&m, 0, sizeof m);
    memset(m.uuid, 9, 16);
    m.name = 1, m.first_item = 0, m.item_count = 2;
    TlinkItem it[2];
    memset(it, 0, sizeof it);
    it[0].item_id = 11, it[0].kind = TLINK_KIND_ANIMATION, it[0].name = 7, it[0].parent = TLINK_NONE, memset(it[0].hash, 1, 32);
    it[1].item_id = 12, it[1].kind = TLINK_KIND_UV, it[1].name = 12, it[1].parent = 0, memset(it[1].hash, 2, 32);
    memcpy(p, &h, sizeof h), p += sizeof h;
    memcpy(p, &m, sizeof m), p += sizeof m;
    memcpy(p, it, sizeof it), p += sizeof it;
    memcpy(p, strs, sizeof strs), p += sizeof strs;
    return (size_t)(p - bl->b);
}

static void test_views(void) {
    Blob bl;
    char err[128];
    TlinkListView v;
    size_t n = build_list(&bl, 0);
    CHECK(tlink_list_view(bl.b, n, &v, err, sizeof err));
    CHECK(v.head->item_count == 2 && !strcmp(tlink_str(v.strings, v.string_bytes, v.models[0].name), "Tiger") &&
          !strcmp(tlink_str(v.strings, v.string_bytes, v.items[0].name), "Walk") &&
          !strcmp(tlink_str(v.strings, v.string_bytes, v.items[1].name), "Body"));
    CHECK(!strcmp(tlink_str(v.strings, v.string_bytes, 0), "") && !strcmp(tlink_str(v.strings, v.string_bytes, 9999), ""));
    CHECK(!tlink_list_view(bl.b, n - 1, &v, err, sizeof err));
    CHECK(!tlink_list_view(bl.b, n + 1, &v, err, sizeof err));
    CHECK(!tlink_list_view(bl.b, 8, &v, err, sizeof err));
    CHECK(!tlink_list_view(bl.b + 1, n, &v, err, sizeof err)); // unaligned
    n = build_list(&bl, 0);
    ((TlinkListHead*)bl.b)->model_count = TLINK_MAX_MODELS + 1;
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, 0);
    ((TlinkListHead*)bl.b)->item_count = 0xFFFFFFFFu; // a size that overflows 32 bits
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, 0);
    ((TlinkModel*)(bl.b + 16))->item_count = 3; // past the items
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, 0);
    ((TlinkItem*)(bl.b + 16 + 48))[1].parent = 2; // parent out of range
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, 0);
    ((TlinkItem*)(bl.b + 16 + 48))[0].name = 5000; // name offset out of the strings
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, 0);
    ((TlinkItem*)(bl.b + 16 + 48))[0].name = 8; // the middle of a string
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, 0);
    ((TlinkItem*)(bl.b + 16 + 48))[0].kind = 0;
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, 0);
    bl.b[n - 1] = 'x'; // the last string not terminated
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, 0);
    bl.b[n - 3] = 0x01; // a control char in a string
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, 0);
    bl.b[n - 3] = 0xC0, bl.b[n - 2] = 0xAF; // an overlong sequence
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, 0);
    ((TlinkItem*)(bl.b + 16 + 48))[0].flags = TLINK_ITEM_REMOVED; // only in a delta
    CHECK(!tlink_list_view(bl.b, n, &v, err, sizeof err));
    n = build_list(&bl, TLINK_LIST_DELTA);
    ((TlinkItem*)(bl.b + 16 + 48))[0].flags = TLINK_ITEM_REMOVED;
    CHECK(tlink_list_view(bl.b, n, &v, err, sizeof err));

    // DIFF
    uint8_t* p = bl.b;
    TlinkDiffHead dh = { 1, 1, 0, 0 };
    const char ds[] = "\0/Content/Tlender/Tiger\0Walk";
    dh.string_bytes = sizeof ds;
    TlinkDiffModel dm;
    memset(&dm, 0, sizeof dm);
    dm.verdict = TLINK_MODEL_KNOWN, dm.folder = 1, dm.first_row = 0, dm.row_count = 1;
    TlinkDiffRow dr;
    memset(&dr, 0, sizeof dr);
    dr.item_id = 5, dr.kind = TLINK_KIND_ANIMATION, dr.name = 24, dr.state = TLINK_CONFLICT, dr.reason = 0, dr.rv_asset = 0;
    memcpy(p, &dh, sizeof dh), p += sizeof dh;
    memcpy(p, &dm, sizeof dm), p += sizeof dm;
    memcpy(p, &dr, sizeof dr), p += sizeof dr;
    memcpy(p, ds, sizeof ds), p += sizeof ds;
    n = (size_t)(p - bl.b);
    TlinkDiffView dv;
    CHECK(tlink_diff_view(bl.b, n, &dv, err, sizeof err) && dv.rows[0].state == TLINK_CONFLICT &&
          !strcmp(tlink_str(dv.strings, dv.string_bytes, dv.models[0].folder), "/Content/Tlender/Tiger"));
    ((TlinkDiffRow*)(bl.b + 16 + 32))->state = TLINK_STATE_COUNT;
    CHECK(!tlink_diff_view(bl.b, n, &dv, err, sizeof err));
    ((TlinkDiffRow*)(bl.b + 16 + 32))->state = 0;
    ((TlinkDiffModel*)(bl.b + 16))->verdict = 9;
    CHECK(!tlink_diff_view(bl.b, n, &dv, err, sizeof err));
    ((TlinkDiffModel*)(bl.b + 16))->verdict = 1;
    ((TlinkDiffModel*)(bl.b + 16))->row_count = 2;
    CHECK(!tlink_diff_view(bl.b, n, &dv, err, sizeof err));

    // PULL
    p = bl.b;
    TlinkPullHead ph = { 2, 0 };
    const char ps[] = "\0Walk\0Run";
    ph.string_bytes = sizeof ps;
    TlinkRef rf[2];
    memset(rf, 0, sizeof rf);
    rf[0].item_id = 1, rf[0].kind = TLINK_KIND_ANIMATION, rf[0].name = 1;
    rf[1].kind = TLINK_KIND_TEXTURE, rf[1].name = 6;
    memcpy(p, &ph, sizeof ph), p += sizeof ph;
    memcpy(p, rf, sizeof rf), p += sizeof rf;
    memcpy(p, ps, sizeof ps), p += sizeof ps;
    n = (size_t)(p - bl.b);
    TlinkPullView pv;
    CHECK(tlink_pull_view(bl.b, n, &pv, err, sizeof err) && pv.head->count == 2 && !strcmp(tlink_str(pv.strings, pv.string_bytes, pv.refs[1].name), "Run"));
    CHECK(!tlink_pull_view(bl.b, n - 1, &pv, err, sizeof err));
    ((TlinkPullHead*)bl.b)->count = 3;
    CHECK(!tlink_pull_view(bl.b, n, &pv, err, sizeof err));
    ((TlinkPullHead*)bl.b)->count = 2;
    ((TlinkRef*)(bl.b + 8))[1].kind = 77;
    CHECK(!tlink_pull_view(bl.b, n, &pv, err, sizeof err));
}

static void test_state(void) {
    uint8_t A[32], B[32], C[32];
    memset(A, 1, 32), memset(B, 2, 32), memset(C, 3, 32);
    // base_src = A, base_local = B (the hash the Rivora kept)
    CHECK(tlink_state_of(true, true, A, A, B, B) == TLINK_SAME);
    CHECK(tlink_state_of(true, true, C, A, B, B) == TLINK_TL_NEWER);
    CHECK(tlink_state_of(true, true, A, A, C, B) == TLINK_RV_NEWER);
    CHECK(tlink_state_of(true, true, C, A, C, B) == TLINK_CONFLICT);
    CHECK(tlink_state_of(true, false, A, A, NULL, B) == TLINK_ONLY_TL);
    CHECK(tlink_state_of(false, true, NULL, A, B, B) == TLINK_ONLY_RV);
    CHECK(tlink_state_of(false, false, NULL, NULL, NULL, NULL) == TLINK_SAME);
    CHECK(tlink_state_of(true, true, A, NULL, B, NULL) == TLINK_CONFLICT); // never synced, both exist
    CHECK(tlink_state_of(true, true, NULL, A, B, B) == TLINK_PENDING);
    CHECK(tlink_state_of(true, true, A, A, NULL, B) == TLINK_PENDING);

    // the classification with its reasons
    TlinkClassifyCtx cx = { TLINK_KINDS_ALL, TLINK_KIND_BIT(TLINK_KIND_ANIMATION) | TLINK_KIND_BIT(TLINK_KIND_TEXTURE) | TLINK_KIND_BIT(TLINK_KIND_MESH), 1u << 20, 0 };
    TlinkItem it;
    memset(&it, 0, sizeof it);
    it.kind = TLINK_KIND_ANIMATION, it.item_id = 4;
    memcpy(it.hash, C, 32);
    TlinkStoreEntry e;
    memset(&e, 0, sizeof e);
    e.kind = TLINK_KIND_ANIMATION, e.item_id = 4;
    memcpy(e.base_src, A, 32), memcpy(e.base_local, B, 32);
    TlinkReason why;
    CHECK(tlink_classify_item(&it, &e, true, B, false, "Walk", &cx, &why) == TLINK_TL_NEWER && why == TLINK_REASON_NONE);
    CHECK(tlink_classify_item(&it, &e, true, B, true, "Walk", &cx, &why) == TLINK_CONFLICT); // unsaved edits count as a change
    memcpy(it.hash, A, 32);
    CHECK(tlink_classify_item(&it, &e, true, B, true, "Walk", &cx, &why) == TLINK_RV_NEWER && why == 0);
    memcpy(it.hash, C, 32);
    CHECK(tlink_classify_item(&it, &e, true, B, false, "Wa\nlk", &cx, &why) == TLINK_INCOMPATIBLE && why == TLINK_REASON_NAME);
    cx.accept_in = 0;
    CHECK(tlink_classify_item(&it, &e, true, B, false, "Walk", &cx, &why) == TLINK_INCOMPATIBLE && why == TLINK_REASON_KIND_OFF);
    cx.accept_in = TLINK_KINDS_ALL;
    it.size_hint = 2u << 20;
    CHECK(tlink_classify_item(&it, &e, true, B, false, "Walk", &cx, &why) == TLINK_INCOMPATIBLE && why == TLINK_REASON_TOO_BIG);
    it.size_hint = 0;
    e.flags = TLINK_ENTRY_LOCKED;
    CHECK(tlink_classify_item(&it, &e, true, B, false, "Walk", &cx, &why) == TLINK_INCOMPATIBLE && why == TLINK_REASON_LOCKED);
    e.flags = TLINK_ENTRY_SUPERSEDED;
    CHECK(tlink_classify_item(&it, &e, true, B, false, "Walk", &cx, &why) == TLINK_SAME && why == TLINK_REASON_SUPERSEDED);
    e.flags = 0;
    it.flags = TLINK_ITEM_HASH_PENDING;
    CHECK(tlink_classify_item(&it, &e, true, B, false, "Walk", &cx, &why) == TLINK_PENDING);
    it.flags = 0;
    // an item only in the Tlender, a skeleton the Rivora would send, a mesh replacing an object
    CHECK(tlink_classify_item(&it, NULL, false, NULL, false, "Walk", &cx, &why) == TLINK_ONLY_TL);
    TlinkItem sk = it;
    sk.kind = TLINK_KIND_SKELETON, memcpy(sk.hash, A, 32);
    TlinkStoreEntry se = e;
    se.kind = TLINK_KIND_SKELETON;
    CHECK(tlink_classify_item(&sk, &se, true, C, false, "Rig", &cx, &why) == TLINK_INCOMPATIBLE && why == TLINK_REASON_NOT_SUPPORTED);
    TlinkItem ms = it;
    ms.kind = TLINK_KIND_MESH, memcpy(ms.hash, A, 32);
    TlinkStoreEntry me = e;
    me.kind = TLINK_KIND_MESH;
    cx.hello_flags = TLINK_HELLO_MESH_NEW_ONLY;
    CHECK(tlink_classify_item(&ms, &me, true, C, false, "Body", &cx, &why) == TLINK_INCOMPATIBLE && why == TLINK_REASON_NOT_SUPPORTED);
    cx.hello_flags = 0;
    CHECK(tlink_classify_item(&ms, &me, true, C, false, "Body", &cx, &why) == TLINK_RV_NEWER);
    // an entry the Tlender no longer lists
    CHECK(tlink_classify_item(NULL, &e, true, B, false, NULL, &cx, &why) == TLINK_ONLY_RV);
    CHECK(tlink_rv_changed(&e, B, false) == false && tlink_rv_changed(&e, C, false) && tlink_rv_changed(&e, B, true));
}

static bool exists_cb(void* user, const char* name) {
    const char* const* taken = user;
    for (int i = 0; taken[i]; i++)
        if (!strcmp(taken[i], name)) return true;
    return false;
}

static void test_names2(void) {
    char o[128];
    TlinkSettings s;
    memset(&s, 0, sizeof s);
    CHECK(tlink_file_name("Tiger", &s, o, sizeof o) && !strcmp(o, "Tiger"));
    CHECK(tlink_file_name("a<b>c:d\"e/f\\g|h?i*j", &s, o, sizeof o) && !strcmp(o, "a_b_c_d_e_f_g_h_i_j"));
    CHECK(tlink_file_name("..\\x", &s, o, sizeof o) && !strchr(o, '\\') && !strcmp(o, ".._x"));
    CHECK(tlink_file_name("..", &s, o, sizeof o) && !strcmp(o, "Model"));
    CHECK(tlink_file_name(".", &s, o, sizeof o) && !strcmp(o, "Model"));
    CHECK(tlink_file_name("", &s, o, sizeof o) && !strcmp(o, "Model"));
    CHECK(tlink_file_name("Walk. . ", &s, o, sizeof o) && !strcmp(o, "Walk"));
    CHECK(tlink_file_name("CON", &s, o, sizeof o) && !strcmp(o, "_CON"));
    CHECK(tlink_file_name("com1.txt", &s, o, sizeof o) && !strcmp(o, "_com1.txt"));
    CHECK(tlink_file_name("Nul", &s, o, sizeof o) && !strcmp(o, "_Nul"));
    CHECK(tlink_file_name("LPT9", &s, o, sizeof o) && !strcmp(o, "_LPT9"));
    CHECK(tlink_file_name("COM0", &s, o, sizeof o) && !strcmp(o, "COM0")); // not a device
    CHECK(tlink_file_name("CONSOLE", &s, o, sizeof o) && !strcmp(o, "CONSOLE"));
    CHECK(tlink_file_name("a\x01\x7f" "b", &s, o, sizeof o) && !strcmp(o, "a__b"));
    char big[300];
    memset(big, 'k', sizeof big), big[299] = 0;
    CHECK(tlink_file_name(big, &s, o, sizeof o) && strlen(o) == 64);
    char u[300] = "";
    for (int i = 0; i < 40; i++) strcat(u, "\xC3\xA9"); // 40 x "é" = 80 bytes: cut at a boundary, 64 bytes
    CHECK(tlink_file_name(u, &s, o, sizeof o) && strlen(o) == 64);
    CHECK(!tlink_file_name("Tiger", &s, o, 5)); // out too small
    CHECK(tlink_file_name("Tiger", &s, o, 6));
    CHECK(tlink_file_name("bad\xFF" "x", &s, o, sizeof o) && !strcmp(o, "bad_x")); // invalid UTF-8 byte
    // rules
    s.rule_count = 2;
    strcpy(s.rules[0].from, "mixamorig:"), strcpy(s.rules[0].to, "");
    strcpy(s.rules[1].from, "DEF-"), strcpy(s.rules[1].to, "b_");
    CHECK(tlink_file_name("mixamorig:Hips", &s, o, sizeof o) && !strcmp(o, "Hips"));
    CHECK(tlink_file_name("DEF-spine", &s, o, sizeof o) && !strcmp(o, "b_spine"));

    // asset vpaths
    char v[256];
    CHECK(tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_ANIMATION, "Walk", false, NULL, v, sizeof v) &&
          !strcmp(v, "/Content/Tlender/Tiger/Animations/Walk.ranim"));
    CHECK(tlink_asset_vpath("/Content/Tlender/Tiger/", TLINK_KIND_MESH, "Body", true, NULL, v, sizeof v) &&
          !strcmp(v, "/Content/Tlender/Tiger/Mesh/Body.rskm"));
    CHECK(tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_MESH, "Body", false, NULL, v, sizeof v) &&
          !strcmp(v, "/Content/Tlender/Tiger/Mesh/Body.rmesh"));
    CHECK(tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_UV, "Body", true, NULL, v, sizeof v) &&
          !strcmp(v, "/Content/Tlender/Tiger/Mesh/Body.rskm"));
    CHECK(tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_SKELETON, "Body", false, NULL, v, sizeof v) &&
          !strcmp(v, "/Content/Tlender/Tiger/Mesh/Body.rskm"));
    CHECK(tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_MATERIAL, "Fur", false, NULL, v, sizeof v) &&
          !strcmp(v, "/Content/Tlender/Tiger/Materials/Fur.rmat"));
    CHECK(tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_TEXTURE, "T_Skin.1001", false, "jpg", v, sizeof v) &&
          !strcmp(v, "/Content/Tlender/Tiger/Textures/T_Skin.1001.jpg"));
    CHECK(!tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_ANIMATION, "..", false, NULL, v, sizeof v));
    CHECK(!tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_ANIMATION, "a/b", false, NULL, v, sizeof v));
    CHECK(!tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_ANIMATION, "a\\b", false, NULL, v, sizeof v));
    CHECK(!tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_ANIMATION, "", false, NULL, v, sizeof v));
    CHECK(!tlink_asset_vpath("/Content/../Tiger", TLINK_KIND_ANIMATION, "W", false, NULL, v, sizeof v));
    CHECK(!tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_TEXTURE, "W", false, "p/g", v, sizeof v));
    CHECK(!tlink_asset_vpath("Content/x", TLINK_KIND_ANIMATION, "W", false, NULL, v, sizeof v));
    CHECK(!tlink_asset_vpath("/Content/Tlender/Tiger", TLINK_KIND_ANIMATION, "Walk", false, NULL, v, 20));

    // unique folder names
    const char* taken[] = { "Tiger", "Tiger_2", NULL };
    CHECK(tlink_folder_unique("Tiger", exists_cb, (void*)taken, o, sizeof o) && !strcmp(o, "Tiger_3"));
    CHECK(tlink_folder_unique("Lion", exists_cb, (void*)taken, o, sizeof o) && !strcmp(o, "Lion"));
    CHECK(!tlink_folder_unique("Tiger", exists_cb, (void*)taken, o, 7));
}

#ifdef _WIN32
static void test_paths(const char* tmp) {
    char root[512], p[1024], model[512];
    snprintf(root, sizeof root, "%s\\tlink_proto_paths", tmp);
    snprintf(model, sizeof model, "%s\\Tiger", root);
    CreateDirectoryA(root, NULL);
    CreateDirectoryA(model, NULL);
    char outside[512];
    snprintf(outside, sizeof outside, "%s\\outside", root);
    CreateDirectoryA(outside, NULL);
    CHECK(tlink_path_inside(model, model));
    snprintf(p, sizeof p, "%s\\Animations\\Walk.ranim", model);
    CHECK(tlink_path_inside(model, p)); // not existing yet: the existing ancestor decides
    snprintf(p, sizeof p, "%s/Animations/Walk.ranim", model);
    CHECK(tlink_path_inside(model, p)); // forward slashes
    snprintf(p, sizeof p, "%s\\..\\outside\\x.bin", model);
    CHECK(!tlink_path_inside(model, p));
    snprintf(p, sizeof p, "%s\\Animations\\..\\..\\outside", model);
    CHECK(!tlink_path_inside(model, p));
    snprintf(p, sizeof p, "%s\\Animations\\..\\Mesh\\a.rmesh", model);
    CHECK(tlink_path_inside(model, p)); // ".." that stays inside
    snprintf(p, sizeof p, "%s_2\\x", model);
    CHECK(!tlink_path_inside(model, p)); // "Tiger_2" is not inside "Tiger"
    snprintf(p, sizeof p, "%s\\TIGER\\a.ranim", root);
    CHECK(tlink_path_inside(model, p)); // case-insensitive volume
    snprintf(p, sizeof p, "%s\\a.ranim:evil", model);
    CHECK(!tlink_path_inside(model, p)); // an alternate stream
    snprintf(p, sizeof p, "\\\\?\\%s\\a", model);
    CHECK(!tlink_path_inside(model, p)); // device path syntax
    CHECK(!tlink_path_inside(model, "") && !tlink_path_inside(NULL, model));
    // a junction inside the model that points outside: refused (mklink /J needs no privilege)
    char junction[512], cmd[1400];
    snprintf(junction, sizeof junction, "%s\\Link", model);
    snprintf(cmd, sizeof cmd, "cmd /c mklink /J \"%s\" \"%s\" >nul 2>&1", junction, outside);
    if (system(cmd) == 0) {
        snprintf(p, sizeof p, "%s\\file.bin", junction);
        CHECK(!tlink_path_inside(model, p));
        snprintf(p, sizeof p, "%s\\sub\\file.bin", junction);
        CHECK(!tlink_path_inside(model, p));
        snprintf(cmd, sizeof cmd, "cmd /c rmdir \"%s\" >nul 2>&1", junction); // removes the junction only
        system(cmd);
    } else printf("note: mklink /J unavailable, junction case skipped\n");
    RemoveDirectoryA(outside);
    RemoveDirectoryA(model);
    RemoveDirectoryA(root);
}
#endif

static void test_store(const char* tmp) {
    char path[1024], err[128];
    snprintf(path, sizeof path, "%s/tlink_proto_store/Tiger/.tlink/manifest.rtlink", tmp);
    uint8_t uuid[16], bs[32], bl[32];
    memset(uuid, 7, 16), memset(bs, 1, 32), memset(bl, 2, 32);
    TlinkStore st;
    CHECK(tlink_store_init(&st, uuid));
    st.head.model_name = tlink_store_str(&st, "Tiger", NULL);
    st.head.file_name = tlink_store_str(&st, "Tiger Female.tlend", NULL);
    st.head.folder = tlink_store_str(&st, "/Content/Tlender/Tiger", NULL);
    memset(st.head.file_uid, 8, 16);
    for (int i = 0; i < 200; i++) { // beyond the first block: it grows
        char nm[32], as[96];
        snprintf(nm, sizeof nm, "Anim%03d", i);
        snprintf(as, sizeof as, "/Content/Tlender/Tiger/Animations/%s.ranim", nm);
        CHECK(tlink_store_add(&st, 1000 + (uint64_t)i, TLINK_KIND_ANIMATION, nm, as, i == 5 ? TLINK_ENTRY_LOCKED : 0, bs, bl, 1700000000ull) == i);
    }
    CHECK(st.head.entry_count == 200);
    CHECK(tlink_store_add(&st, 1, 0, "x", "y", 0, bs, bl, 0) == -1); // kind NONE refused
    CHECK(tlink_store_find(&st, TLINK_KIND_ANIMATION, 1005, NULL) == 5);
    CHECK(tlink_store_find(&st, TLINK_KIND_ANIMATION, 0, "Anim042") == 42);
    CHECK(tlink_store_find(&st, TLINK_KIND_TEXTURE, 1005, NULL) == -1);
    CHECK(tlink_store_find(&st, TLINK_KIND_ANIMATION, 99999, "nope") == -1);
    CHECK(tlink_store_save(path, &st, err, sizeof err));
    TlinkStore ld;
    CHECK(tlink_store_load(path, &ld, err, sizeof err));
    CHECK(ld.head.entry_count == 200 && !memcmp(ld.head.uuid, uuid, 16) && ld.head.version == TLINK_STORE_VERSION && ld.head.updated_unix > 1700000000ull);
    CHECK(!strcmp(tlink_store_string(&ld, ld.head.model_name), "Tiger") && !strcmp(tlink_store_string(&ld, ld.head.folder), "/Content/Tlender/Tiger") &&
          !memcmp(ld.head.file_uid, st.head.file_uid, 16));
    CHECK(ld.entries[5].flags == TLINK_ENTRY_LOCKED && ld.entries[199].item_id == 1199 && !memcmp(ld.entries[3].base_local, bl, 32) &&
          !strcmp(tlink_store_string(&ld, ld.entries[199].asset), "/Content/Tlender/Tiger/Animations/Anim199.ranim"));
    CHECK(tlink_store_find(&ld, TLINK_KIND_ANIMATION, 0, "Anim100") == 100);
    // a loaded store takes more entries
    CHECK(tlink_store_add(&ld, 2000, TLINK_KIND_TEXTURE, "T.png", "/Content/Tlender/Tiger/Textures/T.png", 0, bs, bl, 5) == 200 && ld.head.entry_count == 201);
    CHECK(tlink_store_save(path, &ld, err, sizeof err));
    tlink_store_free(&ld);
    CHECK(ld.entries == NULL);
    // damaged files are refused, never trusted
    FILE* f = fopen(path, "rb");
    CHECK(f != NULL);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* raw = (uint8_t*)malloc((size_t)sz);
    CHECK(fread(raw, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);
    char bad[1100];
    snprintf(bad, sizeof bad, "%s/tlink_proto_store/bad.rtlink", tmp);
    struct { const char* what; long cut; long at; uint8_t val; } cases[] = {
        { "truncated", sz - 3, -1, 0 }, { "magic", sz, 0, 'X' }, { "version 0", sz, 8, 0 }, { "version 9", sz, 8, 9 },
        { "entry kind", sz, 80 + 8, 0 },  // entries[0].kind = 0 (low byte)
        { "entry name", sz, 80 + 13, 0x7F }, // entries[0].tl_name offset huge
    };
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        uint8_t* cp = (uint8_t*)malloc((size_t)sz);
        memcpy(cp, raw, (size_t)sz);
        if (cases[i].at >= 0) cp[cases[i].at] = cases[i].val;
        FILE* g = fopen(bad, "wb");
        fwrite(cp, 1, (size_t)cases[i].cut, g);
        fclose(g);
        TlinkStore x;
        bool ok = tlink_store_load(bad, &x, err, sizeof err);
        if (ok) { printf("store case accepted: %s\n", cases[i].what); tlink_store_free(&x); }
        CHECK(!ok);
        free(cp);
    }
    // the entry-count lie: a count that would not fit the file
    uint8_t* cp = (uint8_t*)malloc((size_t)sz);
    memcpy(cp, raw, (size_t)sz);
    uint32_t big = 0xFFFFFFFFu;
    memcpy(cp + 12, &big, 4);
    FILE* g = fopen(bad, "wb");
    fwrite(cp, 1, (size_t)sz, g);
    fclose(g);
    TlinkStore x;
    CHECK(!tlink_store_load(bad, &x, err, sizeof err));
    free(cp);
    free(raw);
    CHECK(!tlink_store_load("Z:/does/not/exist.rtlink", &x, err, sizeof err));
    remove(bad);
    remove(path);
    tlink_store_free(&st);
}

static void test_verdict(void) {
    TlinkKnownModel k[3];
    memset(k, 0, sizeof k);
    memset(k[0].uuid, 1, 16), strcpy(k[0].model_name, "Tiger"), strcpy(k[0].file_name, "Tiger Female.tlend"), memset(k[0].file_uid, 5, 16);
    strcpy(k[0].folder, "/Content/Tlender/Tiger");
    memset(k[1].uuid, 2, 16), strcpy(k[1].model_name, "Lion");
    strcpy(k[2].model_name, "Farm"); // a folder without a store: zero uuid
    uint8_t u1[16], u9[16], z[16] = { 0 }, f5[16];
    memset(u1, 1, 16), memset(u9, 9, 16), memset(f5, 5, 16);
    int idx;
    CHECK(tlink_model_verdict(u1, "Renamed", "x.tlend", z, k, 3, false, &idx) == TLINK_MODEL_KNOWN && idx == 0); // the uuid survives renames
    CHECK(tlink_model_verdict(u9, "Tiger", "x.tlend", z, k, 3, false, &idx) == TLINK_MODEL_ADOPT_ASK && idx == 0); // same name
    CHECK(tlink_model_verdict(u9, "tiger", "x.tlend", z, k, 3, false, &idx) == TLINK_MODEL_ADOPT_ASK); // case-insensitive
    CHECK(tlink_model_verdict(u9, "Other", "Tiger Female.tlend", z, k, 3, false, &idx) == TLINK_MODEL_ADOPT_ASK && idx == 0); // same file name
    CHECK(tlink_model_verdict(u9, "Other", "o.tlend", f5, k, 3, false, &idx) == TLINK_MODEL_ADOPT_ASK && idx == 0); // same file uid
    CHECK(tlink_model_verdict(u9, "Farm", "", z, k, 3, false, &idx) == TLINK_MODEL_ADOPT_ASK && idx == 2); // a plain folder
    CHECK(tlink_model_verdict(u9, "Zebra", "z.tlend", z, k, 3, false, &idx) == TLINK_MODEL_NEW && idx == -1);
    CHECK(tlink_model_verdict(u9, "Zebra", "", z, k, 3, false, NULL) == TLINK_MODEL_NEW);
    CHECK(tlink_model_verdict(z, "Zebra", "z", z, k, 3, false, &idx) == TLINK_MODEL_NEW); // a zero uuid never matches a zero uuid
    CHECK(tlink_model_verdict(z, "Farm", "z", z, k, 3, false, &idx) == TLINK_MODEL_ADOPT_ASK && idx == 2);
    CHECK(tlink_model_verdict(u1, "Tiger", "", z, k, 3, true, &idx) == TLINK_MODEL_IGNORED && idx == -1);
    CHECK(tlink_model_verdict(u9, "Zebra", "", z, NULL, 0, false, &idx) == TLINK_MODEL_NEW);
}

int main(int argc, char** argv) {
    const char* tmp = argc > 1 ? argv[1] : ".";
#ifdef _WIN32
    CreateDirectoryA(tmp, NULL);
#endif
    test_crypto();
    test_handshake_vector();
    test_frames();
    test_send_begin();
    test_views();
    test_state();
    test_names2();
#ifdef _WIN32
    test_paths(tmp);
#endif
    test_store(tmp);
    test_verdict();
    printf("tlink_proto: %d checks, %d failed\n", g_checks, g_fail);
    if (g_fail) return 1;
    printf("tlink_proto OK\n");
    return 0;
}
