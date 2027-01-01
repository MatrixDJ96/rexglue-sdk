/**
 * @file        rex/pgo.h
 * @brief       Saves the profile of an instrumented build (REXGLUE_PGO=GENERATE, Linux)
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#pragma once

#ifdef REXGLUE_PGO_GENERATE

#include <rex/platform.h>
#include <rex/types.h>

namespace rex::pgo {

/**
 * Adds the counters that each loaded SDK library collected since the last call to
 * rex-pgo-<signature of the library>.profraw next to the program, then resets them. The profile
 * runtime writes only at exit, so without calls a killed game loses its data. One thread at a time.
 *
 * @return How many libraries saved their profile.
 */
REX_API u32 WriteProfiles();

}  // namespace rex::pgo

#endif
