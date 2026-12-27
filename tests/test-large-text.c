/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* The whole app in German with text at 100 % and at 150 %, as wide as a phone, upright and on its side: no
 * text is cut, nothing is wider than the window or behind its edge, and every button says what it does, also
 * one that only has an icon. All names and numbers are invented.
 *
 * CALLS_TEST_SHOTS=DIR additionally writes a picture of every look to DIR, with CALLS_TEST_DARK=1 in dark.
 * CALLS_TEST_FONT="Adwaita Sans 11" takes another font than the usual one.
 */

#include "calls-config.h"

#include "calls-account-overview.h"
#include "calls-blocklist.h"
#include "calls-call-details.h"
#include "calls-call-group.h"
#include "calls-call-record.h"
#include "calls-call-window.h"
#include "calls-contacts-box.h"
#include "calls-contacts-row.h"
#include "calls-history-row.h"
#include "calls-main-window.h"
#include "calls-manager.h"
#include "calls-message-source.h"
#include "calls-new-call-box.h"
#include "calls-plugin-manager.h"
#include "calls-preferences-dialog.h"
#include "calls-ui-call-data.h"
#include "frame-warnings.h"
#include "mock-individual.h"

#include <adwaita.h>
#include <call-ui.h>
#include <cui-audio-handler-dummy.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <signal.h>

#ifdef HAVE_PRIEL
#include <priel.h>
#endif

/* What GTK takes from the size of a window without a compositor */
#define SHADOW 10

/* The user's own words may be too long for a phone */
static const char * const names[] = { "Clemens Freiherr von Hohenstein-Wittgenau", "Jonas Petersen", "Annika Brandt",
                                       "annika@" };

static GtkApplication *app;
static GList *ui_calls;
static const char *look;        /* what is looked at, for messages */
static double text_scale;
static int text_width, text_height;


static gboolean
on_timeout (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}


static gboolean
on_tick (GtkWidget     *window,
         GdkFrameClock *clock,
         gpointer       data)
{
  gtk_widget_queue_draw (window);
  return ++*(guint *) data < 3 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}


/* @ms for timers, and then three frames */
static void
settle (GtkWidget *window,
        guint      ms)
{
  gboolean done = FALSE;
  guint n_frames = 0;

  g_timeout_add (ms, on_timeout, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
  gtk_widget_add_tick_callback (window, on_tick, &n_frames, NULL);
  while (n_frames < 3)
    g_main_context_iteration (NULL, TRUE);
}


static void
G_GNUC_PRINTF (1, 2)
complain (const char *format,
          ...)
{
  g_autofree char *message = NULL;
  va_list args;

  va_start (args, format);
  message = g_strdup_vprintf (format, args);
  va_end (args);
  g_test_message ("%s, %dx%d, text %.1f: %s", look, text_width, text_height, text_scale, message);
  g_test_fail ();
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
find_text (GtkWidget  *widget,
           const char *text)
{
  if (!gtk_widget_get_mapped (widget))
    return NULL;
  if (GTK_IS_LABEL (widget) && g_str_equal (gtk_label_get_text (GTK_LABEL (widget)), text))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find_text (child, text);

    if (found)
      return found;
  }

  return NULL;
}


static gboolean
is_name (const char *text)
{
  for (guint i = 0; i < G_N_ELEMENTS (names); i++)
    if (strstr (text, names[i]))
      return TRUE;

  return FALSE;
}


static gboolean
has_text (GtkWidget *widget)
{
  if (GTK_IS_LABEL (widget) && gtk_widget_get_mapped (widget) && *gtk_label_get_text (GTK_LABEL (widget)))
    return TRUE;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child))
    if (has_text (child))
      return TRUE;

  return FALSE;
}


/* A screen reader takes the name from the label, the text in it, or the tooltip */
static gboolean
has_name (GtkWidget *widget)
{
  const char *tooltip = gtk_widget_get_tooltip_text (widget);

  return (tooltip && *tooltip) ||
         gtk_test_accessible_has_property (GTK_ACCESSIBLE (widget), GTK_ACCESSIBLE_PROPERTY_LABEL) ||
         gtk_test_accessible_has_relation (GTK_ACCESSIBLE (widget), GTK_ACCESSIBLE_RELATION_LABELLED_BY) ||
         has_text (widget);
}


