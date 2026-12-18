#pragma once
#include <stdint.h>
#include "fnaf_assets.h"

// Render one complete 160x128 frame (big-endian RGB565) into backbuffer `fb`.
// Called exclusively from Core 1 render_task.
void renderer_draw_frame(uint16_t *fb, const RenderSnapshot *s, uint32_t fps);
