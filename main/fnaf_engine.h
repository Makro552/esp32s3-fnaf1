#pragma once
#include <stdint.h>
#include "fnaf_assets.h"
#include "input.h"

// Initialize FNaF 1 simulation engine and thread-safe snapshot lock.
void fnaf_engine_init(void);

// Advance simulation by dt_us (called from Core 0 logic task at ~100 Hz).
void fnaf_engine_tick(int64_t now_us, const InputEvent *ev);

// Copy the latest consistent game state for Core 1 rendering.
void fnaf_engine_get_snapshot(RenderSnapshot *out_snap);