static void
check (GtkWidget *widget,
       GtkWidget *root,
       GtkWidget *scrolled)
{
  graphene_rect_t bounds;

  if (!gtk_widget_get_mapped (widget) || gtk_widget_get_opacity (widget) <= 0)
    return;

  if (GTK_IS_LABEL (widget) && *gtk_label_get_text (GTK_LABEL (widget))) {
    const char *text = gtk_label_get_text (GTK_LABEL (widget));
    int height;

    if (pango_layout_is_ellipsized (gtk_label_get_layout (GTK_LABEL (widget))) && !is_name (text))
      complain ("\"%s\" is cut", text);
    pango_layout_get_pixel_size (gtk_label_get_layout (GTK_LABEL (widget)), NULL, &height);
    if (gtk_widget_get_height (widget) + 1 < height)
      complain ("\"%s\" is %d px high and needs %d", text, gtk_widget_get_height (widget), height);
  }

  if ((GTK_IS_BUTTON (widget) || GTK_IS_MENU_BUTTON (widget) || GTK_IS_SWITCH (widget)) &&
      !GTK_IS_MENU_BUTTON (gtk_widget_get_parent (widget)) && !has_name (widget))
    complain ("a %s in a %s has no name", G_OBJECT_TYPE_NAME (widget),
              G_OBJECT_TYPE_NAME (gtk_widget_get_parent (widget)));

  if (GTK_IS_LABEL (widget) || GTK_IS_BUTTON (widget) || GTK_IS_EDITABLE (widget) || GTK_IS_IMAGE (widget)) {
    GtkWidget *area = scrolled ? scrolled : root;
    const char *what = GTK_IS_LABEL (widget) ? gtk_label_get_text (GTK_LABEL (widget)) : G_OBJECT_TYPE_NAME (widget);

    g_assert_true (gtk_widget_compute_bounds (widget, area, &bounds));
    if (bounds.size.width > 0 &&
        (bounds.origin.x < -1 || bounds.origin.x + bounds.size.width > gtk_widget_get_width (area) + 1))
      complain ("\"%s\" is from %g to %g in a width of %d", what, bounds.origin.x,
                bounds.origin.x + bounds.size.width, gtk_widget_get_width (area));
    if (!scrolled && bounds.size.height > 0 &&
        (bounds.origin.y < -1 || bounds.origin.y + bounds.size.height > gtk_widget_get_height (area) + 1))
      complain ("\"%s\" is from %g to %g in a height of %d", what, bounds.origin.y,
                bounds.origin.y + bounds.size.height, gtk_widget_get_height (area));
  }

  if (GTK_IS_SCROLLED_WINDOW (widget)) {
    GtkAdjustment *adjustment = gtk_scrolled_window_get_hadjustment (GTK_SCROLLED_WINDOW (widget));

    if (gtk_adjustment_get_upper (adjustment) > gtk_adjustment_get_page_size (adjustment) + 1)
      complain ("a page is %g px wide, and %g are there", gtk_adjustment_get_upper (adjustment),
                gtk_adjustment_get_page_size (adjustment));
    scrolled = widget;
  }

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child))
    /* A popover is a window of its own */
    check (child, GTK_IS_NATIVE (child) ? child : root, GTK_IS_NATIVE (child) ? NULL : scrolled);
}


static void
save_picture (GtkWidget *window)
{
  g_autofree char *path = NULL;
  g_autoptr (GdkPaintable) paintable = NULL;
  g_autoptr (GtkSnapshot) snapshot = NULL;
  g_autoptr (GskRenderNode) node = NULL;
  g_autoptr (GdkTexture) texture = NULL;

  if (!g_getenv ("CALLS_TEST_SHOTS"))
    return;

  path = g_strdup_printf ("%s/%s-%dx%d-%d%s.png", g_getenv ("CALLS_TEST_SHOTS"), look, text_width, text_height,
                          (int) (text_scale * 100 + 0.5), g_getenv ("CALLS_TEST_DARK") ? "-dark" : "");
  paintable = gtk_widget_paintable_new (window);
  settle (window, 50);
  snapshot = gtk_snapshot_new ();
  gtk_snapshot_scale (snapshot, 2, 2);
  gdk_paintable_snapshot (paintable, snapshot, gtk_widget_get_width (window), gtk_widget_get_height (window));
  node = gtk_snapshot_free_to_node (g_steal_pointer (&snapshot));
  g_assert_nonnull (node);
  texture = gsk_renderer_render_texture (gtk_native_get_renderer (GTK_NATIVE (window)), node, NULL);
  g_assert_true (gdk_texture_save_to_png (texture, path));
}


