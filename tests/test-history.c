/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-config.h"

#include "calls-call-record.h"
#include "calls-history-box.h"
#include "calls-history-model.h"
#include "calls-history-row.h"
#include "calls-manager.h"
#include "calls-new-call-box.h"
#include "calls-plugin-manager.h"
#include "calls-record-store.h"
#include "calls-util.h"

#include <adwaita.h>
#include <call-ui.h>
#include <glib/gstdio.h>

#ifdef HAVE_PRIEL
#include <priel.h>
#endif

static GtkApplication *app;
#ifdef HAVE_PRIEL
static gboolean had_sms_app;    /* from the system */
#endif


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


/* @days and @minutes ago, seen from noon: no test may depend on the time of the day */
static CallsCallRecord *
new_record (const char *target,
            gboolean    inbound,
            gboolean    answered,
            int         days,
            int         minutes)
{
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autoptr (GDateTime) noon = g_date_time_new_local (g_date_time_get_year (now),
                                                      g_date_time_get_month (now),
                                                      g_date_time_get_day_of_month (now),
                                                      12, 0, 0);
  g_autoptr (GDateTime) day = g_date_time_add_days (noon, -days);
  g_autoptr (GDateTime) start = g_date_time_add_minutes (day, -minutes);
  g_autoptr (GDateTime) end = g_date_time_add_seconds (start, 30);
  static guint last_id = 0;

  return g_object_new (CALLS_TYPE_CALL_RECORD,
                       "id", ++last_id,
                       "target", target,
                       "inbound", inbound,
                       "protocol", "tel",
                       "start", start,
                       "answered", answered ? start : NULL,
                       "end", end,
                       NULL);
}


static void
add (GListStore *store,
     const char *target,
     gboolean    inbound,
     gboolean    answered,
     int         days,
     int         minutes)
{
  g_autoptr (CallsCallRecord) record = new_record (target, inbound, answered, days, minutes);

  g_list_store_append (store, record);
}


/* three missed calls of one number, an outgoing one, the first number again, and yesterday */
static GListStore *
new_store (void)
{
  GListStore *store = g_list_store_new (CALLS_TYPE_CALL_RECORD);

  add (store, "+491", TRUE, FALSE, 0, 1);
  add (store, "+491", TRUE, FALSE, 0, 2);
  add (store, "+491", TRUE, FALSE, 0, 3);
  add (store, "+492", FALSE, TRUE, 0, 4);
  add (store, "+491", TRUE, TRUE, 0, 5);
  add (store, "+491", TRUE, FALSE, 1, 0);

  return store;
}


/* "+491 x3, +492 x1 | +491 x1": the rows, with a bar between the days */
static char *
describe (CallsHistoryModel *model)
{
  GString *text = g_string_new (NULL);
  guint n = g_list_model_get_n_items (G_LIST_MODEL (model));

  for (guint i = 0; i < n; i++) {
    g_autoptr (CallsCallGroup) group = g_list_model_get_item (G_LIST_MODEL (model), i);
    guint start, end;

    gtk_section_model_get_section (GTK_SECTION_MODEL (model), i, &start, &end);
    g_assert_cmpuint (start, <=, i);
    g_assert_cmpuint (end, >, i);
    if (i > 0)
      g_string_append (text, start == i ? " | " : ", ");
    g_string_append_printf (text, "%s x%u", calls_call_group_get_target (group), calls_call_group_get_n_records (group));
  }

  return g_string_free (text, FALSE);
}


#define assert_rows(model, wanted) G_STMT_START { \
          g_autofree char *_rows = describe (model); \
          g_assert_cmpstr (_rows, ==, wanted); \
} G_STMT_END


static void
test_groups (void)
{
  g_autoptr (GListStore) store = new_store ();
  g_autoptr (CallsHistoryModel) model = calls_history_model_new (G_LIST_MODEL (store));
  g_autoptr (CallsCallRecord) second = g_list_model_get_item (G_LIST_MODEL (store), 1);
  g_autoptr (CallsCallRecord) between = g_list_model_get_item (G_LIST_MODEL (store), 3);

  assert_rows (model, "+491 x3, +492 x1, +491 x1 | +491 x1");

  calls_history_model_hide (model, second);
  assert_rows (model, "+491 x2, +492 x1, +491 x1 | +491 x1");
  calls_history_model_hide (model, between);
  assert_rows (model, "+491 x3 | +491 x1");
  calls_history_model_unhide (model, between);
  calls_history_model_unhide (model, second);
  assert_rows (model, "+491 x3, +492 x1, +491 x1 | +491 x1");
}


