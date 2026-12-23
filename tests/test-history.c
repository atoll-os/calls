/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-config.h"

#include "calls-call-record.h"
#include "calls-manager.h"
#include "calls-plugin-manager.h"
#include "calls-record-store.h"

#include <adwaita.h>
#include <call-ui.h>
#include <glib/gstdio.h>

static GtkApplication *app;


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


/* A call that was deleted from the history stays away, also when it was made since the start */
static void
test_delete_new_call (void)
{
  g_autoptr (CallsRecordStore) store = calls_record_store_new ();
  g_autoptr (CallsRecordStore) again = NULL;
  g_autoptr (CallsOrigin) origin = NULL;
  g_autoptr (CallsCallRecord) record = NULL;
  g_autoptr (GError) error = NULL;
  GListModel *list = calls_record_store_get_list_model (store);
  guint n;

  g_assert_true (calls_plugin_manager_load_plugin (calls_plugin_manager_get_default (), "dummy", &error));
  g_assert_no_error (error);
  spin (500);
  n = g_list_model_get_n_items (list);

  origin = g_list_model_get_item (calls_manager_get_origins (calls_manager_get_default ()), 0);
  calls_origin_dial (origin, "+4989123456");
  spin (500);
  calls_manager_hang_up_all_calls (calls_manager_get_default ());
  spin (500);
  g_assert_cmpuint (g_list_model_get_n_items (list), ==, n + 1);

  record = g_list_model_get_item (list, 0);
  g_signal_emit_by_name (record, "call-delete");
  spin (500);

  again = calls_record_store_new ();
  spin (500);
  g_assert_cmpuint (g_list_model_get_n_items (calls_record_store_get_list_model (again)), ==, n);
}


int
main (int   argc,
      char *argv[])
{
  g_autoptr (GError) error = NULL;
  int ret;

  g_test_init (&argc, &argv, NULL);
  gtk_init ();

  app = GTK_APPLICATION (adw_application_new ("org.gnome.Calls", G_APPLICATION_NON_UNIQUE));
  /* The boxes listen to this signal of CallsApplication */
  g_signal_new ("main-window-closed", ADW_TYPE_APPLICATION, G_SIGNAL_RUN_FIRST,
                0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  g_assert_true (g_application_register (G_APPLICATION (app), NULL, &error));
  g_assert_no_error (error);
  g_application_set_default (G_APPLICATION (app));
  cui_init (FALSE);
  g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);

  g_test_add_func ("/Calls/RecordStore/delete_new_call", test_delete_new_call);

  ret = g_test_run ();

  g_object_unref (app);
  return ret;
}
