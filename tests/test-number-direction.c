/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* In a right-to-left language a phone number still goes from left to right: every view is drawn that
 * way, and the place of the "+" and the order of the digits are read from its layout. What leaves the
 * app (a number that is dialed, copied or handed on) must have none of the invisible marks for that. */

#include "calls-config.h"

#include "calls-call-record.h"
#include "calls-call-window.h"
#include "calls-contacts-provider.h"
#include "calls-contacts-row.h"
#include "calls-dial-suggestions.h"
#include "calls-history-box.h"
#include "calls-history-row.h"
#include "calls-manager.h"
#include "calls-new-call-box.h"
#include "calls-notifier.h"
#include "calls-plugin-manager.h"
#include "calls-ui-call-data.h"
#include "calls-util.h"

#include <adwaita.h>
#include <call-ui.h>
#include <folks/folks.h>
#include <signal.h>

/* with spaces a wrong direction also turns the groups around */
#define NUMBER "+49 30 23125 042"
#define CONTACT_NUMBER "+493023125042"

static GtkApplication *app;
static GPtrArray *left_app;     /* what the actions of the app were called with */
static char *notification_body;
static char *notification_action;
static GList *ui_calls;


/* These are GLib's: a notification cannot be read again, and nothing here shows it */
void
g_notification_set_body (GNotification *notification,
                         const char    *body)
{
  g_set_str (&notification_body, body);
}


void
g_notification_add_button (GNotification *notification,
                           const char    *label,
                           const char    *detailed_action)
{
  g_set_str (&notification_action, detailed_action);
}


void
g_application_send_notification (GApplication  *application,
                                 const char    *id,
                                 GNotification *notification)
{
}


/* A contact with a number */
#define TEST_TYPE_INDIVIDUAL (test_individual_get_type ())
G_DECLARE_FINAL_TYPE (TestIndividual, test_individual, TEST, INDIVIDUAL, FolksIndividual)

struct _TestIndividual {
  FolksIndividual parent_instance;
};

G_DEFINE_TYPE (TestIndividual, test_individual, FOLKS_TYPE_INDIVIDUAL)


static void
test_individual_get_property (GObject    *object,
                              guint       id,
                              GValue     *value,
                              GParamSpec *pspec)
{
  GeeHashSet *numbers = gee_hash_set_new (FOLKS_TYPE_PHONE_FIELD_DETAILS, g_object_ref, g_object_unref,
                                          NULL, NULL, NULL, NULL, NULL, NULL);
  g_autoptr (FolksPhoneFieldDetails) phone = folks_phone_field_details_new (CONTACT_NUMBER, NULL);

  gee_collection_add (GEE_COLLECTION (numbers), phone);
  g_value_take_object (value, numbers);
}


static void
test_individual_set_property (GObject      *object,
                              guint         id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
}


static void
test_individual_class_init (TestIndividualClass *klass)
{
  G_OBJECT_CLASS (klass)->get_property = test_individual_get_property;
  G_OBJECT_CLASS (klass)->set_property = test_individual_set_property;
  g_object_class_override_property (G_OBJECT_CLASS (klass), 1, "phone-numbers");
}


static void
test_individual_init (TestIndividual *self)
{
}


/* wrapped by the linker, see meson.build */
GeeCollection *__wrap_calls_contacts_provider_get_individuals (CallsContactsProvider *self);

GeeCollection *
__wrap_calls_contacts_provider_get_individuals (CallsContactsProvider *self)
{
  GeeHashSet *individuals = gee_hash_set_new (FOLKS_TYPE_INDIVIDUAL, g_object_ref, g_object_unref,
                                              NULL, NULL, NULL, NULL, NULL, NULL);
  g_autoptr (FolksIndividual) individual = g_object_new (TEST_TYPE_INDIVIDUAL, NULL);

  gee_collection_add (GEE_COLLECTION (individuals), individual);

  return GEE_COLLECTION (individuals);
}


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


static void
assert_clean (const char *number,
              const char *wanted)
{
  g_autofree char *clean = calls_number_clean (number);

  g_assert_cmpstr (number, ==, clean);
  g_assert_cmpstr (number, ==, wanted);
}


