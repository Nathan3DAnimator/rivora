// (2026-11-26, lote 2) The game's automated tests (Unreal's Functional Tests / Automation): a Blueprint (or script) class
// with an Event Run Test is a test. Tools > Game Tests (and --game-tests [filter] on the command line) plays the level,
// spawns each test, runs its Event Run Test and waits: Assert True / Assert Equal (Float) that don't hold fail it, Finish
// Test ends it (passed or not), a test that ends with nothing waiting (no Delay, timer, Timeline) passes, one past its
// Time Limit (its float variable "Time Limit", else 10 s) fails. The report: each test's result and message (the window,
// the Output Log, a JUnit XML with --game-tests). notas-dev/blueprints.md "Testes do jogo".
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"

struct Editor;

enum { GT_WAITING = 0, GT_RUNNING, GT_PASSED, GT_FAILED };
typedef struct GameTestResult {
    char name[64];
    int state;           // GT_
    char msg[256];       // the first assert that failed, the Finish Test's message, "timed out"...
    uint32_t asserts, failed;
    double seconds;      // its game time
} GameTestResult;

// The nodes (bp_prog.inc): an assert of the actor e (outside a run: a warning in the Output Log), its Finish Test
void game_tests_assert(World* w, Entity e, bool ok, const char* msg);
void game_tests_finish(World* w, Entity e, bool passed, const char* msg);

// The run: the tests found now (the classes with Event Run Test whose name has filter; NULL or "": all), played one after
// another in the Play (started if it isn't, stopped at the end if it started it)
uint32_t game_tests_start(struct Editor* ed, const char* filter, double now);
void game_tests_frame(struct Editor* ed, double now); // every editor frame (the window's runs and --game-tests)
bool game_tests_running(void);
bool game_tests_done(uint32_t* passed, uint32_t* failed); // the last run finished: its counts
uint32_t game_tests_count(void);
const GameTestResult* game_tests_result(uint32_t i);
bool game_tests_write_junit(const char* path); // the last run as JUnit XML (CI)

bool* game_tests_show_flag(void); // Tools > Game Tests
void game_tests_window(struct Editor* ed, double now);

// --game-tests-selftest (the suite's game_tests): three tests made through the API (one passes, one fails an assert, one
// times out) run by the runner; the report must say the three. The setup, then the check after the run
bool game_tests_selftest_setup(struct Editor* ed);
bool game_tests_selftest_check(struct Editor* ed);
