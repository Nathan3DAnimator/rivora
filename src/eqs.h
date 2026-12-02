// (2026-11-26, Q24.2) The Environment Query System (notas-dev/ia.md "EQS"): Unreal's EQS, written here from the same ideas.
// An asset .rquery (JSON, versioned): one generator (a grid, a ring, points on the NavMesh, the actors of a class or a
// tag) around a context (the querier or its target), then tests (distance, angle, line of sight, path length, tag),
// each one a filter (items out) and / or a score (0-1 over the items, by its weight); the result: the best item, or one
// of the best quarter at random. A query runs on the async workers (the generation, the NavMesh's projections and path
// lengths, the distances, the angles, the tags), its lines of sight as one async trace batch (scene_query.h) the next
// frame; the game thread only gathers the contexts and gives the result: nothing heavy there. A query a frame per
// worker, the rest wait (time-sliced). Behavior Tree task Run EQS Query, State Tree task, Blueprint nodes; the AI
// Debug key (') draws the last queries' points by their score.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "ecs.h"

#define EQS_VERSION 1
#define EQS_NAME 32
#define EQS_MAX_TESTS 8
#define EQS_MAX_ITEMS 1024

enum { EQG_GRID = 0, EQG_RING, EQG_NAV_POINTS, EQG_ACTORS, EQG_COUNT };         // the generators
enum { EQC_QUERIER = 0, EQC_TARGET, EQC_TAGGED, EQC_COUNT };                    // the contexts (EQC_TAGGED: the actors with the test's tag)
enum { EQT_DISTANCE = 0, EQT_ANGLE, EQT_TRACE, EQT_PATH_LENGTH, EQT_TAG, EQT_COUNT }; // the tests
enum { EQP_FILTER_SCORE = 0, EQP_FILTER, EQP_SCORE };                           // what a test does
enum { EQR_BEST = 0, EQR_RANDOM_BEST_25 };                                       // the result
enum { EQS_RUNNING = 0, EQS_SUCCEEDED, EQS_FAILED, EQS_NONE };                   // a request's status

typedef struct EqsTest {
    uint8_t kind, purpose, context, prefer_greater; // prefer_greater: a score that grows with the value (else falls)
    uint8_t want_visible;  // EQT_TRACE: the filter keeps the items seen from the context (0: hidden from it)
    uint8_t pad[3];
    float min, max;        // the filter's range (max <= min: none); EQT_TRACE / EQT_TAG: pass or not
    float weight;          // the score times this
    char tag[EQS_NAME];    // EQT_TAG / EQC_TAGGED: a Gameplay Tag or a tag name
} EqsTest;

typedef struct EqsQuery {
    char name[64], path[700];
    uint32_t hash;
    uint8_t generator, gen_context, result, project; // project: the grid's / ring's points put on the NavMesh (dropped off it)
    float radius, spacing, inner;  // grid: half size and spacing; ring: outer and inner radius; points: radius (spacing: count)
    uint32_t rings, per_ring;      // the ring's
    char gen_tag[EQS_NAME];        // EQG_ACTORS: the class name or the tag
    EqsTest tests[EQS_MAX_TESTS];
    uint32_t ntests;
} EqsQuery;

void eqs_init(const char* content_root, bool make_defaults); // (ai_init's) the examples EQS_FindCover and EQS_Flee
EqsQuery* eqs_load(const char* vpath);
EqsQuery* eqs_query(uint32_t hash);
EqsQuery* eqs_query_name(const char* name);
uint32_t eqs_count(void);
EqsQuery* eqs_at(uint32_t i);
EqsQuery* eqs_create(const char* folder_vpath, const char* name);
bool eqs_save(EqsQuery* q);

// A query run: its request id (0: none: no such query, nothing free). target: the context EQC_TARGET (none: the
// querier's AI target, when it has one)
uint32_t eqs_run(World* w, const char* query, Entity querier, Entity target);
int eqs_status(uint32_t id);                                     // EQS_
bool eqs_result(uint32_t id, float out[3], Entity* actor, float* score); // the chosen item (false: not done, or none)
void eqs_release(uint32_t id);                                   // its slot back (else kept until 4 s after it ended)
void eqs_update(World* w);                                       // each frame, the main thread (ai_update): the steps
void eqs_end_play(void);

// The AI Debug key's view: the last few queries' items (where, score 0-1, filtered out: score < 0)
typedef void (*EqsPointFn)(void* user, const float p[3], float score, bool chosen);
void eqs_debug_points(EqsPointFn fn, void* user);
typedef struct EqsStats {
    uint32_t queries, items;     // done (all time), the last one's items
    double worker_ms, worker_ms_max; // the last query's on its worker, the most
    double main_ms, main_ms_max; // eqs_update on the main thread (this frame's, the most)
} EqsStats;
const EqsStats* eqs_stats(void);