/* On its side all the keys of the dial pad are there without scrolling, and large enough for a finger */
static guint
check_keys (GtkWidget *widget,
            GtkWidget *scrolled)
{
  graphene_rect_t bounds;
  guint n = 0;

  if (GTK_IS_BUTTON (widget)) {
    g_assert_true (gtk_widget_compute_bounds (widget, scrolled, &bounds));
    if (bounds.origin.y < 0 || bounds.origin.y + bounds.size.height > gtk_widget_get_height (scrolled))
      complain ("a key is from %g to %g in a height of %d", bounds.origin.y,
                bounds.origin.y + bounds.size.height, gtk_widget_get_height (scrolled));
    if (bounds.size.height < 44 || bounds.size.width < 44)
      complain ("a key is only %gx%g", bounds.size.width, bounds.size.height);
    return 1;
  }

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child))
    n += check_keys (child, scrolled);

  return n;
}


/* Who is called and for how long is there without scrolling */
static void
check_info (GtkWidget *window)
{
  GtkWidget *scrolled = find (find (window, CUI_TYPE_CALL_DISPLAY), GTK_TYPE_SCROLLED_WINDOW);
  GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scrolled));

  if (gtk_adjustment_get_upper (adjustment) > gtk_adjustment_get_page_size (adjustment))
    complain ("name and time are %g px high, and %g are there", gtk_adjustment_get_upper (adjustment),
              gtk_adjustment_get_page_size (adjustment));
}


/* Looks at @window now, as @name */
static void
check_window (GtkWidget  *window,
              const char *name)
{
  look = name;
  settle (window, 300);
  if (gtk_widget_get_width (window) != text_width || gtk_widget_get_height (window) != text_height)
    complain ("the window is %dx%d", gtk_widget_get_width (window), gtk_widget_get_height (window));
  check (window, window, NULL);
  if (text_width > text_height) {
    GtkWidget *keypad = find (window, CUI_TYPE_KEYPAD);

    if (keypad)
      g_assert_cmpuint (check_keys (keypad, gtk_widget_get_ancestor (keypad, GTK_TYPE_SCROLLED_WINDOW)), ==, 12);
  }
  save_picture (window);
}


static void
resize (GtkWidget *window)
{
  gtk_window_set_default_size (GTK_WINDOW (window), text_width + SHADOW, text_height + SHADOW);
  gtk_window_present (GTK_WINDOW (window));
  for (guint i = 0; i < 40 && gtk_widget_get_width (window) != text_width; i++)
    settle (window, 25);
}


static CallsCallRecord *
new_record (guint       id,
            const char *target,
            gboolean    inbound,
            gboolean    answered,
            int         days)
{
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autoptr (GDateTime) end = g_date_time_add_minutes (now, -days * 24 * 60 - (int) id);

  return g_object_new (CALLS_TYPE_CALL_RECORD,
                       "id", id, "target", target, "inbound", inbound, "protocol", "tel",
                       "start", end, "answered", answered ? end : NULL, "end", end, NULL);
}


static GListStore *
new_history (void)
{
  GListStore *records = g_list_store_new (CALLS_TYPE_CALL_RECORD);
  static const struct { const char *target; gboolean inbound, answered, blocked; int days; } calls[] = {
    { "+4915550102", TRUE, FALSE, FALSE, 0 }, { "+4915550102", TRUE, FALSE, FALSE, 0 },
    { "+4915550106", FALSE, TRUE, FALSE, 0 }, { "+4915550177", TRUE, FALSE, TRUE, 1 },
    { "+4915550101", TRUE, TRUE, FALSE, 1 }, { "", TRUE, FALSE, FALSE, 3 },
    { "+4915550178", FALSE, FALSE, FALSE, 40 }, { "+4915550179", TRUE, TRUE, FALSE, 400 },
  };

  for (guint i = 0; i < G_N_ELEMENTS (calls); i++) {
    g_autoptr (CallsCallRecord) record =
      new_record (i + 1, calls[i].target, calls[i].inbound, calls[i].answered, calls[i].days);

    g_object_set (record, "blocked", calls[i].blocked, NULL);
    g_list_store_append (records, record);
  }

  return records;
}


