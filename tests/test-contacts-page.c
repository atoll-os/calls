/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* The page with the contacts, in the whole main window. All names and numbers are invented.
 *
 * CALLS_TEST_SHOTS=DIR additionally writes pictures to DIR.
 * CALLS_TEST_INJECT=bench/inject of Priel's source additionally plays touches, in a headless mutter with
 * one monitor of 360x780 and PipeWire.
 */

#include "calls-config.h"

#include "calls-blocklist.h"
#include "calls-call-details.h"
#include "calls-call-group.h"
#include "calls-call-record.h"
#include "calls-contact.h"
#include "calls-contact-details.h"
#include "calls-contacts-box.h"
#include "calls-contacts-provider.h"
#include "calls-contacts-row.h"
#include "calls-main-window.h"
#include "calls-manager.h"
#include "calls-preferences-dialog.h"
#include "calls-settings.h"
#include "frame-warnings.h"
#include "mock-individual.h"

#include <adwaita.h>
#include <glib/gi18n.h>
#include <call-ui.h>

#ifdef HAVE_PRIEL
#include <priel.h>
#endif

static GtkApplication *app;
static GPtrArray *left_app;     /* what the actions of the app were called with */
static MockIndividual *without_number;

static const struct {
  const char *name;
  gboolean    favourite;
  const char *numbers;
} contacts[] = {
  { "Zoe Winter", TRUE, "cell:+4915550100" },
  { "Jonas Petersen", TRUE, "work:+493023125060,cell:+4915550101,home:+494023125061" },
  { "Annika Brandt", FALSE, "cell:+4915550102" },
  { "Özlem Aydın", FALSE, "cell:+4915550103" },
  { "Oskar Lindner", FALSE, "home:030 23125 064" },
  { "Ärztehaus Nord", FALSE, "work:+494023125065,fax:+494023125066" },
  { "Anton Berger", FALSE, "cell:+4915550104" },
  { "+493023125067", FALSE, ":+493023125067" },
  { "Britta Hoffmann", FALSE, "cell:+4915550105" },
  { "Clemens Freiherr von Hohenstein-Wittgenau", FALSE, "cell:+4915550106,cell:+4915550106" },
  { "Dana Krüger", FALSE, "cell:+4915550107" },
  { "Elif Demir", FALSE, "cell:+4915550108" },
  { "Finn Albers", FALSE, "cell:+4915550109" },
  { "Greta Sommer", FALSE, "cell:+4915550110" },
  { "Hannes Vogt", FALSE, "cell:+4915550111" },
  { "Ida Neumann", FALSE, "cell:+4915550112" },
  { "Kai Schröder", FALSE, "cell:+4915550113" },
  { "Lena Fischer", FALSE, "cell:+4915550114" },
  { "Mats Jensen", FALSE, "cell:+4915550115" },
  { "Nora Pohl", FALSE, "cell:+4915550116" },
  { "Paula Reuter", FALSE, "cell:+4915550117" },
  { "Rasmus Thiel", FALSE, "cell:+4915550118" },
  { "Sina Ulrich", FALSE, "cell:+4915550119" },
  { "Tom Zander", FALSE, "cell:+4915550120" },
};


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
  guint *n_frames = data;

  (*n_frames)++;
  gtk_widget_queue_draw (window);

  return *n_frames < 3 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}


/* The time is for timers. On a busy computer nothing else may have got its turn in it, so this also waits
 * until every window has painted three frames, and then until there is nothing left to do */
static void
spin (guint ms)
{
  g_autolist (GtkWidget) windows = NULL;
  gboolean done = FALSE, late = FALSE;
  guint limit;

  g_timeout_add (ms, on_timeout, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);

  windows = gtk_window_list_toplevels ();
  g_list_foreach (windows, (GFunc) g_object_ref, NULL);
  limit = g_timeout_add_seconds (20, on_timeout, &late);

  for (GList *l = windows; l; l = l->next) {
    guint n_frames = 0, tick;

    if (!gtk_widget_get_mapped (l->data))
      continue;

    tick = gtk_widget_add_tick_callback (l->data, on_tick, &n_frames, NULL);
    while (n_frames < 3 && !late && gtk_widget_get_mapped (l->data))
      g_main_context_iteration (NULL, TRUE);
    if (n_frames < 3)
      gtk_widget_remove_tick_callback (l->data, tick);
  }

  done = FALSE;
  g_idle_add_full (G_PRIORITY_LOW, on_timeout, &done, NULL);
  while (!done && !late)
    g_main_context_iteration (NULL, TRUE);

  /* There is always something to do in a window that paints without an end, or never */
  if (late)
    g_error ("The window is not done after 20 s");
  g_source_remove (limit);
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


/* A label with that text; for a button, its label or tooltip */
static GtkWidget *
find_text (GtkWidget  *widget,
           const char *text)
{
  if (!gtk_widget_get_mapped (widget))
    return NULL;

  if ((GTK_IS_LABEL (widget) && strstr (gtk_label_get_label (GTK_LABEL (widget)), text)) ||
      (GTK_IS_BUTTON (widget) && g_strcmp0 (gtk_widget_get_tooltip_text (widget), text) == 0))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find_text (child, text);

    if (found)
      return found;
  }

  return NULL;
}


/* Its header bar says what a dialog is */
#define assert_title(dialog, title) \
        g_assert_nonnull (find_text (find (GTK_WIDGET (dialog), ADW_TYPE_HEADER_BAR), title))


/* A button with exactly that label */
static GtkWidget *
find_button (GtkWidget  *widget,
             const char *label)
{
  if (GTK_IS_BUTTON (widget) && gtk_widget_get_mapped (widget) &&
      g_strcmp0 (gtk_button_get_label (GTK_BUTTON (widget)), label) == 0)
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find_button (child, label);

    if (found)
      return found;
  }

  return NULL;
}


static void
click (GtkWidget *widget)
{
  GtkWidget *button = GTK_IS_BUTTON (widget) ? widget : gtk_widget_get_ancestor (widget, GTK_TYPE_BUTTON);

  g_assert_nonnull (button);
  g_assert_true (gtk_widget_is_sensitive (button));
  g_signal_emit_by_name (button, "clicked");
  spin (300);
}


static GtkWidget *
new_window (GListStore *records,
            int         width,
            int         height)
{
  g_autoptr (GListStore) none = g_list_store_new (CALLS_TYPE_CALL_RECORD);
  GtkWidget *window = GTK_WIDGET (calls_main_window_new (app, G_LIST_MODEL (records ? records : none)));

  gtk_window_set_default_size (GTK_WINDOW (window), width, height);
  gtk_window_present (GTK_WINDOW (window));
  spin (200);

  return window;
}


static AdwViewStack *
get_pages (GtkWidget *window)
{
  return ADW_VIEW_STACK (find (window, ADW_TYPE_VIEW_STACK));
}


static GtkWidget *
show_contacts (GtkWidget *window)
{
  adw_view_stack_set_visible_child_name (get_pages (window), "contacts");
  spin (400);

  return find (window, CALLS_TYPE_CONTACTS_BOX);
}


static AdwDialog *
get_dialog (GtkWidget *window)
{
  return adw_application_window_get_visible_dialog (ADW_APPLICATION_WINDOW (window));
}


static void
close_window (GtkWidget *window)
{
  if (get_dialog (window))
    adw_dialog_force_close (get_dialog (window));
  gtk_window_destroy (GTK_WINDOW (window));
  spin (50);
}


/* The names in the list, "Zoe Winter, Jonas Petersen | Annika Brandt": a bar between the sections */
static char *
describe (GtkWidget *box)
{
  GListModel *model = G_LIST_MODEL (gtk_list_view_get_model (GTK_LIST_VIEW (find (box, GTK_TYPE_LIST_VIEW))));
  GString *text = g_string_new (NULL);

  for (guint i = 0; i < g_list_model_get_n_items (model); i++) {
    g_autoptr (FolksIndividual) individual = g_list_model_get_item (model, i);
    guint start, end;

    gtk_section_model_get_section (GTK_SECTION_MODEL (model), i, &start, &end);
    if (i > 0)
      g_string_append (text, start == i ? " | " : ", ");
    g_string_append (text, folks_individual_get_display_name (individual));
  }

  return g_string_free (text, FALSE);
}