static void
on_items_changed (GListModel *model,
                  guint       position,
                  guint       removed,
                  guint       added,
                  guint      *changes)
{
  changes[0] = position;
  changes[1] = removed;
  changes[2] = added;
  changes[3]++;
}


/* The list must not jump when a call comes in: only its row may change */
static void
test_new_call (void)
{
  g_autoptr (GListStore) store = new_store ();
  g_autoptr (CallsHistoryModel) model = calls_history_model_new (G_LIST_MODEL (store));
  g_autoptr (CallsCallRecord) record = new_record ("+493", TRUE, FALSE, 0, 0);
  g_autoptr (GDateTime) end = NULL;
  guint changes[4] = { 0 };

  g_signal_connect (model, "items-changed", G_CALLBACK (on_items_changed), changes);
  g_object_get (record, "end", &end, NULL);
  g_object_set (record, "end", NULL, NULL);

  g_list_store_insert (store, 0, record);
  assert_rows (model, "+493 x1, +491 x3, +492 x1, +491 x1 | +491 x1");
  g_assert_cmpuint (changes[0], ==, 0);
  g_assert_cmpuint (changes[1], ==, 0);
  g_assert_cmpuint (changes[2], ==, 1);

  /* it still rings: nobody missed it */
  calls_history_model_set_only_missed (model, TRUE);
  assert_rows (model, "+491 x3 | +491 x1");
  g_object_set (record, "end", end, NULL);
  assert_rows (model, "+493 x1, +491 x3 | +491 x1");

  calls_history_model_set_only_missed (model, FALSE);
  changes[3] = 0;
  g_object_set (record, "answered", end, NULL);
  g_assert_cmpuint (changes[3], ==, 1);
  g_assert_cmpuint (changes[0], ==, 0);
  g_assert_cmpuint (changes[1], ==, 1);
  g_assert_cmpuint (changes[2], ==, 1);
}


static guint
count_rows (GtkWidget *widget)
{
  guint n = CALLS_IS_HISTORY_ROW (widget);

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child))
    n += count_rows (child);

  return n;
}


static GtkWidget *
find (GtkWidget *widget,
      GType      type)
{
  if (g_type_is_a (G_OBJECT_TYPE (widget), type) && gtk_widget_get_mapped (widget))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find (child, type);

    if (found)
      return found;
  }

  return NULL;
}


static GtkWidget *
find_button (GtkWidget  *widget,
             const char *name)
{
  if (GTK_IS_BUTTON (widget) && gtk_widget_get_mapped (widget) &&
      (g_strcmp0 (gtk_button_get_label (GTK_BUTTON (widget)), name) == 0 ||
       g_strcmp0 (gtk_widget_get_tooltip_text (widget), name) == 0))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find_button (child, name);

    if (found)
      return found;
  }

  return NULL;
}


static GtkWidget *
new_window (GtkWidget *content,
            int        width,
            int        height)
{
  GtkWidget *window = adw_application_window_new (app);
  GtkWidget *overlay = adw_toast_overlay_new ();

  adw_toast_overlay_set_child (ADW_TOAST_OVERLAY (overlay), content);
  adw_application_window_set_content (ADW_APPLICATION_WINDOW (window), overlay);
  gtk_window_set_default_size (GTK_WINDOW (window), width, height);
  gtk_window_present (GTK_WINDOW (window));
  spin (300);

  return window;
}


static void
on_after_paint (GdkFrameClock *clock,
                GtkAdjustment *adjustment)
{
  /* the list has its size */
  if (gtk_adjustment_get_upper (adjustment) > 0)
    g_assert_cmpfloat (gtk_adjustment_get_value (adjustment), <=, 0);
}


