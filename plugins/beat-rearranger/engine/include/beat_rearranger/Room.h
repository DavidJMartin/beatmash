#pragma once
// Room: a short shared reverb, so rearranged hits sound like they're in one space.

#include "beat_rearranger/Arrangement.h"
#include "beat_rearranger/Loop.h"
#include "beat_rearranger/Renderer.h"

namespace beat_rearranger {

// Runs one pass of the arrangement (at the loop's own tempo) through a small reverb and
// stores the result in the arrangement, so playback stays a pure function of the beat. Does nothing
// at room 0. Call it after buildArrangement; not on the audio thread.
void addRoom(const Loop& loop, Arrangement& arr, const RenderSettings& settings = {});

} // namespace beat_rearranger
