/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* The switch for call waiting, with a network that has it on, off, fixed, or not at all */

#include "calls-manager.h"
#include "calls-plugin-manager.h"
#include "calls-preferences-dialog.h"
#include "frame-warnings.h"

#include <adwaita.h>


static gboolean
on_timeout (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}


static void
spin (guint ms)
{
  gboolean done = FALSE;

  g_timeout_add (ms, on_timeout, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
}


static GtkWidget *
find (GtkWidget  *widget,
      const char *title)
{
  if (!gtk_widget_get_visible (widget))
    return NULL;
  if (ADW_IS_SWITCH_ROW (widget) &&
      g_str_equal (adw_preferences_row_get_title (ADW_PREFERENCES_ROW (widget)), title))
    return widget;
  if (GTK_IS_LABEL (widget) && g_str_equal (gtk_label_get_label (GTK_LABEL (widget)), title))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find (child, title);

    if (found)
      return found;
  }

  return NULL;
}


static GtkWidget *
open_preferences (const char *network)
{
  GtkWidget *window = adw_window_new ();

  if (network)
    g_setenv ("CALLS_DUMMY_CALL_WAITING", network, TRUE);
  else
    g_unsetenv ("CALLS_DUMMY_CALL_WAITING");
  gtk_window_set_default_size (GTK_WINDOW (window), 480, 720);
  gtk_window_present (GTK_WINDOW (window));
  adw_dialog_present (calls_preferences_dialog_new (), window);
  spin (400);

  return window;
}


/* What the network has is what the switch shows, and looking at it changes nothing */
static void
test_shown (void)
{
  static const struct { const char *network; gboolean active; } networks[] = {
    { "on", TRUE }, { "off", FALSE }, { "fixed", TRUE },
  };

  for (guint i = 0; i < G_N_ELEMENTS (networks); i++) {
    GtkWidget *window = open_preferences (networks[i].network);
    GtkWidget *row = find (window, "Call Waiting");

    g_assert_nonnull (row);
    g_assert_cmpint (adw_switch_row_get_active (ADW_SWITCH_ROW (row)), ==, networks[i].active);
    g_assert_cmpstr (g_getenv ("CALLS_DUMMY_CALL_WAITING"), ==, networks[i].network);
    gtk_window_destroy (GTK_WINDOW (window));
  }
}


static void
test_not_there (void)
{
  GtkWidget *window = open_preferences (NULL);

  g_assert_null (find (window, "Call Waiting"));
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
test_changed (void)
{
  GtkWidget *window = open_preferences ("off");
  GtkWidget *row = find (window, "Call Waiting");

  adw_switch_row_set_active (ADW_SWITCH_ROW (row), TRUE);
  g_assert_false (gtk_widget_get_sensitive (row));
  spin (300);
  g_assert_cmpstr (g_getenv ("CALLS_DUMMY_CALL_WAITING"), ==, "on");
  g_assert_true (gtk_widget_get_sensitive (row));
  g_assert_true (adw_switch_row_get_active (ADW_SWITCH_ROW (row)));
  g_assert_null (find (window, "Could not change call waiting"));

  adw_switch_row_set_active (ADW_SWITCH_ROW (row), FALSE);
  spin (300);
  g_assert_cmpstr (g_getenv ("CALLS_DUMMY_CALL_WAITING"), ==, "off");
  gtk_window_destroy (GTK_WINDOW (window));
}


/* It goes back to what is the case, and says so */
static void
test_refused (void)
{
  GtkWidget *window = open_preferences ("fixed");
  GtkWidget *row = find (window, "Call Waiting");

  adw_switch_row_set_active (ADW_SWITCH_ROW (row), FALSE);
  spin (300);
  g_assert_true (adw_switch_row_get_active (ADW_SWITCH_ROW (row)));
  g_assert_true (gtk_widget_get_sensitive (row));
  g_assert_nonnull (find (window, "Could not change call waiting"));
  gtk_window_destroy (GTK_WINDOW (window));
}


int
main (int   argc,
      char *argv[])
{
  g_autoptr (GError) error = NULL;

  g_test_init (&argc, &argv, NULL);
  ignore_frame_warnings ();
  gtk_init ();
  adw_init ();
  calls_manager_get_default ();
  g_assert_true (calls_plugin_manager_load_plugin (calls_plugin_manager_get_default (), "dummy", &error));
  g_assert_no_error (error);

  g_test_add_func ("/Calls/CallWaiting/shown", test_shown);
  g_test_add_func ("/Calls/CallWaiting/not_there", test_not_there);
  g_test_add_func ("/Calls/CallWaiting/changed", test_changed);
  g_test_add_func ("/Calls/CallWaiting/refused", test_refused);

  return g_test_run ();
}