static void
search (GtkWidget  *box,
        const char *text)
{
  gtk_editable_set_text (GTK_EDITABLE (find (box, GTK_TYPE_SEARCH_ENTRY)), text);
  spin (400);
}


#define assert_shown(box, wanted) G_STMT_START { \
          g_autofree char *_shown = describe (box); \
          g_assert_cmpstr (_shown, ==, wanted); \
} G_STMT_END


#define assert_dialled(wanted) G_STMT_START { \
          g_assert_cmpuint (left_app->len, ==, 1); \
          g_assert_cmpstr (g_ptr_array_index (left_app, 0), ==, wanted); \
          g_ptr_array_set_size (left_app, 0); \
} G_STMT_END


/* The row of the list, not the title */
static GtkWidget *
find_row (GtkWidget  *box,
          const char *name)
{
  GtkWidget *label = find_text (find (box, GTK_TYPE_LIST_VIEW), name);

  return label ? gtk_widget_get_ancestor (label, CALLS_TYPE_CONTACTS_ROW) : NULL;
}


/* The list may show somebody else in a row until it has its size */
static GtkWidget *
wait_for_row (GtkWidget  *box,
              const char *name)
{
  for (guint i = 0; i < 100; i++) {
    GtkWidget *row = find_row (box, name);

    if (row && gtk_widget_get_width (row) > 0 && gtk_widget_get_child_visible (gtk_widget_get_parent (row))) {
      spin (50);
      if (row == find_row (box, name))
        return row;
    }
    spin (50);
  }

  g_assert_not_reached ();
}


static void
activate_row (GtkWidget  *box,
              const char *name)
{
  GtkWidget *item = gtk_widget_get_parent (wait_for_row (box, name));

  g_assert_true (gtk_widget_activate (item));
  spin (300);
}


/* Only the one warning that is not about Calls does not end a test */
static void
test_warnings (void)
{
  if (g_test_subprocess ()) {
    g_warn_message ("Gdk", "gdkframetimings.c", 1, "gdk_frame_timings_throttling_hint", "another");
    return;
  }

  g_warn_message ("Gdk", "gdkframetimings.c", 1, "gdk_frame_timings_throttling_hint",
                  "self->result != GDK_FRAME_PREPARING");
  g_test_trap_subprocess (NULL, 0, G_TEST_SUBPROCESS_DEFAULT);
  g_test_trap_assert_failed ();
}


static void
test_letters (void)
{
  const char *letters[][2] = {
    { "Annika", "A" }, { "annika", "A" }, { "Ärztehaus", "A" }, { "  Özlem", "O" },
    { "+49 30", "#" }, { "", "#" }, { NULL, "#" }, { "Жанна", "Ж" }, { "王", "#" },
  };

  for (guint i = 0; i < G_N_ELEMENTS (letters); i++) {
    g_autofree char *letter = calls_contact_get_letter (letters[i][0]);

    g_assert_cmpstr (letter, ==, letters[i][1]);
  }

  g_assert_cmpint (calls_contact_compare_letters ("A", "B"), <, 0);
  g_assert_cmpint (calls_contact_compare_letters ("Z", "#"), <, 0);
  g_assert_cmpint (calls_contact_compare_letters ("#", "#"), ==, 0);
}


static void
test_numbers (void)
{
  g_autoptr (FolksIndividual) individual =
    mock_individual_new ("Annika Brandt", FALSE, "fax:+491,home:+492,cell:+493,:+494,pref:+495,cell:+493,work:+493");
  g_autoptr (GPtrArray) numbers = calls_contact_get_numbers (individual);
  const char *wanted[][2] = {
    { "+495", NULL }, { "+493", "Mobile" }, { "+492", "Home" }, { "+494", NULL }, { "+491", "Fax" },
  };

  g_assert_cmpuint (numbers->len, ==, G_N_ELEMENTS (wanted));
  for (guint i = 0; i < numbers->len; i++) {
    CallsContactNumber *number = g_ptr_array_index (numbers, i);

    g_assert_cmpstr (number->number, ==, wanted[i][0]);
    g_assert_cmpstr (number->type, ==, wanted[i][1]);
  }
}


static void
test_matches (void)
{
  g_autoptr (FolksIndividual) one = mock_individual_new ("Özlem Aydın", FALSE, "cell:+4915550103");
  g_autoptr (FolksIndividual) two = mock_individual_new ("Oskar 3000 Lindner", FALSE, "home:030 23125 064");

  g_assert_true (calls_contact_matches (one, "özl"));
  g_assert_true (calls_contact_matches (one, "ozl"));
  g_assert_true (calls_contact_matches (one, " ayd "));
  g_assert_false (calls_contact_matches (one, "lem"));
  g_assert_true (calls_contact_matches (one, "0155 501"));
  g_assert_true (calls_contact_matches (one, "\u2066+49 155\u2069"));
  g_assert_false (calls_contact_matches (one, "0156"));
  g_assert_false (calls_contact_matches (one, "Haus 155"));
  /* saved without the country code */
  g_assert_true (calls_contact_matches (two, "+49 30 23125"));
  g_assert_true (calls_contact_matches (two, "0049 30 231"));
  g_assert_false (calls_contact_matches (two, "+49 40 23125"));
  g_assert_true (calls_contact_matches (two, "3000"));
}


static void
test_list (void)
{
  GtkWidget *window = new_window (NULL, 360, 720);
  GtkWidget *box = show_contacts (window);
  GtkWidget *row;

  assert_shown (box,
                "Jonas Petersen, Zoe Winter | Annika Brandt, Anton Berger, Ärztehaus Nord | Britta Hoffmann | "
                "Clemens Freiherr von Hohenstein-Wittgenau | Dana Krüger | Elif Demir | Finn Albers | "
                "Greta Sommer | Hannes Vogt | Ida Neumann | Kai Schröder | Lena Fischer | Mats Jensen | "
                "Nora Pohl | Oskar Lindner, Özlem Aydın | Paula Reuter | Rasmus Thiel | Sina Ulrich | "
                "Tom Zander | +493023125067");

  /* from the first title on, which with Priel is also a button for the finger */
#ifdef HAVE_PRIEL
  g_assert_cmpint (gtk_widget_get_height (gtk_widget_get_ancestor (find_text (box, "Favorites"), GTK_TYPE_BUTTON)), >=, 48);
#else
  g_assert_nonnull (find_text (box, "Favorites"));
#endif
  g_assert_cmpfloat (gtk_adjustment_get_value (gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (find (box, GTK_TYPE_SCROLLED_WINDOW)))), <=, 0);

  row = find_row (box, "Annika Brandt");
  g_assert_cmpint (gtk_widget_get_height (gtk_widget_get_parent (row)), <=, 60);
  g_assert_cmpint (gtk_widget_get_height (find_text (row, "Call")), >=, 48);

  close_window (window);
}


static void
on_after_paint (GdkFrameClock *clock,
                GtkAdjustment *adjustment)
{
  /* the list has its size */
  if (gtk_adjustment_get_upper (adjustment) > 0)
    g_assert_cmpfloat (gtk_adjustment_get_value (adjustment), <=, 0);
}


