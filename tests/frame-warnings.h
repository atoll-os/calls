/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <glib.h>

#include <string.h>

/* GDK 4.24 can count a frame twice on an X server without a compositor, such as Xvfb: a clock that is started
 * while its frame is still being prepared asks for the timings of a frame that has none. That says nothing
 * about what is tested here, and every other warning still ends the test. The same goes for a popover that closes
 * while the server still answers the grab for it, and for one that opens in a headless mutter, which says twice
 * when a frame was shown. */
static inline gboolean
is_frame_warning (const char *message)
{
  return message &&
         (g_str_equal (message, "Unpaired ungrab call") ||
          g_str_has_prefix (message, "Duplicate call to gdk_frame_timings_presented()") ||
          g_str_has_prefix (message, "gdk_frame_timings_submitted() called on submitted frame") ||
          strstr (message, "gdk_frame_timings_throttling_hint: runtime check failed: "
                           "(self->result != GDK_FRAME_PREPARING)"));
}


static inline gboolean
is_fatal (const char     *domain,
          GLogLevelFlags  level,
          const char     *message,
          gpointer        unused)
{
  return !is_frame_warning (message);
}


static inline void
log_message (const char     *domain,
             GLogLevelFlags  level,
             const char     *message,
             gpointer        next)
{
  if (!is_frame_warning (message)) {
    ((GLogFunc) next) (domain, level, message, NULL);
    return;
  }

  /* Without this GLib ends the test after this function. It asks only then, and forgets it with every test */
  g_test_log_set_fatal_handler (is_fatal, NULL);
}


static inline GLogWriterOutput
write_message (GLogLevelFlags   level,
               const GLogField *fields,
               gsize            n_fields,
               gpointer         unused)
{
  for (gsize i = 0; i < n_fields; i++)
    if (g_str_equal (fields[i].key, "MESSAGE") && fields[i].length < 0 && is_frame_warning (fields[i].value))
      return G_LOG_WRITER_HANDLED;

  return g_log_writer_default (level, fields, n_fields, NULL);
}


/* GDK writes one of them with g_warning (), which goes to the writer function, and the other one with
 * g_warn_if_fail (), which goes to the handler that g_test_init () has set. So call this after it. */
static inline void
ignore_frame_warnings (void)
{
  GLogFunc next = g_log_set_default_handler (g_log_default_handler, NULL);

  g_log_set_default_handler (log_message, next);
  g_log_set_writer_func (write_message, NULL, NULL);
}
