// rivora_pak: Content.rpak from the command line (rpak.h): pack / verify / list / extract.
//   rivora_pak pack <folder> <out.rpak> [--key <private key file>] [--codec zstd|deflate|store] [--level N] [--chunk-log2 N]
//   rivora_pak verify <pack.rpak> [--pub <hex public key>]... [--policy dev|optional|required]   (every chunk hashed)
//   rivora_pak list <pack.rpak>
//   rivora_pak extract <pack.rpak> <folder>
// The private key is only ever read from the file (or REALENGINE_PAK_KEY's file), into a stack buffer that is zeroed.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform.h"
#include "platform_files.h"
#include "re_crypto.h"
#include "rpak.h"

#define TOOL_ROOT "/__rpak"

static int usage(void) {
    fprintf(stderr,
            "uso: rivora_pak pack <pasta> <saida.rpak> [--key <arquivo>] [--codec zstd|deflate|store] [--level N]\n"
            "     rivora_pak verify <pacote> [--pub <hex>]... [--policy dev|optional|required]\n"
            "     rivora_pak list <pacote>\n"
            "     rivora_pak extract <pacote> <pasta>\n");
    return 2;
}

typedef struct Lister { char dir[1100]; const char* out; unsigned files; bool extract, ok; } Lister;
static void walk_into(Lister* l);
static void on_item(void* user, const ReDirEntry* e) {
    Lister* l = user;
    char save[1100];
    memcpy(save, l->dir, sizeof save);
    size_t dl = strlen(l->dir);
    snprintf(l->dir + dl, sizeof l->dir - dl, "/%s", e->name);
    if (e->is_dir) {
        walk_into(l);
    } else {
        l->files++;
        const char* rel = l->dir + strlen(TOOL_ROOT) + 1;
        if (!l->extract) {
            printf("%12llu  %s\n", (unsigned long long)e->size, rel);
        } else {
            uint64_t n = 0;
            uint8_t* b = rpak_read(l->dir, &n);
            char to[2300], folder[2300];
            snprintf(to, sizeof to, "%s/%s", l->out, rel);
            snprintf(folder, sizeof folder, "%s", to);
            char* cut = strrchr(folder, '/');
            if (cut) *cut = 0, re_make_dirs(folder);
            FILE* f = b || !e->size ? re_fopen(to, "wb") : NULL;
            if (!f || (n && fwrite(b, 1, (size_t)n, f) != n)) {
                fprintf(stderr, "falha em %s\n", rel);
                l->ok = false;
            }
            if (f) fclose(f);
            free(b);
        }
    }
    memcpy(l->dir, save, sizeof save);
}
static void walk_into(Lister* l) { rpak_walk(l->dir, on_item, l); }

static int cmd_pack(int argc, char** argv) {
    if (argc < 4) return usage();
    RpakBuildOptions o = { RPAK_CODEC_ZSTD, 0, 0, 0, NULL, NULL, NULL, NULL, NULL };
    for (int i = 4; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--key")) o.key_path = argv[i + 1];
        else if (!strcmp(argv[i], "--codec")) o.codec = !strcmp(argv[i + 1], "store") ? RPAK_CODEC_STORE : !strcmp(argv[i + 1], "deflate") ? RPAK_CODEC_DEFLATE : RPAK_CODEC_ZSTD;
        else if (!strcmp(argv[i], "--level")) o.level = atoi(argv[i + 1]);
        else if (!strcmp(argv[i], "--chunk-log2")) o.chunk_log2 = (uint32_t)atoi(argv[i + 1]);
        else return usage();
    }
    RpakStats st;
    if (!rpak_build(argv[2], argv[3], &o, &st)) {
        fprintf(stderr, "falha ao empacotar %s\n", argv[2]);
        return 1;
    }
    printf("%u arquivos, %u chunks, %.1f -> %.1f MB em %.0f ms (%s)\n", st.files, st.chunks, (double)st.raw / 1048576.0,
           (double)st.packed / 1048576.0, st.ms, st.signed_ ? "assinado" : "sem assinatura");
    return 0;
}

static int cmd_verify(int argc, char** argv) {
    if (argc < 3) return usage();
    RpakTrust t;
    memset(&t, 0, sizeof t);
    memcpy(t.magic, "RIVORA-PAKTRUST", 16);
    t.version = 1;
    RpakSigPolicy policy = RPAK_SIG_OPTIONAL;
    for (int i = 3; i + 1 < argc; i += 2) {
        if (!strcmp(argv[i], "--pub") && t.key_count < RPAK_MAX_TRUST_KEYS) {
            if (re_hex_decode(argv[i + 1], t.keys[t.key_count], RPAK_PUB_LEN) < 0) {
                fprintf(stderr, "chave publica invalida\n");
                return 2;
            }
            t.key_count++;
        } else if (!strcmp(argv[i], "--policy")) {
            policy = !strcmp(argv[i + 1], "dev") ? RPAK_SIG_DEV : !strcmp(argv[i + 1], "required") ? RPAK_SIG_REQUIRED : RPAK_SIG_OPTIONAL;
        } else return usage();
    }
    RpakOpenInfo info;
    RpakMount* m = rpak_mount_ex(argv[2], TOOL_ROOT, policy, &t, true, &info);
    if (!m) {
        printf("FALHOU: %s\n", argv[2]);
        return 1;
    }
    printf("OK: v%u, %u arquivos, %s, todos os chunks conferem (%.0f ms)\n", info.version, info.files,
           info.trusted ? "assinatura confiavel" : (info.signed_ ? "assinatura NAO confiavel" : "sem assinatura"), info.ms);
    rpak_unmount(m);
    return 0;
}

static int cmd_walk(int argc, char** argv, bool extract) {
    if (argc < (extract ? 4 : 3)) return usage();
    RpakMount* m = rpak_mount_ex(argv[2], TOOL_ROOT, RPAK_SIG_DEV, NULL, false, NULL);
    if (!m) return 1;
    Lister l = { TOOL_ROOT, extract ? argv[3] : NULL, 0, extract, true };
    walk_into(&l);
    printf("%u arquivos\n", l.files);
    rpak_unmount(m);
    return l.ok ? 0 : 1;
}

int main(int argc, char** argv) {
    if (argc < 2) return usage();
    if (!strcmp(argv[1], "pack")) return cmd_pack(argc, argv);
    if (!strcmp(argv[1], "verify")) return cmd_verify(argc, argv);
    if (!strcmp(argv[1], "list")) return cmd_walk(argc, argv, false);
    if (!strcmp(argv[1], "extract")) return cmd_walk(argc, argv, true);
    return usage();
}