/* Whoever is at the top sees a new favorite in every frame, and the title above it */
static void
test_top (void)
{
  GtkWidget *window = new_window (NULL, 360, 720);
  GtkWidget *box = show_contacts (window);
  GtkWidget *scrolled_window = find (box, GTK_TYPE_SCROLLED_WINDOW);
  GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scrolled_window));
  GdkFrameClock *clock = gtk_widget_get_frame_clock (window);

  g_signal_connect (clock, "after-paint", G_CALLBACK (on_after_paint), adjustment);
  mock_individual_set_favourite (without_number, TRUE);
  mock_individual_set_numbers (without_number, "cell:+4915550199");
  spin (500);
  g_assert_nonnull (find_row (box, "Aaron Test"));
  mock_individual_set_numbers (without_number, NULL);
  mock_individual_set_favourite (without_number, FALSE);
  spin (500);
  g_signal_handlers_disconnect_by_func (clock, on_after_paint, adjustment);

  close_window (window);
}


/* A contact changes while the list is there */
static void
test_changes (void)
{
  GtkWidget *window = new_window (NULL, 360, 720);
  GtkWidget *box = show_contacts (window);
  g_autofree char *before = describe (box);
  g_autofree char *favourite = g_strconcat ("Aaron Test, ", before, NULL);
  const char *rest = strstr (before, " | ") + 3;
  g_autofree char *first = g_strndup (before, rest - before);
  g_autofree char *with = g_strconcat (first, "Aaron Test, ", rest, NULL);

  g_assert_null (strstr (before, "Aaron"));

  /* the first number of a contact that was there before */
  mock_individual_set_numbers (without_number, "cell:+4915550199");
  spin (100);
  assert_shown (box, with);

  mock_individual_set_favourite (without_number, TRUE);
  spin (100);
  assert_shown (box, favourite);

  mock_individual_set_favourite (without_number, FALSE);
  mock_individual_set_name (without_number, "Zz");
  spin (100);
  search (box, "Zz");
  assert_shown (box, "Zz");
  search (box, "");

  mock_individual_set_name (without_number, "Aaron Test");
  mock_individual_set_numbers (without_number, NULL);
  spin (100);
  assert_shown (box, before);

  close_window (window);
}


static void
test_search (void)
{
  GtkWidget *window = new_window (NULL, 360, 720);
  GtkWidget *box = show_contacts (window);
  GtkWidget *entry = find (box, GTK_TYPE_SEARCH_ENTRY);
  g_autofree char *all = describe (box);
  graphene_rect_t bounds;

  g_assert_cmpstr (gtk_search_entry_get_placeholder_text (GTK_SEARCH_ENTRY (entry)), ==, "Search name or number");

  /* below the list, and at the top in a wide window */
  g_assert_true (gtk_widget_compute_bounds (entry, box, &bounds));
  g_assert_cmpfloat (bounds.origin.y, >, gtk_widget_get_height (box) / 2.0);

  search (box, "brit");
  assert_shown (box, "Britta Hoffmann");
  search (box, "030 23125 064");
  assert_shown (box, "Oskar Lindner");
  search (box, "nobody");
  g_assert_nonnull (find_text (box, "No Contacts Found"));

  /* Enter shows the first one, and does not call */
  search (box, "jonas");
  g_signal_emit_by_name (entry, "activate");
  spin (300);
  g_assert_true (CALLS_IS_CONTACT_DETAILS (get_dialog (window)));
  g_assert_cmpuint (left_app->len, ==, 0);
  adw_dialog_force_close (get_dialog (window));

  g_signal_emit_by_name (entry, "stop-search");
  spin (300);
  assert_shown (box, all);
  close_window (window);

  window = new_window (NULL, 900, 640);
  box = show_contacts (window);
  g_assert_true (gtk_widget_compute_bounds (find (box, GTK_TYPE_SEARCH_ENTRY), box, &bounds));
  g_assert_cmpfloat (bounds.origin.y, <, 60);
  close_window (window);
}


/* No touch in Xvfb: whether it has what calls_widget_only_tap () adds */
static gboolean
is_only_tapped (GtkWidget *widget)
{
  for (; widget; widget = gtk_widget_get_parent (widget)) {
    g_autoptr (GListModel) controllers = gtk_widget_observe_controllers (widget);

    for (guint i = 0; i < g_list_model_get_n_items (controllers); i++) {
      g_autoptr (GtkEventController) controller = g_list_model_get_item (controllers, i);

      if (G_OBJECT_TYPE (controller) == GTK_TYPE_GESTURE_DRAG &&
          gtk_gesture_single_get_touch_only (GTK_GESTURE_SINGLE (controller)) &&
          gtk_event_controller_get_propagation_phase (controller) == GTK_PHASE_CAPTURE)
        return TRUE;
    }
    /* what is around it has gestures of its own */
    if (GTK_IS_LIST_VIEW (widget) || GTK_IS_LIST_BOX (widget) || GTK_IS_VIEWPORT (widget))
      break;
  }

  return FALSE;
}


/* Only a button calls, and with several numbers the user says which */
static void
test_call (void)
{
  GtkWidget *window = new_window (NULL, 360, 900);
  GtkWidget *box = show_contacts (window);
  GtkWidget *label, *number;

  activate_row (box, "Annika Brandt");
  g_assert_true (CALLS_IS_CONTACT_DETAILS (get_dialog (window)));
  assert_title (get_dialog (window), "Contact");
  g_assert_cmpuint (left_app->len, ==, 0);
  g_assert_nonnull (find_text (GTK_WIDGET (get_dialog (window)), "+4915550102"));
  adw_dialog_force_close (get_dialog (window));

  g_assert_true (is_only_tapped (find_text (find_row (box, "Annika Brandt"), "Call")));
  click (find_text (find_row (box, "Annika Brandt"), "Call"));
  assert_dialled ("dial +4915550102");
  g_assert_null (get_dialog (window));

  /* the same number twice is one */
  click (find_text (find_row (box, "Clemens"), "Call"));
  assert_dialled ("dial +4915550106");

  click (find_text (find_row (box, "Jonas Petersen"), "Choose a Number to Call"));
  g_assert_true (CALLS_IS_CONTACT_DETAILS (get_dialog (window)));
  g_assert_cmpuint (left_app->len, ==, 0);

  label = find_text (GTK_WIDGET (get_dialog (window)), "+493023125060");
  g_assert_true (gtk_label_get_selectable (GTK_LABEL (label)));
  number = gtk_widget_get_ancestor (label, GTK_TYPE_LIST_BOX_ROW);
  g_assert_nonnull (find_text (number, "Work"));
  /* a tap on the row next to the button does nothing */
  gtk_widget_activate (number);
  spin (100);
  g_assert_cmpuint (left_app->len, ==, 0);

  g_assert_true (is_only_tapped (find_text (number, "Call")));
  gtk_widget_activate (find_text (number, "Call"));
  spin (400);
  assert_dialled ("dial +493023125060");
  g_assert_null (get_dialog (window));

  close_window (window);
}


