// (2026-11-26, N22/N27/N28, builder-basic) --realism-test <dof|fog|dust> (realism_test.c): the realism plan's items with
// their GPU cost at High, Epic and Cinematic against the plan's budget
// (2026-11-27, N24-N26) three more modes, each: the item off = the frame's hash equal to before (bit-identical), on = the
// effect measured, its GPU ms <= the plan's (High / Epic / Cinematic), the main pass's shader_spill unchanged:
//   skyocc   a valley in a heightfield: farview_sky_at at its floor 0.55..0.8 and on a crest > 0.95; the floor's sky
//            light darker by that share (+-10%); Field Haze 0 = the fog unchanged, > 0 over dry soil thicker far away
//   fineocc  a rough metal sphere in a dark corner: its indirect specular 30%+ lower with GI_SPEC_OCC, lit side within 2%;
//            a headlight (no Cast Shadows) at night: the contact shadow under a wheel present with GI_CONTACT_LOCAL; the
//            sun's penumbra 2 m behind an edge = 2 m x tan(vsm_sun_angle) +-25% (VSM and the traced sun alike)
//   tone     a sunlit yard under a bright sky: Local Tone 1 lifts the shadow's mean 0.5+ stop, the sky's mean within
//            0.1 stop; Structure 1 raises the ground's local contrast, the sky's unchanged; render_flicker no worse
#pragma once
#include <stdbool.h>

struct Editor;
bool realism_test_setup(struct Editor* ed, const char* mode);
bool realism_test_check(struct Editor* ed);