/* The title of the first day is there in every frame, from the first one on, and so is a new call */
static void
test_top (void)
{
  g_autoptr (GListStore) store = g_list_store_new (CALLS_TYPE_CALL_RECORD);
  g_autoptr (CallsCallRecord) record = NULL;
  GtkWidget *box, *window;
  GtkAdjustment *adjustment;
  GdkFrameClock *clock;

  for (int i = 0; i < 100; i++) {
    g_autofree char *target = g_strdup_printf ("+49%d", i);

    add (store, target, TRUE, TRUE, i / 10, i % 10);
  }

  box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  window = adw_application_window_new (app);
  adw_application_window_set_content (ADW_APPLICATION_WINDOW (window), box);
  gtk_window_set_default_size (GTK_WINDOW (window), 360, 700);
  gtk_window_present (GTK_WINDOW (window));
  adjustment = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (find (box, GTK_TYPE_SCROLLED_WINDOW)));
  clock = gtk_widget_get_frame_clock (window);
  g_signal_connect (clock, "after-paint", G_CALLBACK (on_after_paint), adjustment);
  spin (300);
  g_assert_cmpfloat (gtk_adjustment_get_upper (adjustment), >, 700);

  record = new_record ("+48", TRUE, TRUE, 0, 0);
  g_list_store_insert (store, 0, record);
  spin (300);

  g_signal_handlers_disconnect_by_func (clock, on_after_paint, adjustment);
  gtk_window_destroy (GTK_WINDOW (window));
}


/* A long history must not cost anything at the start, and is there when it is scrolled to */
static void
test_long (void)
{
  g_autoptr (GListStore) store = g_list_store_new (CALLS_TYPE_CALL_RECORD);
  GtkWidget *box, *window;
  GtkAdjustment *adjustment;

  for (int i = 0; i < 1000; i++) {
    g_autofree char *target = g_strdup_printf ("+49%d", i);

    add (store, target, TRUE, TRUE, i / 10, i % 10);
  }

  box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  window = new_window (box, 360, 700);
  g_assert_cmpuint (count_rows (box), >, 5);
  g_assert_cmpuint (count_rows (box), <, 60);

  adjustment = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (find (box, GTK_TYPE_SCROLLED_WINDOW)));
  g_assert_cmpfloat (gtk_adjustment_get_value (adjustment), <=, 0);
  for (int i = 0; i < 40; i++) {
    gtk_adjustment_set_value (adjustment, gtk_adjustment_get_upper (adjustment));
    spin (20);
  }
  /* 1000 rows of at least 48 pixels */
  g_assert_cmpfloat (gtk_adjustment_get_upper (adjustment), >, 48000);
  g_assert_cmpuint (count_rows (box), <, 500);

  gtk_window_destroy (GTK_WINDOW (window));
}


static void
on_delete (guint *n)
{
  (*n)++;
}


static void
test_undo (void)
{
  g_autoptr (GListStore) store = new_store ();
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *window = new_window (box, 360, 700);
  guint n_deleted = 0;

  for (guint i = 0; i < 6; i++) {
    g_autoptr (CallsCallRecord) record = g_list_model_get_item (G_LIST_MODEL (store), i);

    g_signal_connect_swapped (record, "call-delete", G_CALLBACK (on_delete), &n_deleted);
  }

  /* the first row is three calls */
  g_assert_cmpuint (count_rows (box), ==, 4);
  g_assert_true (gtk_widget_activate_action (find (box, CALLS_TYPE_HISTORY_ROW), "row-history.delete-call", NULL));
  spin (300);
  g_assert_nonnull (find_button (window, "Undo"));
  g_assert_cmpuint (g_list_model_get_n_items (G_LIST_MODEL (store)), ==, 6);
  g_signal_emit_by_name (find_button (window, "Undo"), "clicked");
  spin (500);
  g_assert_cmpuint (g_list_model_get_n_items (G_LIST_MODEL (store)), ==, 6);
  g_assert_cmpuint (n_deleted, ==, 0);

  /* without undo they are gone, at the latest with the window */
  g_assert_true (gtk_widget_activate_action (find (box, CALLS_TYPE_HISTORY_ROW), "row-history.delete-call", NULL));
  spin (300);
  g_assert_cmpuint (n_deleted, ==, 0);
  gtk_widget_set_visible (window, FALSE);
  g_assert_cmpuint (n_deleted, ==, 3);
  g_assert_cmpuint (g_list_model_get_n_items (G_LIST_MODEL (store)), ==, 3);

  gtk_window_destroy (GTK_WINDOW (window));
}