/* The title of a section leads to the others */
static void
test_jump (void)
{
#ifdef HAVE_PRIEL
  GtkWidget *window = new_window (NULL, 360, 500);
  GtkWidget *box = show_contacts (window);
  GtkWidget *scrolled_window = find (box, GTK_TYPE_SCROLLED_WINDOW);
  GtkWidget *row;
  AdwDialog *dialog;
  graphene_rect_t bounds;

  g_assert_true (find_row (box, "Lena Fischer") == NULL ||
                 !gtk_widget_get_child_visible (gtk_widget_get_parent (find_row (box, "Lena Fischer"))));

  click (find_text (box, "Favorites"));
  dialog = get_dialog (window);
  g_assert_true (PRIEL_IS_SECTION_SHEET (dialog));
  click (find_text (GTK_WIDGET (dialog), "L"));
  spin (500);
  g_assert_null (get_dialog (window));

  row = find_row (box, "Lena Fischer");
  g_assert_nonnull (row);
  g_assert_true (gtk_widget_compute_bounds (gtk_widget_get_parent (row), scrolled_window, &bounds));
  /* right below its title, which is at the top and hides nothing of the row */
  g_assert_cmpfloat (bounds.origin.y, >=, 48);
  g_assert_cmpfloat (bounds.origin.y, <, 60);

  /* the title stays while the rows pass */
  {
    GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (scrolled_window));
    GtkWidget *pinned = find (box, PRIEL_TYPE_PINNED_HEADER);
    GtkWidget *title;
    graphene_rect_t after;

    gtk_adjustment_set_value (adjustment, gtk_adjustment_get_value (adjustment) + 20);
    spin (200);
    title = find_text (gtk_widget_get_next_sibling (gtk_widget_get_first_child (pinned)), "L");
    g_assert_nonnull (title);
    g_assert_true (gtk_widget_compute_bounds (title, scrolled_window, &bounds));
    g_assert_cmpfloat (bounds.origin.y, >=, 0);
    g_assert_cmpfloat (bounds.origin.y, <, 40);

    /* and it is the right one, where it was, when a contact comes in above */
    g_assert_true (gtk_widget_compute_bounds (gtk_widget_get_parent (row), scrolled_window, &bounds));
    mock_individual_set_numbers (without_number, "cell:+4915550199");
    spin (400);
    g_assert_nonnull (find_text (gtk_widget_get_next_sibling (gtk_widget_get_first_child (pinned)), "L"));
    row = find_row (box, "Lena Fischer");
    g_assert_nonnull (row);
    g_assert_true (gtk_widget_compute_bounds (gtk_widget_get_parent (row), scrolled_window, &after));
    g_assert_cmpfloat_with_epsilon (after.origin.y, bounds.origin.y, 1);
    mock_individual_set_numbers (without_number, NULL);
    spin (400);
  }

  close_window (window);
#else
  g_test_skip ("Built without Priel");
#endif
}


static CallsCallRecord *
new_record (guint      id,
            gboolean   inbound,
            gboolean   answered,
            GDateTime *end)
{
  return g_object_new (CALLS_TYPE_CALL_RECORD,
                       "id", id, "target", "+4915550177", "inbound", inbound, "protocol", "tel",
                       "start", end, "answered", answered ? end : NULL, "end", end, NULL);
}


/* Who has the focus on an X server is not up to the test: other tests have their windows there too */
static gboolean is_active;

gboolean __wrap_gtk_window_is_active (GtkWindow *window);

gboolean
__wrap_gtk_window_is_active (GtkWindow *window)
{
  return is_active;
}


/* Missed calls are counted until somebody looks at them, over a restart too */
static void
test_missed (void)
{
  CallsSettings *settings = calls_settings_get_default ();
  g_autoptr (GListStore) records = g_list_store_new (CALLS_TYPE_CALL_RECORD);
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autoptr (GDateTime) before = g_date_time_add_hours (now, -2);
  g_autoptr (CallsCallRecord) old = new_record (1, TRUE, FALSE, before);
  g_autoptr (CallsCallRecord) missed = new_record (2, TRUE, FALSE, now);
  g_autoptr (CallsCallRecord) answered = new_record (3, TRUE, TRUE, now);
  g_autoptr (CallsCallRecord) ringing = new_record (4, TRUE, FALSE, NULL);
  g_autoptr (CallsCallRecord) blocked = new_record (5, TRUE, FALSE, now);
  GtkWidget *window;
  AdwViewStackPage *page;

  /* the first start: nothing in the history is new */
  g_list_store_append (records, old);
  calls_settings_set_missed_calls_seen (settings, 0);
  window = new_window (records, 360, 720);
  show_contacts (window);
  page = adw_view_stack_get_page (get_pages (window), adw_view_stack_get_child_by_name (get_pages (window), "recent"));
  g_assert_cmpuint (adw_view_stack_page_get_badge_number (page), ==, 0);
  g_assert_cmpint (calls_settings_get_missed_calls_seen (settings), >, 0);

  calls_settings_set_missed_calls_seen (settings, g_date_time_to_unix (before));
  g_list_store_insert (records, 0, missed);
  g_list_store_insert (records, 0, answered);
  g_list_store_insert (records, 0, ringing);
  /* the user does not want to know of this one */
  g_object_set (blocked, "blocked", TRUE, NULL);
  g_list_store_insert (records, 0, blocked);
  g_assert_cmpuint (adw_view_stack_page_get_badge_number (page), ==, 1);
  g_object_set (ringing, "end", now, NULL);
  g_assert_cmpuint (adw_view_stack_page_get_badge_number (page), ==, 2);
  g_assert_true (adw_view_stack_page_get_needs_attention (page));

  /* the page is there, but the user is in another window */
  adw_view_stack_set_visible_child_name (get_pages (window), "recent");
  spin (100);
  g_assert_cmpuint (adw_view_stack_page_get_badge_number (page), ==, 2);

  is_active = TRUE;
  g_object_notify (G_OBJECT (window), "is-active");
  g_assert_cmpuint (adw_view_stack_page_get_badge_number (page), ==, 0);
  g_assert_cmpint (calls_settings_get_missed_calls_seen (settings), >=, g_date_time_to_unix (now));
  is_active = FALSE;

  close_window (window);
}


/* What a long press on the history offers is in the details of a call too */
static void
test_call_details (void)
{
  g_autoptr (GPtrArray) records = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autoptr (CallsCallGroup) group = NULL;
  GtkWidget *window = new_window (NULL, 360, 720);
  AdwDialog *dialog;

  g_ptr_array_add (records, new_record (1, TRUE, FALSE, now));
  group = calls_call_group_new (records);
  dialog = calls_call_details_new (group);
  adw_dialog_present (dialog, window);
  spin (300);
  assert_title (dialog, "Call Details");
  g_assert_true (is_only_tapped (gtk_widget_get_ancestor (find_text (GTK_WIDGET (dialog), "Call"), GTK_TYPE_BUTTON)));
  click (find_text (GTK_WIDGET (dialog), "Copy Number"));
  assert_dialled ("copy-number +4915550177");

  close_window (window);
}


static AdwAvatar *
get_avatar (GtkWidget *row)
{
  return ADW_AVATAR (find (row, ADW_TYPE_AVATAR));
}


/* The list keeps small copies of the photos, and a row never has the one of somebody else */
static void
test_photo (void)
{
  g_autofree char *path = g_build_filename (g_get_user_data_dir (), "photo.png", NULL);
  g_autoptr (GBytes) bytes = g_bytes_new_take (g_malloc0 (1000 * 500 * 4), 1000 * 500 * 4);
  g_autoptr (GdkTexture) photo = gdk_memory_texture_new (1000, 500, GDK_MEMORY_DEFAULT, bytes, 1000 * 4);
  FolksIndividual *with = mock_individual_new ("Aaron Photo", TRUE, "cell:+4915550121");
  g_autoptr (FolksIndividual) without = mock_individual_new ("Aaron Plain", TRUE, "cell:+4915550122");
  g_autoptr (GtkWidget) row = g_object_ref_sink (calls_contacts_row_new ());
  GtkWidget *window = gtk_window_new ();
  GdkPaintable *picture;
  int size;

  g_assert_true (gdk_texture_save_to_png (photo, path));
  mock_individual_set_avatar (MOCK_INDIVIDUAL (with), path);
  gtk_window_set_child (GTK_WINDOW (window), row);
  gtk_window_present (GTK_WINDOW (window));
  spin (100);

  /* the row is for somebody else before the photo is there */
  calls_contacts_row_set_item (CALLS_CONTACTS_ROW (row), with);
  g_assert_null (adw_avatar_get_custom_image (get_avatar (row)));
  calls_contacts_row_set_item (CALLS_CONTACTS_ROW (row), without);
  spin (500);
  g_assert_null (adw_avatar_get_custom_image (get_avatar (row)));

  calls_contacts_row_set_item (CALLS_CONTACTS_ROW (row), with);
  spin (500);
  picture = adw_avatar_get_custom_image (get_avatar (row));
  g_assert_nonnull (picture);
  size = adw_avatar_get_size (get_avatar (row)) * gtk_widget_get_scale_factor (row);
  g_assert_cmpint (gdk_paintable_get_intrinsic_height (picture), ==, size);
  g_assert_cmpint (gdk_paintable_get_intrinsic_width (picture), ==, 2 * size);

  /* the second time it is there at once */
  calls_contacts_row_set_item (CALLS_CONTACTS_ROW (row), without);
  g_assert_null (adw_avatar_get_custom_image (get_avatar (row)));
  calls_contacts_row_set_item (CALLS_CONTACTS_ROW (row), with);
  g_assert_true (adw_avatar_get_custom_image (get_avatar (row)) == picture);

  mock_individual_set_avatar (MOCK_INDIVIDUAL (with), NULL);
  g_assert_null (adw_avatar_get_custom_image (get_avatar (row)));

  calls_contacts_row_set_item (CALLS_CONTACTS_ROW (row), NULL);
  gtk_window_destroy (GTK_WINDOW (window));
  g_object_unref (with);
}