static GtkWidget *
new_window (GListStore *records,
            const char *page)
{
  g_autoptr (GListStore) none = g_list_store_new (CALLS_TYPE_CALL_RECORD);
  GtkWidget *window = GTK_WIDGET (calls_main_window_new (app, G_LIST_MODEL (records ? records : none)));

  resize (window);
  adw_view_stack_set_visible_child_name (ADW_VIEW_STACK (find (window, ADW_TYPE_VIEW_STACK)), page);
  settle (window, 200);

  return window;
}


static void
close_dialog (GtkWidget *window)
{
  adw_dialog_force_close (adw_application_window_get_visible_dialog (ADW_APPLICATION_WINDOW (window)));
  settle (window, 100);
}


static void
show_dialog (GtkWidget  *window,
             AdwDialog  *dialog,
             const char *name)
{
  adw_dialog_present (dialog, window);
  check_window (window, name);
  close_dialog (window);
}


static void
click (GtkWidget  *root,
       const char *text)
{
  GtkWidget *label = find_text (root, text);

  g_assert_nonnull (label);
  g_signal_emit_by_name (gtk_widget_get_ancestor (label, GTK_TYPE_BUTTON), "clicked");
}


static void
load_plugin (const char *name)
{
  g_autoptr (GError) error = NULL;

  g_assert_true (calls_plugin_manager_load_plugin (calls_plugin_manager_get_default (), name, &error));
  g_assert_no_error (error);
}


/* A phone that is not there */
static void
load_dummy (void)
{
  static gboolean loaded = FALSE;

  if (!loaded)
    load_plugin ("dummy");
  loaded = TRUE;
}