/* Two rows deleted one after the other share a toast, and it brings both back. Its button also works
 * while it goes away, and another page is no reason to delete them */
static void
test_undo_two (void)
{
  g_autoptr (GListStore) store = new_store ();
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *stack = gtk_stack_new ();
  GtkWidget *window, *button;

  /* so that the toast takes its time to go away */
  g_object_set (gtk_settings_get_default (), "gtk-enable-animations", TRUE, NULL);

  gtk_stack_add_named (GTK_STACK (stack), box, "history");
  gtk_stack_add_named (GTK_STACK (stack), gtk_label_new ("Other"), "other");
  window = new_window (stack, 360, 700);

  g_assert_cmpuint (count_rows (box), ==, 4);
  for (guint i = 0; i < 2; i++) {
    g_assert_true (gtk_widget_activate_action (find (box, CALLS_TYPE_HISTORY_ROW), "row-history.delete-call", NULL));
    spin (300);
  }
  g_assert_cmpuint (count_rows (box), ==, 2);
  g_assert_cmpuint (g_list_model_get_n_items (G_LIST_MODEL (store)), ==, 6);

  gtk_stack_set_visible_child_name (GTK_STACK (stack), "other");
  spin (100);
  g_assert_cmpuint (g_list_model_get_n_items (G_LIST_MODEL (store)), ==, 6);

  button = find_button (window, "Undo");
  g_assert_nonnull (button);
  adw_toast_overlay_dismiss_all (ADW_TOAST_OVERLAY (find (window, ADW_TYPE_TOAST_OVERLAY)));
  spin (100);
  g_assert_true (gtk_widget_get_mapped (button));
  g_signal_emit_by_name (button, "clicked");
  spin (1000);
  g_assert_cmpuint (g_list_model_get_n_items (G_LIST_MODEL (store)), ==, 6);
  gtk_stack_set_visible_child_name (GTK_STACK (stack), "history");
  spin (300);
  g_assert_cmpuint (count_rows (box), ==, 4);

  /* without undo they are gone after the toast */
  g_assert_true (gtk_widget_activate_action (find (box, CALLS_TYPE_HISTORY_ROW), "row-history.delete-call", NULL));
  spin (300);
  adw_toast_overlay_dismiss_all (ADW_TOAST_OVERLAY (find (window, ADW_TYPE_TOAST_OVERLAY)));
  spin (1000);
  g_assert_cmpuint (g_list_model_get_n_items (G_LIST_MODEL (store)), ==, 3);

  g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
  gtk_window_destroy (GTK_WINDOW (window));
}


/* With text at 150 % a phone has room for one word and "Undo", both whole */
static void
test_toast_with_large_text (void)
{
  g_autoptr (GListStore) store = new_store ();
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *window, *button, *title;
  int dpi;

  g_object_get (gtk_settings_get_default (), "gtk-xft-dpi", &dpi, NULL);
  g_object_set (gtk_settings_get_default (), "gtk-xft-dpi", 96 * 1024 * 3 / 2, NULL);
  window = new_window (box, 360, 700);
  /* as the main window does */
  gtk_widget_add_css_class (window, "narrow");

  g_assert_true (gtk_widget_activate_action (find (box, CALLS_TYPE_HISTORY_ROW), "row-history.delete-call", NULL));
  spin (500);
  button = find_button (window, "Undo");
  g_assert_nonnull (button);
  g_assert_false (pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (find (button, GTK_TYPE_LABEL)))));
  title = find (gtk_widget_get_parent (button), GTK_TYPE_LABEL);
  g_assert_cmpstr (gtk_label_get_text (GTK_LABEL (title)), ==, "Deleted");
  g_assert_false (pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (title))));

  gtk_window_destroy (GTK_WINDOW (window));
  g_object_set (gtk_settings_get_default (), "gtk-xft-dpi", dpi, NULL);
}