/* In a toast of @widget */
static void
undo (GtkWidget *widget)
{
  click (find_text (find (widget, g_type_from_name ("AdwToastWidget")), "Undo"));
}


static AdwDialog *
show_call (GtkWidget  *window,
           const char *number)
{
  g_autoptr (GPtrArray) records = g_ptr_array_new_with_free_func (g_object_unref);
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autoptr (CallsCallGroup) group = NULL;
  AdwDialog *dialog;

  g_ptr_array_add (records, new_record (1, TRUE, FALSE, now));
  g_object_set (g_ptr_array_index (records, 0), "target", number, NULL);
  group = calls_call_group_new (records);
  dialog = calls_call_details_new (group);
  adw_dialog_present (dialog, window);
  spin (300);

  return dialog;
}


/* From the details of a call, and back */
static void
test_block_call (void)
{
  GtkWidget *window = new_window (NULL, 360, 720);
  AdwDialog *dialog = show_call (window, "+4915550177");

  g_assert_null (find_text (GTK_WIDGET (dialog), "Unblock"));
  click (find_text (GTK_WIDGET (dialog), "Block"));
  g_assert_null (get_dialog (window));
  g_assert_true (calls_blocklist_contains ("+4915550177"));
  g_assert_false (calls_blocklist_contains ("+4915550178"));
  undo (window);
  g_assert_false (calls_blocklist_contains ("+4915550177"));

  calls_blocklist_add ("+4915550177");
  dialog = show_call (window, "+4915550177");
  click (find_text (GTK_WIDGET (dialog), "Unblock"));
  g_assert_false (calls_blocklist_contains ("+4915550177"));
  undo (window);
  g_assert_true (calls_blocklist_contains ("+4915550177"));
  calls_blocklist_remove ("+4915550177");

  /* not for the ones that help, and not without a number */
  dialog = show_call (window, "112");
  g_assert_nonnull (find_text (GTK_WIDGET (dialog), "Copy Number"));
  g_assert_null (find_text (GTK_WIDGET (dialog), "Block"));
  adw_dialog_force_close (dialog);
  dialog = show_call (window, NULL);
  g_assert_null (find_text (GTK_WIDGET (dialog), "Block"));

  close_window (window);
}


/* All numbers of a contact at once. To undo it leaves the ones that were blocked before */
static void
test_block_contact (void)
{
  GtkWidget *window = new_window (NULL, 360, 720);
  GtkWidget *box = show_contacts (window);
  GtkWidget *dialog;

  calls_blocklist_add ("+4915550101");
  activate_row (box, "Jonas Petersen");
  dialog = GTK_WIDGET (get_dialog (window));
  g_assert_nonnull (find_text (dialog, "Mobile · Blocked"));
  g_assert_null (find_text (dialog, "Work · Blocked"));
  g_assert_null (find_text (dialog, "Unblock"));
  click (find_button (dialog, "Block"));
  g_assert_true (calls_blocklist_contains ("+493023125060"));
  g_assert_true (calls_blocklist_contains ("+494023125061"));
  g_assert_nonnull (find_text (window, "2 numbers blocked"));
  undo (window);
  g_assert_false (calls_blocklist_contains ("+493023125060"));
  g_assert_false (calls_blocklist_contains ("+494023125061"));
  g_assert_true (calls_blocklist_contains ("+4915550101"));

  calls_blocklist_add ("+493023125060");
  calls_blocklist_add ("+494023125061");
  activate_row (box, "Jonas Petersen");
  dialog = GTK_WIDGET (get_dialog (window));
  g_assert_nonnull (find_text (dialog, "Work · Blocked"));
  click (find_button (dialog, "Unblock"));
  g_assert_false (calls_blocklist_contains ("+493023125060"));
  g_assert_false (calls_blocklist_contains ("+494023125061"));
  g_assert_false (calls_blocklist_contains ("+4915550101"));

  close_window (window);
}


static guint
count_buttons (GtkWidget  *widget,
               const char *label)
{
  guint n = GTK_IS_BUTTON (widget) && g_strcmp0 (gtk_button_get_label (GTK_BUTTON (widget)), label) == 0;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child))
    n += count_buttons (child, label);

  return n;
}


/* The list of the blocked numbers */
static void
test_preferences (void)
{
  CallsSettings *settings = calls_settings_get_default ();
  /* Xvfb takes 10 px of a window, and libadwaita's dialog needs 360 */
  GtkWidget *window = new_window (NULL, 370, 720);
  AdwDialog *dialog = calls_preferences_dialog_new ();
  GtkWidget *row;

  adw_dialog_present (dialog, window);
  spin (300);
  g_assert_nonnull (find_text (GTK_WIDGET (dialog), "No blocked numbers"));

  calls_blocklist_add ("+4915550102");
  calls_blocklist_add ("+4915550177");
  spin (300);
  g_assert_null (find_text (GTK_WIDGET (dialog), "No blocked numbers"));
  row = gtk_widget_get_ancestor (find_text (GTK_WIDGET (dialog), "+4915550102"), ADW_TYPE_ACTION_ROW);
  g_assert_nonnull (find_text (GTK_WIDGET (dialog), "+4915550177"));

  click (find_button (row, "Unblock"));
  g_assert_false (calls_blocklist_contains ("+4915550102"));
  g_assert_true (calls_blocklist_contains ("+4915550177"));
  g_assert_cmpuint (count_buttons (GTK_WIDGET (dialog), "Unblock"), ==, 1);
  undo (GTK_WIDGET (dialog));
  g_assert_true (calls_blocklist_contains ("+4915550102"));
  g_assert_cmpuint (count_buttons (GTK_WIDGET (dialog), "Unblock"), ==, 2);

  g_assert_false (calls_settings_get_block_withheld (settings));
  adw_switch_row_set_active (ADW_SWITCH_ROW (find (GTK_WIDGET (dialog), ADW_TYPE_SWITCH_ROW)), TRUE);
  g_assert_true (calls_settings_get_block_withheld (settings));
  adw_switch_row_set_active (ADW_SWITCH_ROW (find (GTK_WIDGET (dialog), ADW_TYPE_SWITCH_ROW)), FALSE);

  calls_blocklist_remove ("+4915550102");
  calls_blocklist_remove ("+4915550177");
  close_window (window);
}


static void
save_picture (GtkWidget  *window,
              const char *name)
{
  g_autofree char *path = g_strdup_printf ("%s/%s.png", g_getenv ("CALLS_TEST_SHOTS"), name);
  g_autoptr (GdkPaintable) paintable = gtk_widget_paintable_new (window);
  g_autoptr (GskRenderNode) node = NULL;
  g_autoptr (GdkTexture) texture = NULL;

  spin (300);
  for (int i = 0; !node && i < 20; i++) {
    g_autoptr (GtkSnapshot) snapshot = gtk_snapshot_new ();

    spin (50);
    gtk_snapshot_scale (snapshot, 2, 2);
    gdk_paintable_snapshot (paintable, snapshot, gtk_widget_get_width (window), gtk_widget_get_height (window));
    node = gtk_snapshot_free_to_node (g_steal_pointer (&snapshot));
  }
  g_assert_nonnull (node);
  texture = gsk_renderer_render_texture (gtk_native_get_renderer (GTK_NATIVE (window)), node, NULL);
  g_assert_true (gdk_texture_save_to_png (texture, path));
}