/* From the "+" on, every digit is right of the one before */
static void
assert_left_to_right (GtkLabel *label)
{
  PangoLayout *layout = gtk_label_get_layout (label);
  const char *text = pango_layout_get_text (layout);
  int last = G_MININT;

  for (const char *p = strchr (text, '+'); *p; p++) {
    PangoRectangle pos;

    if (*p != '+' && !g_ascii_isdigit (*p))
      continue;

    pango_layout_index_to_pos (layout, p - text, &pos);
    if (pos.x <= last)
      g_error ("“%s” is not from left to right", text);
    last = pos.x;
  }
}


/* Checks all labels with a number below @widget; returns how many there are */
static guint
check_labels (GtkWidget *widget)
{
  guint n = 0;

  if (!gtk_widget_get_mapped (widget))
    return 0;

  if (GTK_IS_LABEL (widget) && strchr (gtk_label_get_text (GTK_LABEL (widget)), '+')) {
    assert_left_to_right (GTK_LABEL (widget));
    n++;
  }

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child))
    n += check_labels (child);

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
find_selectable (GtkWidget *widget)
{
  if (GTK_IS_LABEL (widget) && gtk_label_get_selectable (GTK_LABEL (widget)))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find_selectable (child);

    if (found)
      return found;
  }

  return NULL;
}


/* The button (or row) for an action of the app */
static GtkWidget *
find_actionable (GtkWidget  *widget,
                 const char *action)
{
  if (GTK_IS_ACTIONABLE (widget) &&
      g_strcmp0 (gtk_actionable_get_action_name (GTK_ACTIONABLE (widget)), action) == 0)
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find_actionable (child, action);

    if (found)
      return found;
  }

  return NULL;
}


static GtkWidget *
new_window (GtkWidget *content)
{
  GtkWidget *window = adw_application_window_new (app);

  adw_application_window_set_content (ADW_APPLICATION_WINDOW (window), content);
  gtk_window_set_default_size (GTK_WINDOW (window), 360, 700);
  gtk_window_present (GTK_WINDOW (window));
  spin (300);

  return window;
}


static void
on_app_action (GSimpleAction *action,
               GVariant      *parameter,
               gpointer       data)
{
  g_ptr_array_add (left_app, g_strdup_printf ("%s %s", g_action_get_name (G_ACTION (action)),
                                              g_variant_get_string (parameter, NULL)));
}


#define assert_left_app(wanted) G_STMT_START { \
          g_assert_cmpuint (left_app->len, ==, 1); \
          assert_clean (g_ptr_array_index (left_app, 0), wanted); \
          g_ptr_array_set_size (left_app, 0); \
} G_STMT_END


static GListStore *
new_store (void)
{
  GListStore *store = g_list_store_new (CALLS_TYPE_CALL_RECORD);
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autoptr (CallsCallRecord) record = g_object_new (CALLS_TYPE_CALL_RECORD,
                                                     "id", 1, "target", NUMBER, "inbound", TRUE,
                                                     "protocol", "tel", "start", now, "end", now, NULL);

  g_list_store_append (store, record);

  return store;
}


static void
test_history (void)
{
  g_autoptr (GListStore) store = new_store ();
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *window = new_window (box);
  GtkWidget *row = find (box, CALLS_TYPE_HISTORY_ROW);

  g_assert_cmpuint (check_labels (row), ==, 1);

  g_assert_true (gtk_widget_activate_action (find (row, GTK_TYPE_LABEL), "row-history.copy-number", NULL));
  assert_left_app ("copy-number " NUMBER);

  g_assert_nonnull (find_actionable (row, "app.dial-tel"));
  gtk_widget_activate (find_actionable (row, "app.dial-tel"));
  spin (400);
  assert_left_app ("dial " NUMBER);

  gtk_window_destroy (GTK_WINDOW (window));
}


static void
on_text (GObject      *clipboard,
         GAsyncResult *result,
         gpointer      data)
{
  g_autoptr (GError) error = NULL;

  *(char **) data = gdk_clipboard_read_text_finish (GDK_CLIPBOARD (clipboard), result, &error);
  g_assert_no_error (error);
}