/* The row belongs to another call while its menu is open: that call must not be deleted instead */
static void
test_menu_keeps_call (void)
{
  g_autoptr (GListStore) store = new_store ();
  g_autoptr (CallsHistoryModel) model = calls_history_model_new (G_LIST_MODEL (store));
  g_autoptr (CallsCallGroup) other = g_list_model_get_item (G_LIST_MODEL (model), 1);
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *window = new_window (box, 360, 700);
  GtkWidget *row = find (box, CALLS_TYPE_HISTORY_ROW);

#ifdef HAVE_PRIEL
  priel_context_bin_popup (PRIEL_CONTEXT_BIN (find (row, PRIEL_TYPE_CONTEXT_BIN)));
#else
  g_assert_true (gtk_widget_activate_action (row, "menu.popup", NULL));
#endif
  /* no main loop in between: GDK warns about the frames of a popover in Xvfb */
  g_assert_nonnull (find (row, GTK_TYPE_POPOVER));

  calls_history_row_set_group (CALLS_HISTORY_ROW (row), other);
  g_assert_null (find (row, GTK_TYPE_POPOVER));

  gtk_window_destroy (GTK_WINDOW (window));
}


#ifdef HAVE_PRIEL
static guint
count_calls (GListStore *store,
             const char *target)
{
  guint n = 0;

  for (guint i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (store)); i++) {
    g_autoptr (CallsCallRecord) record = g_list_model_get_item (G_LIST_MODEL (store), i);
    g_autofree char *other = NULL;

    g_object_get (record, "target", &other, NULL);
    n += g_strcmp0 (other, target) == 0;
  }

  return n;
}


/* Calls keeps the answer until GLib has noticed that the apps have changed */
static void
wait_for_sms_app (gboolean wanted)
{
  for (int i = 0; i < 200 && calls_can_write_message () != wanted; i++)
    spin (50);
  g_assert_true (calls_can_write_message () == wanted);
}


/* An app for sms: links, which writes down what it was opened with. The user's directories are those of
 * this test, see main () */
static GAppInfo *
add_sms_app (const char *log)
{
  g_autoptr (GError) error = NULL;
  g_autofree char *script = g_build_filename (g_get_user_data_dir (), "sms.sh", NULL);
  g_autofree char *text = g_strdup_printf ("#!/bin/sh\nprintf %%s \"$1\" > %s.part\nmv %s.part %s\n", log, log, log);
  g_autofree char *exec = g_strdup_printf ("%s %%u", script);
  GAppInfo *info;

  g_assert_true (g_file_set_contents_full (script, text, -1, G_FILE_SET_CONTENTS_NONE, 0700, &error));
  g_assert_no_error (error);
  info = g_app_info_create_from_commandline (exec, "sms", G_APP_INFO_CREATE_SUPPORTS_URIS, &error);
  g_assert_no_error (error);
  g_app_info_set_as_default_for_type (info, "x-scheme-handler/sms", &error);
  g_assert_no_error (error);
  wait_for_sms_app (TRUE);

  return info;
}


static void
remove_sms_app (GAppInfo *info)
{
  g_app_info_reset_type_associations ("x-scheme-handler/sms");
  g_assert_true (g_app_info_delete (info));
  wait_for_sms_app (had_sms_app);
}


/* A swipe acts when its animation is over. Priel keeps the action until then, and so does this
 * test, while a new call comes in and the list gives the row to somebody else */