/* The menu is a sheet in a narrow window and a popover in a wide one, and its button says what it is */
static void
test_menu (void)
{
#ifdef HAVE_PRIEL
  const int widths[] = { 360, 900 };

  for (guint i = 0; i < G_N_ELEMENTS (widths); i++) {
    GtkWidget *window = new_window (NULL, widths[i], 720);
    GtkWidget *button = find (window, GTK_TYPE_MENU_BUTTON);

    g_assert_cmpstr (gtk_widget_get_tooltip_text (button), ==, "Main Menu");
    /* A popover takes the pointer for itself, and X refuses that as long as another test has it */
    if (gtk_menu_button_get_popover (GTK_MENU_BUTTON (button)))
      gtk_popover_set_autohide (gtk_menu_button_get_popover (GTK_MENU_BUTTON (button)), FALSE);
    gtk_menu_button_popup (GTK_MENU_BUTTON (button));
    spin (300);

    if (widths[i] == 360) {
      g_assert_true (PRIEL_IS_MENU_SHEET (get_dialog (window)));
      g_assert_cmpstr (adw_dialog_get_title (get_dialog (window)), ==, "Main Menu");
      g_assert_null (gtk_menu_button_get_popover (GTK_MENU_BUTTON (button)));
      g_assert_true (gtk_widget_is_sensitive (find_text (GTK_WIDGET (get_dialog (window)), "About Calls")));
      g_assert_true (adw_dialog_close (get_dialog (window)));
      spin (300);
      g_assert_false (gtk_menu_button_get_active (GTK_MENU_BUTTON (button)));
    } else {
      g_assert_null (get_dialog (window));
      g_assert_true (gtk_widget_get_mapped (GTK_WIDGET (gtk_menu_button_get_popover (GTK_MENU_BUTTON (button)))));
    }

    close_window (window);
  }
#else
  g_test_skip ("Built without Priel");
#endif
}


#ifdef HAVE_PRIEL
static guint
check_buttons (GtkWidget *widget)
{
  guint n_buttons = 0;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    graphene_rect_t bounds;

    if (!GTK_IS_BUTTON (child) || !gtk_widget_get_mapped (child)) {
      n_buttons += check_buttons (child);
      continue;
    }

    g_assert_true (gtk_widget_compute_bounds (child, child, &bounds));
    g_test_message ("%gx%g", bounds.size.width, bounds.size.height);
    g_assert_cmpfloat (bounds.size.width, >=, 44);
    g_assert_cmpfloat (bounds.size.height, >=, 44);
    n_buttons++;
  }

  return n_buttons;
}
#endif


/* In a phone's window the buttons of the header bars are large enough for a finger, also in the dialogs */
static void
test_large_buttons (void)
{
#ifdef HAVE_PRIEL
  GtkWidget *window = new_window (NULL, 360, 720);
  GtkWidget *header = find (window, ADW_TYPE_HEADER_BAR);
  GtkWidget *box, *button;
  graphene_rect_t bounds;

  spin (300);
  g_assert_cmpuint (check_buttons (header), >=, 2);
  /* As in the other apps */
  g_assert_cmpint (gtk_widget_get_height (header), <=, 47);

  box = show_contacts (window);
  activate_row (box, "Annika Brandt");
  g_assert_cmpuint (check_buttons (find (GTK_WIDGET (get_dialog (window)), ADW_TYPE_HEADER_BAR)), ==, 1);
  close_window (window);

  /* with a mouse they are as in any other window */
  window = new_window (NULL, 900, 720);
  button = find (find (window, GTK_TYPE_MENU_BUTTON), GTK_TYPE_BUTTON);
  g_assert_true (gtk_widget_compute_bounds (button, button, &bounds));
  g_assert_cmpfloat (bounds.size.height, ==, 34);
  close_window (window);
#else
  g_test_skip ("Built without Priel");
#endif
}


#ifdef HAVE_PRIEL
static void
assert_header (GtkWidget  *widget,
               const char *what,
               int         width,
               guint      *n_buttons)
{
  if (!gtk_widget_get_mapped (widget) || ADW_IS_VIEW_SWITCHER (widget))
    return;

  if (GTK_IS_BUTTON (widget)) {
    graphene_rect_t bounds;

    g_assert_true (gtk_widget_compute_bounds (widget, widget, &bounds));
    if ((int) bounds.size.height != (width == 360 ? 44 : 34)) {
      g_test_message ("%s at %d px: a button of %g px", what, width, bounds.size.height);
      g_test_fail ();
    }
    (*n_buttons)++;
    return;
  }

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child))
    assert_header (child, what, width, n_buttons);
}


static void
turn (GtkWidget  *window,
      AdwDialog  *dialog,
      const char *what)
{
  /* With the shadow */
  const int widths[] = { 370, 910, 370 };

  for (guint i = 0; i < G_N_ELEMENTS (widths); i++) {
    guint n_buttons = 0;

    gtk_window_set_default_size (GTK_WINDOW (window), widths[i], 720);
    /* The X server answers when it gets to it */
    for (guint j = 0; j < 100 && gtk_widget_get_width (window) != widths[i] - 10; j++)
      spin (50);
    g_assert_cmpint (gtk_widget_get_width (window), ==, widths[i] - 10);
    spin (100);
    assert_header (find (dialog ? GTK_WIDGET (dialog) : window, ADW_TYPE_HEADER_BAR), what,
                   gtk_widget_get_width (window), &n_buttons);
    g_assert_cmpuint (n_buttons, >, 0);
  }
}
#endif


/* A phone is turned on its side and back: the buttons are for a finger, for a mouse, and for a finger again */
static void
test_turned (void)
{
#ifdef HAVE_PRIEL
  GtkWidget *window = new_window (NULL, 360, 720);
  AdwDialog *dialog;

  turn (window, NULL, "Window");

  activate_row (show_contacts (window), "Annika Brandt");
  turn (window, get_dialog (window), "Contact");
  adw_dialog_force_close (get_dialog (window));
  spin (300);

  dialog = calls_preferences_dialog_new ();
  adw_dialog_present (dialog, window);
  spin (300);
  turn (window, dialog, "Preferences");
  adw_dialog_force_close (dialog);
  spin (300);

  /* The USSD dialog is in the template of the window */
  dialog = ADW_DIALOG (gtk_widget_get_template_child (window, CALLS_TYPE_MAIN_WINDOW, "ussd_dialog"));
  adw_dialog_present (dialog, window);
  spin (300);
  turn (window, dialog, "USSD");

  close_window (window);
#else
  g_test_skip ("Built without Priel");
#endif
}


/* The same contacts look the same in Contacts */
static void
test_looks (void)
{
  GtkWidget *window = new_window (NULL, 360, 720);
  GtkWidget *box = show_contacts (window);
  GtkWidget *row = find_row (box, "Annika Brandt");

  g_assert_cmpint (adw_avatar_get_size (ADW_AVATAR (find (row, ADW_TYPE_AVATAR))), ==, 48);
  g_assert_cmpint (gtk_widget_get_height (row), ==, 60);
  g_assert_true (gtk_widget_has_css_class (find_text (box, "Favorites"), "dim-label"));
  close_window (window);
}


static void
on_app_action (GSimpleAction *action,
               GVariant      *parameter,
               gpointer       data)
{
  const char *target;

  /* with a number, or with a number and the SIM card to use */
  if (g_variant_is_of_type (parameter, G_VARIANT_TYPE_STRING))
    target = g_variant_get_string (parameter, NULL);
  else
    g_variant_get (parameter, "(&s&s)", &target, NULL);

  g_ptr_array_add (left_app, g_strdup_printf ("%s %s", g_action_get_name (G_ACTION (action)), target));
}


