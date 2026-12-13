/* Private drawing target. draw_init owns the master binding. */
#pragma once

#include <stdint.h>

typedef struct {
    uint8_t *pixels;
    uint16_t pitch, width, height;
} rip_surface_t;

rip_surface_t rip_master_surface(void);
/* A NULL pixel pointer restores the master. Callers must reapply the clip. */
void rip_select_surface(uint8_t *pixels, uint16_t width, uint16_t height);