static void
test_swipe_keeps_call (void)
{
  g_autoptr (GListStore) store = new_store ();
  g_autoptr (CallsHistoryModel) model = calls_history_model_new (G_LIST_MODEL (store));
  g_autoptr (CallsCallGroup) other = g_list_model_get_item (G_LIST_MODEL (model), 1);
  g_autoptr (CallsCallRecord) record = new_record ("+493", TRUE, FALSE, 0, 0);
  g_autofree char *log = g_build_filename (g_get_user_data_dir (), "sms.log", NULL);
  g_autofree char *uri = NULL;
  g_autoptr (GAppInfo) app_info = add_sms_app (log);
  g_autoptr (PrielSwipeAction) message = NULL;
  g_autoptr (PrielSwipeAction) delete = NULL;
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *window = new_window (box, 360, 700);
  GtkWidget *row = find (box, CALLS_TYPE_HISTORY_ROW);
  PrielSwipeBin *swipe_bin = PRIEL_SWIPE_BIN (find (row, PRIEL_TYPE_SWIPE_BIN));

  /* the first row: three calls of +491 */
  message = g_object_ref (priel_swipe_bin_get_start_action (swipe_bin));
  delete = g_object_ref (priel_swipe_bin_get_end_action (swipe_bin));

  g_list_store_insert (store, 0, record);
  spin (100);
  calls_history_row_set_group (CALLS_HISTORY_ROW (row), other);

  g_assert_cmpstr (g_variant_get_string (priel_swipe_action_get_action_target_value (message), NULL), ==, "+491");
  g_assert_cmpstr (g_variant_get_string (priel_swipe_action_get_action_target_value (priel_swipe_bin_get_start_action (swipe_bin)), NULL),
                   ==, "+492");

  g_assert_true (gtk_widget_activate_action_variant (GTK_WIDGET (swipe_bin),
                                                     priel_swipe_action_get_action_name (message),
                                                     priel_swipe_action_get_action_target_value (message)));
  for (int i = 0; i < 100 && !uri; i++) {
    spin (50);
    g_file_get_contents (log, &uri, NULL, NULL);
  }
  g_assert_cmpstr (uri, ==, "sms:+491");

  g_assert_true (gtk_widget_activate_action_variant (GTK_WIDGET (swipe_bin),
                                                     priel_swipe_action_get_action_name (delete),
                                                     priel_swipe_action_get_action_target_value (delete)));
  gtk_widget_set_visible (window, FALSE);
  g_assert_cmpuint (count_calls (store, "+491"), ==, 2);
  g_assert_cmpuint (count_calls (store, "+492"), ==, 1);
  g_assert_cmpuint (count_calls (store, "+493"), ==, 1);

  gtk_window_destroy (GTK_WINDOW (window));
  remove_sms_app (app_info);
}


/* The swipes of the row of @target, which has to be the only one */
static void
check_swipes (const char *target,
              const char *protocol,
              const char *start_action)
{
  g_autoptr (GListStore) store = g_list_store_new (CALLS_TYPE_CALL_RECORD);
  g_autoptr (CallsCallRecord) record = new_record (target, TRUE, TRUE, 0, 0);
  PrielSwipeAction *start, *end;
  GtkWidget *box, *window;
  PrielSwipeBin *swipe_bin;

  g_object_set (record, "protocol", protocol, NULL);
  g_list_store_append (store, record);
  box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  window = new_window (box, 360, 700);
  swipe_bin = PRIEL_SWIPE_BIN (find (box, PRIEL_TYPE_SWIPE_BIN));

  start = priel_swipe_bin_get_start_action (swipe_bin);
  end = priel_swipe_bin_get_end_action (swipe_bin);
  g_assert_cmpstr (start ? priel_swipe_action_get_action_name (start) : NULL, ==, start_action);
  g_assert_cmpstr (priel_swipe_action_get_action_name (end), ==, "history.delete-calls");

  gtk_window_destroy (GTK_WINDOW (window));
}


/* Nobody can take a call back, and a jerk of the finger is enough for a swipe: it must never call. It
 * writes a message where the menu can do that too, and is not there otherwise */
static void
test_swipe_never_calls (void)
{
  g_autofree char *log = g_build_filename (g_get_user_data_dir (), "sms.log", NULL);
  g_autoptr (GAppInfo) none = g_app_info_get_default_for_uri_scheme ("sms");
  g_autoptr (GAppInfo) app_info = NULL;

  if (none)
    g_test_message ("The system has an app for sms: links, so this cannot be tried without one");
  else
    check_swipes ("+491", "tel", NULL);

  app_info = add_sms_app (log);
  check_swipes ("+491", "tel", "history.new-sms");
  check_swipes ("sip:alice@example.org", "sip", NULL);
  check_swipes ("", "tel", NULL);
  remove_sms_app (app_info);
}
#endif


/* A tap on a row shows its calls, and each of them can be deleted */
static void
test_details (void)
{
  g_autoptr (GListStore) store = new_store ();
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *window = new_window (box, 360, 700);
  GtkWidget *list = find (box, GTK_TYPE_LIST_VIEW);
  AdwDialog *dialog;

  g_signal_emit_by_name (list, "activate", 0);
  spin (300);
  dialog = adw_application_window_get_visible_dialog (ADW_APPLICATION_WINDOW (window));
  g_assert_nonnull (dialog);
  g_signal_emit_by_name (find_button (GTK_WIDGET (dialog), "Delete Call"), "clicked");
  adw_dialog_force_close (dialog);
  gtk_widget_set_visible (window, FALSE);
  g_assert_cmpuint (g_list_model_get_n_items (G_LIST_MODEL (store)), ==, 5);

  gtk_window_destroy (GTK_WINDOW (window));
}