#ifdef HAVE_PRIEL
/* One finger from @x1 to @x2 in @ms, and then still for @rest */
static void
touch (double x1,
       double x2,
       double y,
       guint  ms,
       guint  rest)
{
  g_autofree char *path = g_build_filename (g_get_user_data_dir (), "trace", NULL);
  g_autoptr (GString) trace = g_string_new (NULL);
  g_autoptr (GError) error = NULL;
  g_autoptr (GSubprocess) injector = NULL;
  char played[16];

  for (guint t = 0; t <= ms; t += 8)
    g_string_append_printf (trace, "%u %d %d\n", t, (int) (x1 + (x2 - x1) * t / MAX (ms, 1)), (int) y);
  /* the last line only lifts the finger */
  g_string_append_printf (trace, "%u %d %d\n", ms + 8 + rest, (int) x2, (int) y);
  g_file_set_contents (path, trace->str, -1, &error);
  g_assert_no_error (error);

  /* --hold: a touchscreen that is gone while its events still wait ends GDK */
  injector = g_subprocess_new (G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE, &error,
                               "python3", g_getenv ("CALLS_TEST_INJECT"), "--hold", path, NULL);
  g_assert_no_error (error);
  {
    GInputStream *out = g_subprocess_get_stdout_pipe (injector);
    GPollableInputStream *pollable = G_POLLABLE_INPUT_STREAM (out);

    while (!g_pollable_input_stream_is_readable (pollable))
      spin (10);
    g_assert_cmpint (g_input_stream_read (out, played, sizeof played, NULL, NULL), >, 0);
  }
  spin (400);
  g_output_stream_close (g_subprocess_get_stdin_pipe (injector), NULL, NULL);
  while (g_subprocess_get_identifier (injector))
    spin (10);
  spin (100);
}


static void
get_center (GtkWidget *widget,
            GtkWidget *window,
            double    *x,
            double    *y)
{
  graphene_rect_t bounds;

  g_assert_nonnull (widget);
  g_assert_true (gtk_widget_compute_bounds (widget, window, &bounds));
  g_assert_cmpfloat (bounds.size.width, >, 0);
  *x = bounds.origin.x + bounds.size.width / 2;
  *y = bounds.origin.y + bounds.size.height / 2;
}


static void
tap (GtkWidget *widget,
     GtkWidget *window)
{
  double x, y;

  get_center (widget, window, &x, &y);
  g_test_message ("tap at %g, %g", x, y);
  touch (x, x, y, 56, 0);
}


/* A phone's window, that begins where the monitor does */
static GtkWidget *
new_touch_window (GListStore *records)
{
  g_autoptr (GListStore) none = g_list_store_new (CALLS_TYPE_CALL_RECORD);
  GtkWidget *window = GTK_WIDGET (calls_main_window_new (app, G_LIST_MODEL (records ? records : none)));

  /* before it is shown: when it changes its size right after that, mutter 51.0 at times stops asking for
   * frames */
  gtk_window_fullscreen (GTK_WINDOW (window));
  gtk_window_present (GTK_WINDOW (window));
  spin (700);
  g_assert_cmpint (gtk_widget_get_width (window), ==, 360);
  g_assert_cmpint (gtk_widget_get_height (window), ==, 780);

  return window;
}


/* Short and far, quick and slow, and from the button that calls */
static const struct { int from, to; guint ms, rest; } swipes[] = {
  { 120, 150, 32, 0 }, { 120, 220, 48, 0 }, { 40, 340, 80, 0 }, { 40, 340, 400, 0 }, { 40, 300, 200, 300 },
  { 200, 170, 32, 0 }, { 325, 345, 32, 0 }, { 335, 315, 32, 0 }, { 325, 225, 48, 0 },
};


static void
test_touch_contacts (void)
{
  GtkWidget *window, *box, *row;
  double x, y;

  if (!g_getenv ("CALLS_TEST_INJECT")) {
    g_test_skip ("CALLS_TEST_INJECT is not set");
    return;
  }

  window = new_touch_window (NULL);
  box = show_contacts (window);
  row = wait_for_row (box, "Annika Brandt");
  get_center (row, window, &x, &y);

  for (guint i = 0; i < G_N_ELEMENTS (swipes); i++) {
    touch (swipes[i].from, swipes[i].to, y, swipes[i].ms, swipes[i].rest);
    g_test_message ("%d to %d in %u ms: %u calls", swipes[i].from, swipes[i].to, swipes[i].ms, left_app->len);
    g_assert_cmpuint (left_app->len, ==, 0);
    g_assert_null (get_dialog (window));
  }

  /* and all of that did arrive: a tap at the same height calls */
  tap (find_text (row, "Call"), window);
  assert_dialled ("dial +4915550102");

  /* a letter is two taps away */
  tap (find_text (box, "Favorites"), window);
  g_assert_true (PRIEL_IS_SECTION_SHEET (get_dialog (window)));
  tap (find_text (GTK_WIDGET (get_dialog (window)), "L"), window);
  spin (500);
  g_assert_null (get_dialog (window));
  g_assert_nonnull (find_row (box, "Lena Fischer"));
  g_assert_cmpuint (left_app->len, ==, 0);

  /* 20 px above the middle of the button, where nothing is painted */
  get_center (find (window, GTK_TYPE_MENU_BUTTON), window, &x, &y);
  touch (x, x, y - 20, 56, 0);
  spin (300);
  g_assert_true (PRIEL_IS_MENU_SHEET (get_dialog (window)));

  close_window (window);
}


static void
test_touch_history (void)
{
  static const GActionEntry dial = { "dial-tel", on_app_action, "(ss)" };

  if (!g_getenv ("CALLS_TEST_INJECT")) {
    g_test_skip ("CALLS_TEST_INJECT is not set");
    return;
  }

  /* the button in the history is for the manager's action, which needs a modem */
  calls_manager_get_default ();
  g_action_map_add_action_entries (G_ACTION_MAP (app), &dial, 1, NULL);

  for (guint i = 0; i <= G_N_ELEMENTS (swipes); i++) {
    g_autoptr (GListStore) records = g_list_store_new (CALLS_TYPE_CALL_RECORD);
    g_autoptr (GDateTime) now = g_date_time_new_now_local ();
    g_autoptr (CallsCallRecord) record = new_record (1, TRUE, TRUE, now);
    GtkWidget *window, *bin;
    double x, y;

    g_list_store_append (records, record);
    window = new_touch_window (records);
    adw_view_stack_set_visible_child_name (get_pages (window), "recent");
    spin (300);
    bin = find (window, PRIEL_TYPE_CONTEXT_BIN);
    get_center (bin, window, &x, &y);
    g_assert_true (gtk_widget_is_sensitive (find_text (bin, "Call")));

    if (i < G_N_ELEMENTS (swipes)) {
      touch (swipes[i].from, swipes[i].to, y, swipes[i].ms, swipes[i].rest);
      g_test_message ("%d to %d in %u ms: %u calls", swipes[i].from, swipes[i].to, swipes[i].ms, left_app->len);
      g_assert_cmpuint (left_app->len, ==, 0);
      g_assert_null (get_dialog (window));
    } else {
      /* a long press opens the menu at the finger, and not as a sheet */
      touch (120, 120, y, 0, 900);
      g_assert_null (get_dialog (window));
      /* made at this moment, with all that belongs to it */
      g_assert_nonnull (find_text (find (bin, GTK_TYPE_POPOVER), "Copy number"));
      g_assert_nonnull (find_text (find (bin, GTK_TYPE_POPOVER), "Delete Call"));
      priel_context_bin_popdown (PRIEL_CONTEXT_BIN (bin));
      spin (300);
      g_assert_cmpuint (left_app->len, ==, 0);

      tap (find_text (bin, "Call"), window);
      assert_dialled ("dial-tel +4915550177");
    }

    close_window (window);
  }
}
#endif