static void
look_at_history (void)
{
  g_autoptr (GListStore) records = new_history ();
  GtkWidget *window = new_window (NULL, "recent");

  /* no plugin is loaded, so this has the longest banner too */
  check_window (window, "history-empty");
  gtk_window_destroy (GTK_WINDOW (window));

  window = new_window (records, "recent");
  check_window (window, "history");

#ifdef HAVE_PRIEL
  priel_context_bin_popup (PRIEL_CONTEXT_BIN (find (window, PRIEL_TYPE_CONTEXT_BIN)));
#else
  g_assert_true (gtk_widget_activate_action (find (window, CALLS_TYPE_HISTORY_ROW), "menu.popup", NULL));
#endif
  check_window (window, "history-menu");
#ifdef HAVE_PRIEL
  priel_context_bin_popdown (PRIEL_CONTEXT_BIN (find (window, PRIEL_TYPE_CONTEXT_BIN)));
#endif
  settle (window, 100);

  adw_toggle_group_set_active_name (ADW_TOGGLE_GROUP (find (window, ADW_TYPE_TOGGLE_GROUP)), "missed");
  check_window (window, "history-missed");
  g_list_store_remove_all (records);
  check_window (window, "history-none-missed");
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
look_at_details (void)
{
  g_autoptr (GPtrArray) records = g_ptr_array_new_with_free_func (g_object_unref);
  GtkWidget *window = new_window (NULL, "recent");
  static const gboolean blocked[] = { FALSE, TRUE };

  g_ptr_array_add (records, new_record (1, "+4915550177", TRUE, FALSE, 0));
  g_ptr_array_add (records, new_record (2, "+4915550177", TRUE, TRUE, 0));
  g_ptr_array_add (records, new_record (3, "+4915550177", FALSE, FALSE, 200));

  for (guint i = 0; i < G_N_ELEMENTS (blocked); i++) {
    g_autoptr (CallsCallGroup) group = calls_call_group_new (records);

    if (blocked[i])
      calls_blocklist_add ("+4915550177");
    show_dialog (window, calls_call_details_new (group), blocked[i] ? "call-blocked" : "call");
  }
  calls_blocklist_remove ("+4915550177");
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
look_at_contacts (void)
{
  GtkWidget *window = new_window (NULL, "contacts");
  GtkWidget *box = find (window, CALLS_TYPE_CONTACTS_BOX);
  GtkWidget *row;

  check_window (window, "contacts");

#ifdef HAVE_PRIEL
  click (box, _("Favorites"));
  check_window (window, "contacts-letters");
  close_dialog (window);
#endif

  row = gtk_widget_get_ancestor (find_text (box, "Jonas Petersen"), CALLS_TYPE_CONTACTS_ROW);
  g_assert_true (gtk_widget_activate (gtk_widget_get_parent (row)));
  check_window (window, "contact");
  close_dialog (window);

  gtk_editable_set_text (GTK_EDITABLE (find (box, GTK_TYPE_SEARCH_ENTRY)), "0155 501");
  check_window (window, "contacts-found");
  gtk_editable_set_text (GTK_EDITABLE (find (box, GTK_TYPE_SEARCH_ENTRY)), "xyz");
  check_window (window, "contacts-not-found");
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
look_at_no_contacts (void)
{
  GtkWidget *window = new_window (NULL, "contacts");

  check_window (window, "contacts-none");
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
look_at_menu (void)
{
  GtkWidget *window = new_window (NULL, "recent");

  gtk_menu_button_popup (GTK_MENU_BUTTON (find (window, GTK_TYPE_MENU_BUTTON)));
  check_window (window, "menu");
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
look_at_dial_pad (void)
{
  GtkWidget *window = new_window (NULL, "dial-pad");
  GtkWidget *pad = find (window, CUI_TYPE_DIALPAD);

  check_window (window, "dial-pad");
  g_object_set (pad, "number", "0155501", NULL);
  check_window (window, "dial-pad-suggestions");
  g_object_set (pad, "number", "+4930231250429876", NULL);
  check_window (window, "dial-pad-number");
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
look_at_preferences (void)
{
  GtkWidget *window = new_window (NULL, "recent");

  load_dummy ();
  g_setenv ("CALLS_DUMMY_CALL_WAITING", "on", TRUE);
  show_dialog (window, calls_preferences_dialog_new (), "preferences");
  calls_blocklist_add ("+4915550106");
  calls_blocklist_add ("+4915550177");
  adw_dialog_present (calls_preferences_dialog_new (), window);
  check_window (window, "preferences-numbers");
  click (window, _("Unblock"));
  check_window (window, "preferences-unblocked");
  close_dialog (window);
  calls_blocklist_remove ("+4915550106");
  calls_blocklist_remove ("+4915550177");
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
look_at_ussd (void)
{
  GtkWidget *window = new_window (NULL, "dial-pad");
#define CHILD(name) gtk_widget_get_template_child (window, CALLS_TYPE_MAIN_WINDOW, name)
  GtkWidget *label = GTK_WIDGET (CHILD ("ussd_label"));

  gtk_stack_set_visible_child (GTK_STACK (CHILD ("ussd_stack")), GTK_WIDGET (CHILD ("ussd_content")));
  gtk_label_set_label (GTK_LABEL (label), "Guthaben: 12,34 Euro. 1 Aufladen, 2 Tarif wechseln, 3 Zurück");
  adw_dialog_present (ADW_DIALOG (CHILD ("ussd_dialog")), window);
  check_window (window, "ussd");
  gtk_widget_set_visible (GTK_WIDGET (CHILD ("ussd_reply_button")), FALSE);
  gtk_widget_set_visible (GTK_WIDGET (CHILD ("ussd_close_button")), TRUE);
  check_window (window, "ussd-end");
#undef CHILD
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
look_at_toasts (void)
{
  const char *one[] = { "+4915550177", NULL };
  const char *two[] = { "+4915550177", "+4915550178", NULL };
  const struct { const char *name, *action; const char **numbers; } toasts[] = {
    { "toast-blocked", "win.block", one }, { "toast-unblocked", "win.unblock", one },
    { "toast-two-blocked", "win.block", two }, { "toast-two-unblocked", "win.unblock", two },
  };

  for (guint i = 0; i < G_N_ELEMENTS (toasts); i++) {
    GtkWidget *window = new_window (NULL, "recent");

    g_assert_true (gtk_widget_activate_action (window, toasts[i].action, "^as", toasts[i].numbers));
    check_window (window, toasts[i].name);
    gtk_window_destroy (GTK_WINDOW (window));
  }

  {
    GtkWidget *window = new_window (NULL, "recent");
    g_autofree char *message = g_strdup_printf (_("“%s” is not a phone number that can be dialed"), "0123 abc");

    calls_message_source_emit_message (CALLS_MESSAGE_SOURCE (calls_manager_get_default ()),
                                       message, GTK_MESSAGE_ERROR);
    check_window (window, "toast-message");
    gtk_window_destroy (GTK_WINDOW (window));
  }

  {
    g_autoptr (GListStore) records = new_history ();
    GtkWidget *window = new_window (records, "recent");
    guint ids[] = { 1, 2 };

    g_assert_true (gtk_widget_activate_action (find (window, CALLS_TYPE_HISTORY_ROW), "history.delete-calls", "@au",
                                               g_variant_new_fixed_array (G_VARIANT_TYPE_UINT32, ids, 2, sizeof (guint))));
    check_window (window, "toast-deleted");
    gtk_window_destroy (GTK_WINDOW (window));
  }
}


/* With the account in the file that main () writes */
static void
load_account (GtkWidget *window)
{
  load_plugin ("sip");
  while (g_list_model_get_n_items (calls_manager_get_origins (calls_manager_get_default ())) == 0)
    settle (window, 25);
}


static void
look_at_no_accounts (void)
{
  GtkWidget *window = GTK_WIDGET (calls_account_overview_new ());

  resize (window);
  check_window (window, "accounts-none");
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
look_at_accounts (void)
{
  /* The app has only one too */
  static GtkWidget *window = NULL;
#define CHILD(name) gtk_widget_get_template_child (window, CALLS_TYPE_ACCOUNT_OVERVIEW, name)
  GtkWidget *account;
  GtkListBox *list;

  if (!window) {
    window = GTK_WIDGET (calls_account_overview_new ());
    resize (window);
    load_account (window);
  }
  account = GTK_WIDGET (CHILD ("account_window"));
  list = GTK_LIST_BOX (CHILD ("overview"));

  resize (window);
  check_window (window, "accounts");

  g_signal_emit_by_name (list, "row-activated", CHILD ("add_row"));
  resize (account);
  check_window (account, "account-new");
  gtk_widget_set_visible (account, FALSE);
  g_signal_emit_by_name (list, "row-activated", gtk_list_box_get_row_at_index (list, 0));
  resize (account);
  check_window (account, "account-edit");
  gtk_widget_set_visible (account, FALSE);
#undef CHILD
  gtk_widget_set_visible (window, FALSE);
}


/* A finger that moves on @widget does not click it, see calls_widget_only_tap () */
static gboolean
is_only_tapped (GtkWidget *widget)
{
  g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (widget);

  for (guint i = 0; i < g_list_model_get_n_items (controllers); i++) {
    g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

    if (GTK_IS_GESTURE_DRAG (controller) &&
        gtk_gesture_single_get_touch_only (GTK_GESTURE_SINGLE (controller)) &&
        gtk_event_controller_get_propagation_phase (controller) == GTK_PHASE_CAPTURE)
      return TRUE;
  }

  return FALSE;
}


/* A number is typed on the dial pad, a VoIP address in an entry */
static void
look_at_address (void)
{
  GtkWidget *window = new_window (NULL, "dial-pad");
  GtkWidget *box;

  if (g_list_model_get_n_items (calls_manager_get_origins (calls_manager_get_default ())) == 0)
    load_account (window);
  box = find (window, CALLS_TYPE_NEW_CALL_BOX);
  check_window (window, "address-empty");
  gtk_editable_set_text (GTK_EDITABLE (find (box, GTK_TYPE_ENTRY)), "sip:jonas@example.org");
  check_window (window, "address");
  g_assert_true (is_only_tapped (find (box, GTK_TYPE_BUTTON)));
  gtk_window_destroy (GTK_WINDOW (window));
}


static CallsCall *
add_call (gboolean    inbound,
          const char *name)
{
  guint n = g_list_length (ui_calls);
  CallsCall *call = NULL;

  if (inbound) {
    raise (SIGUSR1);
  } else {
    g_autoptr (CallsOrigin) origin =
      g_list_model_get_item (calls_manager_get_origins (calls_manager_get_default ()), 0);

    calls_origin_dial (origin, "+4915550102");
  }
  while (g_list_length (ui_calls) == n)
    g_main_context_iteration (NULL, TRUE);

  g_object_get (g_list_last (ui_calls)->data, "call", &call, NULL);
  g_object_unref (call);
  calls_call_set_name (call, name);

  return call;
}


static void
end_calls (void)
{
  while (ui_calls) {
    guint n = g_list_length (ui_calls);

    for (GList *l = ui_calls; l; l = l->next)
      if (cui_call_get_state (l->data) != CUI_CALL_STATE_DISCONNECTED)
        cui_call_hang_up (l->data);
    while (g_list_length (ui_calls) == n)
      g_main_context_iteration (NULL, TRUE);
  }
}


static void
look_at_call_window (void)
{
  static const CuiAudioOutputKind phone[] = { CUI_AUDIO_OUTPUT_EARPIECE, CUI_AUDIO_OUTPUT_SPEAKER };
  static const CuiAudioOutputKind headset[] = {
    CUI_AUDIO_OUTPUT_HEADSET, CUI_AUDIO_OUTPUT_EARPIECE, CUI_AUDIO_OUTPUT_SPEAKER,
  };
  CuiAudioHandlerDummy *audio = CUI_AUDIO_HANDLER_DUMMY (cui_get_default_audio_handler ());
  GtkWidget *window, *button, *main_window;
  CallsCall *one, *two;

  load_dummy ();
  cui_audio_handler_dummy_set_outputs (audio, phone, G_N_ELEMENTS (phone));
  window = GTK_WIDGET (calls_call_window_new (app));
  main_window = new_window (NULL, "recent");
  calls_main_window_set_call_window (CALLS_MAIN_WINDOW (main_window), GTK_WINDOW (window));

  one = add_call (FALSE, names[2]);
  resize (window);
  check_window (window, "calling");
  calls_call_set_state (one, CALLS_CALL_STATE_ACTIVE);
  check_window (window, "active");
  check_info (window);
  check_window (main_window, "back-to-call");
  adw_view_stack_set_visible_child_name (ADW_VIEW_STACK (find (main_window, ADW_TYPE_VIEW_STACK)), "dial-pad");
  check_window (main_window, "dial-pad-in-call");

  button = gtk_widget_get_ancestor (find_text (window, dgettext ("call-ui", "Dial Pad")), GTK_TYPE_TOGGLE_BUTTON);
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (button), TRUE);
  check_window (window, "keypad");
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (button), FALSE);

  cui_audio_handler_dummy_set_outputs (audio, headset, G_N_ELEMENTS (headset));
  check_window (window, "headset");
  button = find (window, GTK_TYPE_MENU_BUTTON);
  g_assert_nonnull (button);
  gtk_popover_set_autohide (gtk_menu_button_get_popover (GTK_MENU_BUTTON (button)), FALSE);
  gtk_menu_button_popup (GTK_MENU_BUTTON (button));
  check_window (window, "outputs");
  gtk_menu_button_popdown (GTK_MENU_BUTTON (button));

  g_setenv ("CALLS_DUMMY_HANG_UP", "error", TRUE);
  cui_call_hang_up (g_list_nth_data (ui_calls, 0));
  check_window (window, "hang-up-failed");
  check_info (window);
  g_unsetenv ("CALLS_DUMMY_HANG_UP");

  two = add_call (TRUE, names[1]);
  settle (window, 150);
  check_window (window, "second-incoming");
  check_info (window);
  calls_call_set_state (one, CALLS_CALL_STATE_HELD);
  calls_call_set_state (two, CALLS_CALL_STATE_ACTIVE);
  check_window (window, "second-active");
  check_info (window);
  button = gtk_widget_get_ancestor (find_text (window, dgettext ("call-ui", "Dial Pad")), GTK_TYPE_TOGGLE_BUTTON);
  gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (button), TRUE);
  check_window (window, "second-keypad");
  end_calls ();

  add_call (TRUE, names[1]);
  settle (main_window, 150);
  resize (window);
  check_window (window, "incoming");
  end_calls ();

  gtk_window_destroy (GTK_WINDOW (main_window));
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
test_look (gconstpointer data)
{
  static const struct { int width, height; } sizes[] = {
    { 360, 780 }, { 780, 360 }, { 780, 328 }, /* with the bar of the shell */
  };
  static const double scales[] = { 1.0, 1.5 };
  void (*look_at) (void) = data;

  if (g_strcmp0 (_("Contacts"), "Kontakte") != 0 || g_strcmp0 (dgettext ("libadwaita", "Close"), "Schließen") != 0) {
    g_test_skip ("No German here");
    return;
  }

  if (data != look_at_no_contacts) {
    mock_individuals_add (mock_individual_new (names[1], TRUE, "work:+493023125060,cell:+4915550101,home:+494023125061"));
    mock_individuals_add (mock_individual_new (names[2], FALSE, "cell:+4915550102"));
    mock_individuals_add (mock_individual_new (names[0], FALSE, "cell:+4915550106,fax:+494023125066"));
  }

  adw_style_manager_set_color_scheme (adw_style_manager_get_default (), g_getenv ("CALLS_TEST_DARK")
                                      ? ADW_COLOR_SCHEME_FORCE_DARK : ADW_COLOR_SCHEME_FORCE_LIGHT);
  for (guint t = 0; t < G_N_ELEMENTS (scales); t++) {
    text_scale = scales[t];
    g_object_set (gtk_settings_get_default (), "gtk-xft-dpi", (int) (96 * 1024 * text_scale), NULL);
    for (guint s = 0; s < G_N_ELEMENTS (sizes); s++) {
      text_width = sizes[s].width;
      text_height = sizes[s].height;
      look_at ();
    }
  }
}


static void
on_call_added (CallsManager    *manager,
               CallsUiCallData *call)
{
  ui_calls = g_list_append (ui_calls, call);
}


static void
on_call_removed (CallsManager    *manager,
                 CallsUiCallData *call)
{
  ui_calls = g_list_remove (ui_calls, call);
}


int
main (int   argc,
      char *argv[])
{
  static const struct { const char *name; void (*look_at) (void); } pages[] = {
    { "history", look_at_history }, { "details", look_at_details }, { "contacts", look_at_contacts },
    { "no-contacts", look_at_no_contacts }, { "menu", look_at_menu }, { "dial-pad", look_at_dial_pad },
    { "preferences", look_at_preferences }, { "ussd", look_at_ussd }, { "toasts", look_at_toasts },
    { "no-accounts", look_at_no_accounts }, { "accounts", look_at_accounts },
    { "address", look_at_address }, { "call-window", look_at_call_window },
  };
  /* The C locale has no translations. GTK reads it from the environment again */
  static const char * const locales[] = { "de_DE.UTF-8", "en_US.UTF-8", "C.UTF-8" };
  g_autoptr (GError) error = NULL;
  g_autofree char *dir = g_dir_make_tmp ("calls-large-text-XXXXXX", &error);
  g_autofree char *accounts = g_build_filename (dir, "sip-account.cfg", NULL);
  int ret;

  g_assert_no_error (error);
  /* direct, so that nobody is asked for a password, and nothing is sent */
  g_file_set_contents (accounts, "[one]\nHost=sip.example.org\nUser=annika\nDisplayName=Annika Brandt\n"
                       "DirectMode=true\nAutoConnect=false\n", -1, &error);
  g_assert_no_error (error);
  g_setenv ("CALLS_SIP_ACCOUNT_FILE", accounts, TRUE);

  g_setenv ("LANGUAGE", "de", TRUE);
  g_setenv ("GTK_A11Y", "test", TRUE);
  g_setenv ("ADW_DISABLE_PORTAL", "1", TRUE);
  for (guint i = 0; i < G_N_ELEMENTS (locales); i++) {
    g_setenv ("LC_ALL", locales[i], TRUE);
    if (setlocale (LC_ALL, ""))
      break;
  }

  g_test_init (&argc, &argv, NULL);
  ignore_frame_warnings ();
  gtk_init ();

  app = GTK_APPLICATION (adw_application_new ("org.gnome.Calls", G_APPLICATION_NON_UNIQUE));
  /* The boxes listen to this signal of CallsApplication */
  g_signal_new ("main-window-closed", ADW_TYPE_APPLICATION, G_SIGNAL_RUN_FIRST,
                0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  g_assert_true (g_application_register (G_APPLICATION (app), NULL, &error));
  g_assert_no_error (error);
  g_application_set_default (G_APPLICATION (app));
  cui_init (FALSE);
  /* cui_init () takes the installed ones */
  bindtextdomain ("call-ui", g_getenv ("CALL_UI_LOCALEDIR"));
  bindtextdomain (GETTEXT_PACKAGE, g_getenv ("LOCALEDIR"));
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);
  g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);
  if (g_getenv ("CALLS_TEST_FONT"))
    g_object_set (gtk_settings_get_default (), "gtk-font-name", g_getenv ("CALLS_TEST_FONT"), NULL);

  g_signal_connect (calls_manager_get_default (), "ui-call-added", G_CALLBACK (on_call_added), NULL);
  g_signal_connect (calls_manager_get_default (), "ui-call-removed", G_CALLBACK (on_call_removed), NULL);

  for (guint i = 0; i < G_N_ELEMENTS (pages); i++) {
    g_autofree char *path = g_strconcat ("/Calls/LargeText/", pages[i].name, NULL);

    g_test_add_data_func (path, pages[i].look_at, test_look);
  }

  ret = g_test_run ();
  g_object_unref (app);
  g_remove (accounts);
  g_rmdir (dir);

  return ret;
}
