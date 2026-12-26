/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-in-app-notification.h"

#include <adwaita.h>

static GtkLabel *
find_label (GtkWidget  *widget,
            const char *text)
{
  if (GTK_IS_LABEL (widget) &&
      g_strcmp0 (gtk_label_get_text (GTK_LABEL (widget)), text) == 0)
    return GTK_LABEL (widget);

  for (GtkWidget *child = gtk_widget_get_first_child (widget);
       child;
       child = gtk_widget_get_next_sibling (child)) {
    GtkLabel *label = find_label (child, text);

    if (label)
      return label;
  }

  return NULL;
}


/* The text can hold what a tel: link on a web page says */
static void
test_plain_text (void)
{
  const char *messages[] = {
    "Not a number",
    "<b>112</b>",
    "<span size=\"1\">1</span> &amp; 2",
    "a < b & c",
  };

  for (guint i = 0; i < G_N_ELEMENTS (messages); i++) {
    GtkWidget *overlay = g_object_ref_sink (adw_toast_overlay_new ());

    calls_in_app_notification_show (ADW_TOAST_OVERLAY (overlay), messages[i]);
    g_assert_nonnull (find_label (overlay, messages[i]));
    g_object_unref (overlay);
  }
}


int
main (int   argc,
      char *argv[])
{
  g_test_init (&argc, &argv, NULL);
  adw_init ();

  g_test_add_func ("/Calls/in-app-notification/plain_text", test_plain_text);

  return g_test_run ();
}
