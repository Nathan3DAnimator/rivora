// (2026-12-02, LINK Rivora <-> Tlender, R3) The network test's small program links without the core (the worker needs the
// engine's asset code): these answer for it. The core's cases run in `realengine --tlink-test` (tlink_apply_test.c).
#include "../src/tlink_core.h"

void tlink_core_start(const TlinkHost* host, const TlinkSettings* s) { (void)host, (void)s; }
void tlink_core_stop(void) {}
void tlink_core_settings(const TlinkSettings* s) { (void)s; }
void tlink_core_event(TlinkNetEvent* ev) { (void)ev; }
void tlink_core_frame(double now) { (void)now; }