/* The number in the details can be selected and copied */
static void
test_details (void)
{
  g_autoptr (GListStore) store = new_store ();
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *window = new_window (box);
  g_autofree char *copied = NULL;
  GtkWidget *dialog, *number;

  g_signal_emit_by_name (find (box, GTK_TYPE_LIST_VIEW), "activate", 0);
  spin (300);
  dialog = GTK_WIDGET (adw_application_window_get_visible_dialog (ADW_APPLICATION_WINDOW (window)));
  g_assert_nonnull (dialog);
  g_assert_cmpuint (check_labels (dialog), ==, 1);

  /* only shown with the name of a contact above it */
  number = find_selectable (dialog);
  g_assert_nonnull (number);
  gtk_widget_set_visible (number, TRUE);
  spin (100);
  g_assert_cmpuint (check_labels (dialog), ==, 2);

  gtk_label_select_region (GTK_LABEL (number), 0, -1);
  g_assert_true (gtk_widget_activate_action (number, "clipboard.copy", NULL));
  gdk_clipboard_read_text_async (gtk_widget_get_clipboard (number), NULL, on_text, &copied);
  while (!copied)
    g_main_context_iteration (NULL, TRUE);
  assert_clean (copied, NUMBER);

  gtk_widget_activate (find_actionable (dialog, "app.dial-tel"));
  spin (400);
  assert_left_app ("dial " NUMBER);

  gtk_window_destroy (GTK_WINDOW (window));
}


static void
test_contact (void)
{
  g_autoptr (FolksIndividual) individual = g_object_new (TEST_TYPE_INDIVIDUAL, NULL);
  GtkWidget *list = gtk_list_box_new ();
  GtkWidget *window;

  gtk_list_box_append (GTK_LIST_BOX (list), calls_contacts_row_new (individual));
  window = new_window (list);
  g_assert_cmpuint (check_labels (list), ==, 1);
  gtk_widget_activate (find_actionable (list, "app.dial"));
  spin (400);
  assert_left_app ("dial " CONTACT_NUMBER);

  gtk_window_destroy (GTK_WINDOW (window));
}


static void
test_suggestions (void)
{
  GtkWidget *suggestions = g_object_new (CALLS_TYPE_DIAL_SUGGESTIONS, NULL);
  GtkWidget *window = new_window (suggestions);

  calls_dial_suggestions_set_number (CALLS_DIAL_SUGGESTIONS (suggestions), "3023");
  spin (200);
  g_assert_cmpuint (check_labels (suggestions), ==, 1);
  gtk_widget_activate (find_actionable (suggestions, "app.dial"));
  spin (400);
  assert_left_app ("dial " CONTACT_NUMBER);

  gtk_window_destroy (GTK_WINDOW (window));
}


static void
assert_entry (GtkWidget  *entry,
              const char *number)
{
  GtkText *text = GTK_TEXT (gtk_editable_get_delegate (GTK_EDITABLE (entry)));
  graphene_rect_t plus, end;

  assert_clean (gtk_editable_get_text (GTK_EDITABLE (entry)), number);
  gtk_text_compute_cursor_extents (text, 1, &plus, NULL);
  gtk_text_compute_cursor_extents (text, strlen (number), &end, NULL);
  g_assert_cmpfloat (plus.origin.x, <, end.origin.x);
}


/* The entry above the keys, and the one for an address with the row that calls it */
static void
test_dial_pad (void)
{
  GtkWidget *box = GTK_WIDGET (calls_new_call_box_new ());
  GtkWidget *window = new_window (box);
  GtkWidget *dialpad = find (box, CUI_TYPE_DIALPAD);
  GtkWidget *address = NULL;

  cui_dialpad_set_number (CUI_DIALPAD (dialpad), CONTACT_NUMBER);
  spin (100);
  assert_entry (find (dialpad, GTK_TYPE_ENTRY), CONTACT_NUMBER);
  assert_clean (cui_dialpad_get_number (CUI_DIALPAD (dialpad)), CONTACT_NUMBER);

  /* and no suggestion any more */
  cui_dialpad_set_number (CUI_DIALPAD (dialpad), "");

  /* only shown for a SIP account */
  for (GtkWidget *child = gtk_widget_get_parent (dialpad); child && !address; child = gtk_widget_get_parent (child)) {
    for (GtkWidget *c = gtk_widget_get_first_child (child); c; c = gtk_widget_get_next_sibling (c)) {
      if (GTK_IS_ENTRY (c) && gtk_widget_has_css_class (c, "address-entry"))
        address = c;
    }
  }
  g_assert_nonnull (address);
  gtk_widget_set_visible (dialpad, FALSE);
  gtk_widget_set_visible (address, TRUE);
  gtk_widget_set_visible (gtk_widget_get_ancestor (GTK_WIDGET (gtk_widget_get_template_child (box, CALLS_TYPE_NEW_CALL_BOX, "result")), GTK_TYPE_LIST_BOX), TRUE);
  gtk_editable_set_text (GTK_EDITABLE (address), CONTACT_NUMBER);
  spin (200);
  assert_entry (address, CONTACT_NUMBER);
  g_assert_cmpuint (check_labels (box), ==, 1);

  gtk_window_destroy (GTK_WINDOW (window));
}


