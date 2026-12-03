// (2026-12-02, LINK Rivora <-> Tlender, stage R2) The network test as its own small program (CPU / loopback, no GPU, no
// window): the same tlink_test_run the editor's `--tlink-test` runs. Usage: re_test_tlink [--tlink-test] [temp_dir]
#include "../src/tlink.h"

#include <stdio.h>
#include <string.h>

int main(int argc, char** argv) {
    const char* tmp = "tlink_test_tmp";
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "--tlink-test")) tmp = argv[i];
    static char report[1 << 16];
    bool ok = tlink_test_run(tmp, report, sizeof report);
    fputs(report, stdout);
    printf(ok ? "tlink OK\n" : "tlink FAIL\n");
    return ok ? 0 : 1;
}