/* The whole dial pad is on the screen of a small phone, and with large text on a usual one. The
 * height is what the header bar and the tabs of the main window leave. */
static void
test_dial_pad_fits (gconstpointer data)
{
  gboolean large = GPOINTER_TO_INT (data);
  GtkSettings *settings = gtk_settings_get_default ();
  GtkWidget *box, *window, *button;
  graphene_rect_t bounds;
  int dpi;

  g_object_get (settings, "gtk-xft-dpi", &dpi, NULL);
  if (large)
    g_object_set (settings, "gtk-xft-dpi", 3 * 96 * 1024 / 2, NULL);

  box = g_object_new (CALLS_TYPE_NEW_CALL_BOX, NULL);
  window = new_window (box, 360, large ? 668 : 492);
  button = find (box, CUI_TYPE_DIALPAD);
  g_assert_nonnull (button);
  g_assert_true (gtk_widget_compute_bounds (button, box, &bounds));
  g_assert_cmpfloat (bounds.origin.y, >=, 0);
  g_assert_cmpfloat (bounds.origin.y + bounds.size.height, <=, gtk_widget_get_height (box));
  /* and at the bottom of it, where the thumb is */
  g_assert_cmpfloat (bounds.origin.y + bounds.size.height, >, gtk_widget_get_height (box) - 24);

  gtk_window_destroy (GTK_WINDOW (window));
  g_object_set (settings, "gtk-xft-dpi", dpi, NULL);
}


/* Opening the database takes a while on a busy machine, and a call that is made before is not what
 * this is about */
static CallsRecordStore *
open_store (void)
{
  CallsRecordStore *store = calls_record_store_new ();
  gboolean open = FALSE;

  g_signal_connect_swapped (store, "db-done", G_CALLBACK (on_timeout), &open);
  for (guint i = 0; i < 100 && !open; i++)
    spin (100);
  g_assert_true (open);
  g_signal_handlers_disconnect_by_data (store, &open);
  spin (500);

  return store;
}


static void
wait_for_items (GListModel *list,
                guint       n)
{
  for (guint i = 0; i < 100 && g_list_model_get_n_items (list) != n; i++)
    spin (100);
  g_assert_cmpuint (g_list_model_get_n_items (list), ==, n);
}


/* A call that was deleted from the history stays away, also when it was made since the start */
static void
test_delete_new_call (void)
{
  g_autoptr (CallsRecordStore) store = open_store ();
  g_autoptr (CallsRecordStore) again = NULL;
  g_autoptr (CallsOrigin) origin = NULL;
  g_autoptr (CallsCallRecord) record = NULL;
  g_autoptr (GError) error = NULL;
  GListModel *list = calls_record_store_get_list_model (store);
  guint n;

  g_assert_true (calls_plugin_manager_load_plugin (calls_plugin_manager_get_default (), "dummy", &error));
  g_assert_no_error (error);
  n = g_list_model_get_n_items (list);

  origin = g_list_model_get_item (calls_manager_get_origins (calls_manager_get_default ()), 0);
  calls_origin_dial (origin, "+4989123456");
  spin (500);
  calls_manager_hang_up_all_calls (calls_manager_get_default ());
  wait_for_items (list, n + 1);
  spin (500);

  record = g_list_model_get_item (list, 0);
  g_signal_emit_by_name (record, "call-delete");
  for (guint i = 0; i < 50 && calls_manager_get_calls (calls_manager_get_default ()); i++)
    spin (100);
  spin (500);

  again = open_store ();
  g_assert_cmpuint (g_list_model_get_n_items (calls_record_store_get_list_model (again)), ==, n);
}


/* A call that is made while the database is opened and read is in the history once, however far that is.
 * The store before it is closed and must not hear of the call. */