static void
on_call_added (CallsManager    *manager,
               CallsUiCallData *call)
{
  ui_calls = g_list_append (ui_calls, call);
}


static CuiCall *
add_call (gboolean inbound)
{
  guint n = g_list_length (ui_calls);
  g_autoptr (CallsCall) call = NULL;

  if (inbound) {
    raise (SIGUSR1);
  } else {
    g_autoptr (CallsOrigin) origin =
      g_list_model_get_item (calls_manager_get_origins (calls_manager_get_default ()), 0);

    calls_origin_dial (origin, NUMBER);
  }

  while (g_list_length (ui_calls) == n)
    g_main_context_iteration (NULL, TRUE);
  spin (150);

  g_object_get (g_list_last (ui_calls)->data, "call", &call, NULL);
  calls_call_set_name (call, NULL);
  if (!inbound)
    calls_call_set_state (call, CALLS_CALL_STATE_ACTIVE);
  spin (200);

  return CUI_CALL (g_list_last (ui_calls)->data);
}


/* The call display and the row of the other call; then a call that is missed */
static void
test_call (void)
{
  g_autoptr (CallsNotifier) notifier = calls_notifier_new ();
  g_autofree char *action = NULL;
  g_autofree char *number = NULL;
  GtkWidget *window = GTK_WIDGET (calls_call_window_new (app));
  CuiCall *call = add_call (FALSE);

  gtk_window_set_default_size (GTK_WINDOW (window), 360, 700);
  spin (300);
  g_assert_cmpuint (check_labels (window), ==, 1);

  add_call (FALSE);
  g_assert_cmpuint (check_labels (window), ==, 2);
  assert_clean (cui_call_get_id (call), NUMBER);
  calls_manager_hang_up_all_calls (calls_manager_get_default ());
  spin (300);

  call = add_call (TRUE);
  number = calls_number_isolate (cui_call_get_id (call));
  action = g_strconcat ("app.dial::", cui_call_get_id (call), NULL);
  cui_call_hang_up (call);
  spin (300);
  g_assert_nonnull (notification_body);
  g_assert_nonnull (strstr (notification_body, number));
  assert_clean (notification_action, action);

  gtk_window_destroy (GTK_WINDOW (window));
}


int
main (int   argc,
      char *argv[])
{
  /* "dial-tel" is the manager's, and leads to "dial" */
  static const GActionEntry entries[] = {
    { "dial", on_app_action, "s" },
    { "copy-number", on_app_action, "s" },
  };
  g_autoptr (GError) error = NULL;
  CallsManager *manager;

  g_test_init (&argc, &argv, NULL);
  gtk_init ();
  gtk_widget_set_default_direction (GTK_TEXT_DIR_RTL);
  left_app = g_ptr_array_new_with_free_func (g_free);

  app = GTK_APPLICATION (adw_application_new ("org.gnome.Calls", G_APPLICATION_NON_UNIQUE));
  /* The boxes listen to this signal of CallsApplication */
  g_signal_new ("main-window-closed", ADW_TYPE_APPLICATION, G_SIGNAL_RUN_FIRST,
                0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  g_assert_true (g_application_register (G_APPLICATION (app), NULL, &error));
  g_assert_no_error (error);
  g_application_set_default (G_APPLICATION (app));
  g_action_map_add_action_entries (G_ACTION_MAP (app), entries, G_N_ELEMENTS (entries), NULL);
  cui_init (FALSE);
  g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);

  manager = calls_manager_get_default ();
  g_signal_connect (manager, "ui-call-added", G_CALLBACK (on_call_added), NULL);
  g_assert_true (calls_plugin_manager_load_plugin (calls_plugin_manager_get_default (), "dummy", &error));
  g_assert_no_error (error);

  g_test_add_func ("/Calls/NumberDirection/history", test_history);
  g_test_add_func ("/Calls/NumberDirection/details", test_details);
  g_test_add_func ("/Calls/NumberDirection/contact", test_contact);
  g_test_add_func ("/Calls/NumberDirection/suggestions", test_suggestions);
  g_test_add_func ("/Calls/NumberDirection/dial_pad", test_dial_pad);
  g_test_add_func ("/Calls/NumberDirection/call", test_call);

  return g_test_run ();
}