static void
test_pictures (void)
{
  static const struct { const char *name; int width, height; double text; gboolean dark; } looks[] = {
    { "phone", 370, 780, 1.0, FALSE }, { "phone-dark", 370, 780, 1.0, TRUE }, { "phone-large", 370, 780, 1.5, FALSE },
    { "landscape", 780, 360, 1.0, FALSE }, { "landscape-large", 780, 360, 1.5, FALSE }, { "wide", 1000, 700, 1.0, FALSE },
  };

  if (!g_getenv ("CALLS_TEST_SHOTS")) {
    g_test_skip ("CALLS_TEST_SHOTS is not set");
    return;
  }

  for (guint i = 0; i < G_N_ELEMENTS (looks); i++) {
    GtkWidget *window, *box;
#define NAME(what) g_strdup_printf ("%s-%s", looks[i].name, what)
    g_autofree char *list = NAME ("list"), *found = NAME ("search"), *contact = NAME ("contact"),
                    *letters = NAME ("letters"), *scrolled = NAME ("scrolled"), *call = NAME ("call"),
                    *blocked = NAME ("blocked"), *preferences = NAME ("preferences"), *recent = NAME ("recent");
    g_autoptr (GListStore) history = g_list_store_new (CALLS_TYPE_CALL_RECORD);
    g_autoptr (GDateTime) today = g_date_time_new_now_local ();
    g_autoptr (GPtrArray) records = g_ptr_array_new_with_free_func (g_object_unref);
    g_autoptr (GDateTime) now = g_date_time_new_now_local ();
    g_autoptr (CallsCallGroup) group = NULL;

    adw_style_manager_set_color_scheme (adw_style_manager_get_default (),
                                        looks[i].dark ? ADW_COLOR_SCHEME_FORCE_DARK : ADW_COLOR_SCHEME_FORCE_LIGHT);
    g_object_set (gtk_settings_get_default (), "gtk-xft-dpi", (int) (96 * 1024 * looks[i].text), NULL);
    window = new_window (NULL, looks[i].width, looks[i].height);
    box = show_contacts (window);
    save_picture (window, list);
    activate_row (box, "Jonas Petersen");
    save_picture (window, contact);
    adw_dialog_force_close (get_dialog (window));
#ifdef HAVE_PRIEL
    click (find_text (box, _("Favorites")));
    save_picture (window, letters);
    click (find_text (GTK_WIDGET (get_dialog (window)), "H"));
    spin (300);
    save_picture (window, scrolled);
#endif
    search (box, "0155 501");
    save_picture (window, found);
    search (box, "");
    g_ptr_array_add (records, new_record (1, TRUE, FALSE, now));
    group = calls_call_group_new (records);
    adw_dialog_present (calls_call_details_new (group), window);
    save_picture (window, call);
    click (find_text (GTK_WIDGET (get_dialog (window)), _("Block")));
    save_picture (window, blocked);
    calls_blocklist_add ("+4915550106");
    adw_dialog_present (calls_preferences_dialog_new (), window);
    save_picture (window, preferences);
    close_window (window);

    for (guint j = 0; j < 4; j++) {
      static const char * const numbers[] = { "+4915550102", "+4915550106", "+4915550177", "+4915550108" };
      g_autoptr (GDateTime) end = g_date_time_add_minutes (today, -(int) j);
      g_autoptr (CallsCallRecord) record = new_record (j + 1, j != 3, j == 0, end);

      g_object_set (record, "target", numbers[j], "blocked", j == 1, NULL);
      g_list_store_append (history, record);
    }
    window = new_window (history, looks[i].width, looks[i].height);
    adw_view_stack_set_visible_child_name (get_pages (window), "recent");
    save_picture (window, recent);
    close_window (window);
    calls_blocklist_remove ("+4915550106");
    calls_blocklist_remove ("+4915550177");
  }
}


int
main (int   argc,
      char *argv[])
{
  static const GActionEntry entries[] = {
    { "dial", on_app_action, "s" },
    { "copy-number", on_app_action, "s" },
  };
  g_autoptr (GError) error = NULL;
  g_autofree char *data_dir = g_dir_make_tmp ("calls-contacts-XXXXXX", &error);
  g_autofree char *desktop_file = g_build_filename (data_dir, "applications", "sms.desktop", NULL);
  g_autofree char *mime_file = g_build_filename (data_dir, "applications", "mimeapps.list", NULL);
  g_autofree char *applications = g_path_get_dirname (desktop_file);

  /* an app for messages, so that there are buttons for it */
  g_assert_no_error (error);
  g_mkdir_with_parents (applications, 0700);
  g_file_set_contents (desktop_file,
                       "[Desktop Entry]\nType=Application\nName=SMS\nExec=true %u\nMimeType=x-scheme-handler/sms;\n",
                       -1, &error);
  g_assert_no_error (error);
  g_file_set_contents (mime_file, "[Default Applications]\nx-scheme-handler/sms=sms.desktop\n", -1, &error);
  g_assert_no_error (error);
  g_setenv ("XDG_DATA_HOME", data_dir, TRUE);
  g_setenv ("XDG_CONFIG_HOME", data_dir, TRUE);

  g_test_init (&argc, &argv, NULL);
  ignore_frame_warnings ();
  textdomain (GETTEXT_PACKAGE);
  bindtextdomain (GETTEXT_PACKAGE, g_getenv ("CALLS_TEST_LOCALEDIR") ? g_getenv ("CALLS_TEST_LOCALEDIR") : LOCALEDIR);
  gtk_init ();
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

  for (guint i = 0; i < G_N_ELEMENTS (contacts); i++)
    mock_individuals_add (mock_individual_new (contacts[i].name, contacts[i].favourite, contacts[i].numbers));
  without_number = MOCK_INDIVIDUAL (mock_individual_new ("Aaron Test", FALSE, NULL));
  mock_individuals_add (FOLKS_INDIVIDUAL (without_number));

  g_test_add_func ("/Calls/Contacts/warnings", test_warnings);
  g_test_add_func ("/Calls/Contacts/letters", test_letters);
  g_test_add_func ("/Calls/Contacts/numbers", test_numbers);
  g_test_add_func ("/Calls/Contacts/matches", test_matches);
  g_test_add_func ("/Calls/Contacts/list", test_list);
  g_test_add_func ("/Calls/Contacts/changes", test_changes);
  g_test_add_func ("/Calls/Contacts/top", test_top);
  g_test_add_func ("/Calls/Contacts/search", test_search);
  g_test_add_func ("/Calls/Contacts/call", test_call);
  g_test_add_func ("/Calls/Contacts/jump", test_jump);
  g_test_add_func ("/Calls/Contacts/missed", test_missed);
  g_test_add_func ("/Calls/Contacts/call_details", test_call_details);
  g_test_add_func ("/Calls/Contacts/photo", test_photo);
  g_test_add_func ("/Calls/Contacts/block_call", test_block_call);
  g_test_add_func ("/Calls/Contacts/block_contact", test_block_contact);
  g_test_add_func ("/Calls/Contacts/preferences", test_preferences);
  g_test_add_func ("/Calls/Contacts/menu", test_menu);
  g_test_add_func ("/Calls/Contacts/large-buttons", test_large_buttons);
  g_test_add_func ("/Calls/Contacts/turned", test_turned);
  g_test_add_func ("/Calls/Contacts/looks", test_looks);
#ifdef HAVE_PRIEL
  g_test_add_func ("/Calls/Contacts/touch/contacts", test_touch_contacts);
  g_test_add_func ("/Calls/Contacts/touch/history", test_touch_history);
#endif
  g_test_add_func ("/Calls/Contacts/pictures", test_pictures);

  return g_test_run ();
}