static void
test_early_call (gconstpointer data)
{
  guint steps = GPOINTER_TO_UINT (data);
  g_autoptr (CallsRecordStore) store = open_store ();
  g_autoptr (CallsOrigin) origin = NULL;
  GListModel *list = calls_record_store_get_list_model (store);
  guint n = g_list_model_get_n_items (list);

  g_assert_true (calls_plugin_manager_load_plugin (calls_plugin_manager_get_default (), "dummy", NULL));
  origin = g_list_model_get_item (calls_manager_get_origins (calls_manager_get_default ()), 0);

  g_object_unref (store);
  store = calls_record_store_new ();
  list = calls_record_store_get_list_model (store);
  for (guint i = 0; i < steps; i++)
    g_main_context_iteration (NULL, TRUE);

  calls_origin_dial (origin, "+4989123456");
  spin (20);
  calls_manager_hang_up_all_calls (calls_manager_get_default ());
  for (guint i = 0; i < 50 && (g_list_model_get_n_items (list) <= n || calls_manager_get_calls (calls_manager_get_default ())); i++)
    spin (100);
  spin (300);
  g_test_message ("%u calls after %u steps, %u before", g_list_model_get_n_items (list), steps, n);
  g_assert_cmpuint (g_list_model_get_n_items (list), ==, n + 1);

  /* also after the next start, and with its end */
  for (guint i = 0; i < 2; i++) {
    g_autoptr (CallsCallRecord) record = g_list_model_get_item (list, 0);
    g_autoptr (GDateTime) end = NULL;

    g_object_get (record, "end", &end, NULL);
    g_assert_nonnull (end);

    g_object_unref (store);
    store = open_store ();
    list = calls_record_store_get_list_model (store);
    g_assert_cmpuint (g_list_model_get_n_items (list), ==, n + 1);
  }
}


int
main (int   argc,
      char *argv[])
{
  g_autoptr (GError) error = NULL;
  g_autofree char *home = g_dir_make_tmp ("calls-history-XXXXXX", &error);
  int ret;

  /* the default apps are in there: not those of the user */
  g_assert_no_error (error);
  g_setenv ("XDG_CONFIG_HOME", home, TRUE);
  g_setenv ("XDG_DATA_HOME", home, TRUE);
  /* nor are the calls of an earlier run */
  g_setenv ("CALLS_RECORD_DIR", home, TRUE);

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

#ifdef HAVE_PRIEL
  had_sms_app = calls_can_write_message ();
#endif

  g_test_add_func ("/Calls/History/groups", test_groups);
  g_test_add_func ("/Calls/History/new_call", test_new_call);
  g_test_add_func ("/Calls/History/top", test_top);
  g_test_add_func ("/Calls/History/long", test_long);
  g_test_add_func ("/Calls/History/undo", test_undo);
  g_test_add_func ("/Calls/History/undo_two", test_undo_two);
  g_test_add_func ("/Calls/History/toast-with-large-text", test_toast_with_large_text);
  g_test_add_func ("/Calls/History/details", test_details);
  g_test_add_func ("/Calls/History/menu_keeps_call", test_menu_keeps_call);
#ifdef HAVE_PRIEL
  g_test_add_func ("/Calls/History/swipe_keeps_call", test_swipe_keeps_call);
  g_test_add_func ("/Calls/History/swipe_never_calls", test_swipe_never_calls);
#endif
  g_test_add_data_func ("/Calls/DialPad/fits/small", GINT_TO_POINTER (FALSE), test_dial_pad_fits);
  g_test_add_data_func ("/Calls/DialPad/fits/large-text", GINT_TO_POINTER (TRUE), test_dial_pad_fits);
  g_test_add_func ("/Calls/RecordStore/delete_new_call", test_delete_new_call);
  for (guint i = 0; i < 4; i++) {
    g_autofree char *path = g_strdup_printf ("/Calls/RecordStore/early_call/%u", i);

    g_test_add_data_func (path, GUINT_TO_POINTER (i), test_early_call);
  }

  ret = g_test_run ();

  g_object_unref (app);
  g_spawn_sync (NULL, (char *[]) { "rm", "-rf", home, NULL }, NULL, G_SPAWN_SEARCH_PATH,
                NULL, NULL, NULL, NULL, NULL, NULL);
  return ret;
}
