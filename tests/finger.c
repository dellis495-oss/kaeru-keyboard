/* SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * Test tool: moves a pretend pointer on the test screen. Commands, one per line:
 * tap X Y | hold X Y MS | drag X Y X2 Y2 | sleep MS */
#include "wlr-virtual-pointer-unstable-v1-client-protocol.h"
#include <wayland-client.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define WIDTH 480
#define HEIGHT 1040

static struct zwlr_virtual_pointer_manager_v1 *manager;
static struct zwlr_virtual_pointer_v1 *pointer;
static struct wl_display *display;

static void
on_global (void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
  if (strcmp (interface, zwlr_virtual_pointer_manager_v1_interface.name) == 0)
    manager = wl_registry_bind (registry, name, &zwlr_virtual_pointer_manager_v1_interface, 1);
}
static void on_remove (void *data, struct wl_registry *registry, uint32_t name) { }
static const struct wl_registry_listener listener = { on_global, on_remove };

static uint32_t
now (void)
{
  struct timespec t;
  clock_gettime (CLOCK_MONOTONIC, &t);
  return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void
settle (int ms)
{
  wl_display_roundtrip (display);
  usleep (ms * 1000);
}

static void
move (int x, int y)
{
  zwlr_virtual_pointer_v1_motion_absolute (pointer, now (), x, y, WIDTH, HEIGHT);
  zwlr_virtual_pointer_v1_frame (pointer);
  settle (12);
}

static void
button (int down)
{
  zwlr_virtual_pointer_v1_button (pointer, now (), 0x110, down);
  zwlr_virtual_pointer_v1_frame (pointer);
  settle (18);
}

int
main (void)
{
  char line[128];
  int x, y, x2, y2, ms;

  display = wl_display_connect (NULL);
  if (!display)
    return 1;
  wl_registry_add_listener (wl_display_get_registry (display), &listener, NULL);
  wl_display_roundtrip (display);
  if (!manager)
    return 1;
  pointer = zwlr_virtual_pointer_manager_v1_create_virtual_pointer (manager, NULL);
  while (fgets (line, sizeof line, stdin)) {
    if (sscanf (line, "tap %d %d", &x, &y) == 2) {
      move (x, y); button (1); button (0);
    } else if (sscanf (line, "hold %d %d %d", &x, &y, &ms) == 3) {
      move (x, y); button (1); settle (ms); button (0);
    } else if (sscanf (line, "drag %d %d %d %d", &x, &y, &x2, &y2) == 4) {
      move (x, y); button (1);
      for (int i = 1; i <= 20; i++)
        move (x + (x2 - x) * i / 20, y + (y2 - y) * i / 20);
      button (0);
    } else if (sscanf (line, "sleep %d", &ms) == 1) {
      settle (ms);
    }
    puts ("ok");
    fflush (stdout);
  }
  return 0;
}
