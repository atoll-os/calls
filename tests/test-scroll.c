/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* What a row of the history costs that scrolls by, and whose picture it shows. Counts calls and not time, so
 * that a busy computer makes no difference. All names and numbers are invented. */

#define _GNU_SOURCE

#include "calls-config.h"

#include "calls-avatar.h"
#include "calls-call-record.h"
#include "calls-contacts-provider.h"
#include "calls-history-box.h"
#include "calls-history-row.h"
#include "calls-manager.h"
#include "calls-settings.h"
#include "calls-ui-call-data.h"
#include "calls-vala.h"
#include "frame-warnings.h"
#include "mock-call.h"
#include "mock-individual.h"

#include <call-ui.h>
#include <dlfcn.h>
#include <libebook-contacts/libebook-contacts.h>

#ifdef HAVE_PRIEL
#include <priel.h>
#endif

#define N_CONTACTS 150
#define N_RECORDS 600

static GtkApplication *app;
static char *data_dir;


/* These functions of the program come before the ones of the libraries, also for the libraries themselves:
 * see export_dynamic in meson.build */

static guint n_menus;      /* with all their items */
static guint n_apps;
static guint n_parsed;

EPhoneNumber *e_phone_number_from_string (const char *number, const char *region, GError **error);


static void
count_menu (GMenuModel *model)
{
  /* all but the one item that stands for a menu until it opens */
  if (model && (g_menu_model_get_n_items (model) > 1 ||
                (g_menu_model_get_n_items (model) == 1 &&
                 g_menu_model_get_item_link (model, 0, G_MENU_LINK_SECTION))))
    n_menus++;
}


GtkWidget *
gtk_popover_menu_new_from_model (GMenuModel *model)
{
  GtkWidget *(*real) (GMenuModel *) = dlsym (RTLD_NEXT, "gtk_popover_menu_new_from_model");

  count_menu (model);
  return real (model);
}


void
gtk_popover_menu_set_menu_model (GtkPopoverMenu *popover,
                                 GMenuModel     *model)
{
  void (*real) (GtkPopoverMenu *, GMenuModel *) = dlsym (RTLD_NEXT, "gtk_popover_menu_set_menu_model");

  count_menu (model);
  real (popover, model);
}


GAppInfo *
g_app_info_get_default_for_uri_scheme (const char *scheme)
{
  GAppInfo *(*real) (const char *) = dlsym (RTLD_NEXT, "g_app_info_get_default_for_uri_scheme");

  n_apps++;
  return real (scheme);
}


EPhoneNumber *
e_phone_number_from_string (const char  *number,
                            const char  *region,
                            GError     **error)
{
  EPhoneNumber *(*real) (const char *, const char *, GError **) = dlsym (RTLD_NEXT, "e_phone_number_from_string");

  n_parsed++;
  return real (number, region, error);
}


static gboolean
on_timeout (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}


/* Until @condition. A busy computer gets its time, and a test that fails ends all the same */
#define wait_for(condition) G_STMT_START { \
          gboolean _late = FALSE; \
          guint _id = g_timeout_add_seconds (20, on_timeout, &_late); \
          while (!(condition) && !_late) \
            g_main_context_iteration (NULL, TRUE); \
          if (!_late) \
            g_source_remove (_id); \
          g_assert_true (condition); \
} G_STMT_END


static gboolean
on_tick (GtkWidget     *widget,
         GdkFrameClock *clock,
         gpointer       data)
{
  guint *n_frames = data;

  gtk_widget_queue_draw (widget);

  return --*n_frames > 0 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}


static void
wait_frames (GtkWidget *window,
             guint      n_frames)
{
  gtk_widget_add_tick_callback (window, on_tick, &n_frames, NULL);
  wait_for (n_frames == 0);
}


static void
wait_ms (guint ms)
{
  gboolean done = FALSE;

  g_timeout_add (ms, on_timeout, &done);
  wait_for (done);
}


static GtkWidget *
find (GtkWidget *widget,
      GType      type)
{
  if (g_type_is_a (G_OBJECT_TYPE (widget), type))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find (child, type);

    if (found)
      return found;
  }

  return NULL;
}


static char *
get_picture_path (guint contact)
{
  g_autofree char *name = g_strdup_printf ("%u.png", contact);

  return g_build_filename (data_dir, name, NULL);
}


/* All in one colour, which says whose it is */
static void
write_picture (const char *path,
               guint       contact,
               int         width,
               int         height)
{
  gsize size = (gsize) width * height * 4;
  guchar *pixels = g_malloc (size);
  g_autoptr (GBytes) bytes = NULL;
  g_autoptr (GdkTexture) texture = NULL;

  for (gsize i = 0; i < size; i += 4) {
    pixels[i] = contact;
    pixels[i + 1] = 255 - contact;
    pixels[i + 2] = 100;
    pixels[i + 3] = 255;
  }
  bytes = g_bytes_new_take (pixels, size);
  texture = gdk_memory_texture_new (width, height, GDK_MEMORY_R8G8B8A8, bytes, width * 4);
  g_assert_true (gdk_texture_save_to_png (texture, path));
}


/* Whose picture is there: -1 for none */
static int
get_shown (AdwAvatar *avatar)
{
  GdkPaintable *picture = adw_avatar_get_custom_image (avatar);
  g_autoptr (GdkTextureDownloader) downloader = NULL;
  g_autoptr (GBytes) bytes = NULL;
  const guchar *pixels;
  gsize stride;

  if (!picture)
    return -1;

  downloader = gdk_texture_downloader_new (GDK_TEXTURE (picture));
  gdk_texture_downloader_set_format (downloader, GDK_MEMORY_R8G8B8A8);
  bytes = gdk_texture_downloader_download_bytes (downloader, &stride);
  pixels = g_bytes_get_data (bytes, NULL);
  g_assert_cmpuint (pixels[0] + pixels[1], ==, 255);

  return pixels[0];
}


static gboolean
has_picture (guint contact)
{
  return contact < N_CONTACTS && contact % 3 == 0;
}


/* Every row has its own name, and either no picture or the one that belongs to the name. Counts the rows
 * on the screen that still wait for theirs */
static guint
check_rows (GtkWidget *widget)
{
  guint n_waiting = 0;

  if (CALLS_IS_HISTORY_ROW (widget)) {
    AdwAvatar *avatar = ADW_AVATAR (find (widget, ADW_TYPE_AVATAR));
    const char *name = adw_avatar_get_text (avatar);
    int shown = get_shown (avatar);
    guint contact;

    if (!gtk_widget_get_mapped (widget))
      return 0;

    if (sscanf (name ?: "", "Person %u", &contact) != 1) {
      g_assert_cmpint (shown, ==, -1);
      return 0;
    }
    if (!has_picture (contact))
      g_assert_cmpint (shown, ==, -1);
    else if (shown != -1)
      g_assert_cmpint (shown, ==, (int) contact);

    return has_picture (contact) && shown == -1;
  }

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child))
    n_waiting += check_rows (child);

  return n_waiting;
}


/* Two of three calls are from contacts */
static GListStore *
new_store (void)
{
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  GListStore *store = g_list_store_new (CALLS_TYPE_CALL_RECORD);

  for (guint i = 0; i < N_RECORDS; i++) {
    g_autoptr (GDateTime) start = g_date_time_add_minutes (now, -100 * (int) i);
    g_autofree char *target = g_strdup_printf ("+49155500%04u", i % (N_CONTACTS * 3 / 2));
    g_autoptr (CallsCallRecord) record = g_object_new (CALLS_TYPE_CALL_RECORD,
                                                       "id", i + 1,
                                                       "target", target,
                                                       "inbound", TRUE,
                                                       "protocol", "tel",
                                                       "start", start,
                                                       "answered", start,
                                                       "end", start,
                                                       NULL);

    g_list_store_append (store, record);
  }

  return store;
}


static guint
get_n_items (GtkWidget *box)
{
  return g_list_model_get_n_items (G_LIST_MODEL (gtk_list_view_get_model (GTK_LIST_VIEW (find (box, GTK_TYPE_LIST_VIEW)))));
}


static GtkAdjustment *
get_adjustment (GtkWidget *box)
{
  /* and not the one of the page for an empty history */
  return gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (find (box, GTK_TYPE_LIST_VIEW)));
}


static GtkWidget *
new_window (GtkWidget *box)
{
  GtkWidget *window = adw_application_window_new (app);

  adw_application_window_set_content (ADW_APPLICATION_WINDOW (window), box);
  gtk_window_set_default_size (GTK_WINDOW (window), 360, 700);
  gtk_window_present (GTK_WINDOW (window));
  wait_for (gtk_adjustment_get_upper (get_adjustment (box)) > 700);
  wait_frames (window, 3);

  return window;
}


/* A finger goes through all of it and back. New rows cost what they need once, and a few are made at a time */
static void
test_cost (void)
{
  g_autoptr (GListStore) store = new_store ();
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *window = new_window (box);
  GtkAdjustment *adjustment = get_adjustment (box);
  guint n_items = get_n_items (box), n_read;

  /* whoever asks first has to find out */
  n_menus = n_apps = 0;
  wait_for (check_rows (box) == 0);
  n_parsed = 0;

  while (gtk_adjustment_get_value (adjustment) + gtk_adjustment_get_page_size (adjustment) <
         gtk_adjustment_get_upper (adjustment)) {
    guint n = get_n_items (box);

    g_assert_cmpuint (n - n_items, <=, 20);
    n_items = n;
    gtk_adjustment_set_value (adjustment, gtk_adjustment_get_value (adjustment) + 300);
    wait_frames (window, 1);
  }
  g_assert_cmpuint (n_items, ==, N_RECORDS);
  wait_for (check_rows (box) == 0);

  g_assert_cmpuint (n_menus, ==, 0);
  /* not once per row, but the system may say meanwhile that its apps have changed */
  g_assert_cmpuint (n_apps, <=, 2);
  /* every number once, although all come up more than twice */
  g_assert_cmpuint (n_parsed, >, 0);
  g_assert_cmpuint (n_parsed, <=, N_CONTACTS * 3 / 2);
  n_read = calls_avatar_get_n_read ();
  g_assert_cmpuint (n_read, >, 0);
  g_assert_cmpuint (n_read, <=, N_CONTACTS / 3);

  n_parsed = 0;
  /* not to the very top, where the list becomes short again */
  while (gtk_adjustment_get_value (adjustment) > 600) {
    gtk_adjustment_set_value (adjustment, gtk_adjustment_get_value (adjustment) - 300);
    wait_frames (window, 1);
  }
  wait_for (check_rows (box) == 0);
  g_assert_cmpuint (n_menus, ==, 0);
  g_assert_cmpuint (n_apps, <=, 2);
  g_assert_cmpuint (n_parsed, ==, 0);
  g_assert_cmpuint (calls_avatar_get_n_read (), ==, n_read);

  gtk_window_destroy (GTK_WINDOW (window));
}


/* A row that is for somebody else a moment later never shows the picture of the one before */
static void
test_whose_picture (void)
{
  g_autoptr (GListStore) store = new_store ();
  g_autoptr (GRand) random = g_rand_new_with_seed (1);
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *window = new_window (box);
  GtkAdjustment *adjustment = get_adjustment (box);

  /* nothing is kept, so that every picture comes late */
  calls_avatar_set_cache_size (0);
  while (get_n_items (box) < N_RECORDS) {
    gtk_adjustment_set_value (adjustment, gtk_adjustment_get_upper (adjustment));
    wait_frames (window, 1);
  }

  for (guint i = 0; i < 150; i++) {
    double page_size = gtk_adjustment_get_page_size (adjustment);

    gtk_adjustment_set_value (adjustment,
                              g_rand_double_range (random, page_size,
                                                   gtk_adjustment_get_upper (adjustment) - page_size));
    wait_frames (window, 1);
    check_rows (box);
  }
  wait_for (check_rows (box) == 0);

  calls_avatar_set_cache_size (CALLS_AVATAR_CACHE_SIZE);
  gtk_window_destroy (GTK_WINDOW (window));
}


/* It is made when it opens, with all its items */
static void
test_menu (void)
{
  g_autoptr (GListStore) store = new_store ();
  GtkWidget *box = GTK_WIDGET (calls_history_box_new (G_LIST_MODEL (store)));
  GtkWidget *window = new_window (box);
  GtkWidget *row = find (box, CALLS_TYPE_HISTORY_ROW);
  GtkWidget *popover;

  n_menus = 0;
#ifdef HAVE_PRIEL
  priel_context_bin_popup (PRIEL_CONTEXT_BIN (find (row, PRIEL_TYPE_CONTEXT_BIN)));
#else
  g_assert_true (gtk_widget_activate_action (row, "menu.popup", NULL));
#endif
  popover = find (row, GTK_TYPE_POPOVER_MENU);
  g_assert_nonnull (popover);
  g_assert_true (gtk_widget_get_visible (popover));
  g_assert_cmpuint (n_menus, ==, 1);

  gtk_popover_popdown (GTK_POPOVER (popover));
  wait_frames (window, 3);
  gtk_window_destroy (GTK_WINDOW (window));
}


static GLoadableIcon *
new_icon (const char *path)
{
  g_autoptr (GFile) file = g_file_new_for_path (path);

  return G_LOADABLE_ICON (g_file_icon_new (file));
}


/* The cache in itself: sharp but not larger than needed, up to a limit, and not older than the file */
static void
test_avatar (void)
{
  g_autofree char *path = g_build_filename (data_dir, "avatar.png", NULL);
  GtkWidget *window = gtk_window_new ();
  GtkWidget *grid = gtk_grid_new ();
  AdwAvatar *avatars[20];
  g_autoptr (GLoadableIcon) icon = NULL;
  int size;
  guint n_read;

  for (guint i = 0; i < G_N_ELEMENTS (avatars); i++) {
    avatars[i] = ADW_AVATAR (adw_avatar_new (48, "Somebody", TRUE));
    gtk_grid_attach (GTK_GRID (grid), GTK_WIDGET (avatars[i]), i % 4, i / 4, 1, 1);
  }
  gtk_window_set_child (GTK_WINDOW (window), grid);
  gtk_window_present (GTK_WINDOW (window));
  wait_frames (window, 3);

  /* The scale is the one of the test's environment */
  size = 48 * gtk_widget_get_scale_factor (window);
  if (g_getenv ("GDK_SCALE"))
    g_assert_cmpint (gtk_widget_get_scale_factor (window), ==, atoi (g_getenv ("GDK_SCALE")));
  write_picture (path, 1, 1000, 500);
  icon = new_icon (path);
  calls_avatar_set_icon (avatars[0], icon);
  g_assert_cmpint (get_shown (avatars[0]), ==, -1);
  wait_for (get_shown (avatars[0]) == 1);
  g_assert_cmpint (gdk_paintable_get_intrinsic_height (adw_avatar_get_custom_image (avatars[0])), ==, size);
  g_assert_cmpint (gdk_paintable_get_intrinsic_width (adw_avatar_get_custom_image (avatars[0])), ==, 2 * size);

  /* another one gets it at once */
  n_read = calls_avatar_get_n_read ();
  calls_avatar_set_icon (avatars[1], icon);
  g_assert_cmpint (get_shown (avatars[1]), ==, 1);
  g_assert_cmpuint (calls_avatar_get_n_read (), ==, n_read);

  /* the address book has written another picture to the same file */
  write_picture (path, 2, 600, 600);
  calls_avatar_set_icon (avatars[1], icon);
  g_assert_cmpint (get_shown (avatars[1]), ==, -1);
  wait_for (get_shown (avatars[1]) == 2);

  /* what arrives late is for nobody */
  write_picture (path, 3, 600, 600);
  calls_avatar_set_icon (avatars[1], icon);
  calls_avatar_set_icon (avatars[1], NULL);
  calls_avatar_set_icon (avatars[2], icon);
  wait_for (get_shown (avatars[2]) == 3);
  wait_ms (100);
  g_assert_cmpint (get_shown (avatars[1]), ==, -1);

  /* no more than the limit, and those that were looked at last */
  calls_avatar_set_cache_size (5 * size * size * 4);
  for (guint i = 0; i < 10; i++) {
    g_autofree char *other = get_picture_path (3 * i);
    g_autoptr (GLoadableIcon) other_icon = new_icon (other);

    calls_avatar_set_icon (avatars[i], other_icon);
    wait_for (get_shown (avatars[i]) == (int) (3 * i));
    g_assert_cmpuint (calls_avatar_get_cached (), <=, 5 * size * size * 4);
  }
  g_assert_cmpuint (calls_avatar_get_cached (), ==, 5 * size * size * 4);
  n_read = calls_avatar_get_n_read ();
  for (guint i = 5; i < 10; i++) {
    g_autofree char *other = get_picture_path (3 * i);
    g_autoptr (GLoadableIcon) other_icon = new_icon (other);

    calls_avatar_set_icon (avatars[i + 5], other_icon);
    g_assert_cmpint (get_shown (avatars[i + 5]), ==, (int) (3 * i));
  }
  g_assert_cmpuint (calls_avatar_get_n_read (), ==, n_read);

  /* those that scrolled by before their turn are not read at all */
  calls_avatar_set_cache_size (0);
  n_read = calls_avatar_get_n_read ();
  for (guint i = 0; i < 40; i++) {
    g_autofree char *other = get_picture_path (3 * i);
    g_autoptr (GLoadableIcon) other_icon = new_icon (other);

    calls_avatar_set_icon (avatars[0], other_icon);
  }
  wait_for (get_shown (avatars[0]) == 3 * 39);
  g_assert_cmpuint (calls_avatar_get_n_read () - n_read, <=, 4);

  calls_avatar_set_cache_size (CALLS_AVATAR_CACHE_SIZE);
  gtk_window_destroy (GTK_WINDOW (window));
}


/* It has only one, which has to be there as soon as it rings, and is shown large */
static void
test_call_screen (void)
{
  g_autofree char *path = g_build_filename (data_dir, "large.png", NULL);
  g_autoptr (FolksIndividual) caller = mock_individual_new ("Large Picture", FALSE, NULL);
  g_autoptr (CallsMockCall) call = calls_mock_call_new ();
  g_autoptr (CallsUiCallData) data = NULL;
  g_autoptr (CallsBestMatch) best_match = NULL;
  GdkPaintable *picture;

  write_picture (path, 7, 1000, 800);
  mock_individual_set_avatar (MOCK_INDIVIDUAL (caller), path);
  data = calls_ui_call_data_new (CALLS_CALL (call), "test");
  g_assert_null (cui_call_get_avatar_icon (CUI_CALL (data)));

  best_match = calls_contacts_provider_lookup_id (calls_manager_get_contacts_provider (calls_manager_get_default ()),
                                                  calls_call_get_id (CALLS_CALL (call)));
  calls_best_match_set_individual (best_match, caller);
  picture = cui_call_get_avatar_icon (CUI_CALL (data));
  g_assert_nonnull (picture);
  g_assert_cmpint (gdk_paintable_get_intrinsic_width (picture), ==, 1000);
  g_assert_cmpint (gdk_paintable_get_intrinsic_height (picture), ==, 800);
  /* and it is not read again whenever somebody asks */
  g_assert_true (cui_call_get_avatar_icon (CUI_CALL (data)) == picture);

  calls_best_match_set_individual (best_match, NULL);
  g_assert_null (cui_call_get_avatar_icon (CUI_CALL (data)));
}


static const char *
look_up (CallsNumberIndex *numbers,
         const char       *number)
{
  FolksIndividual *individual = calls_number_index_look_up (numbers, number);

  return individual ? folks_individual_get_display_name (individual) : NULL;
}


/* Whose number it is */
static void
test_numbers (void)
{
  g_autoptr (CallsNumberIndex) numbers = calls_number_index_new ("DE");
  g_autoptr (CallsNumberIndex) abroad = calls_number_index_new ("US");
  g_autoptr (FolksIndividual) home = mock_individual_new ("Home", FALSE, "home:030 23125 064,cell:+4915550100");
  g_autoptr (FolksIndividual) bert = mock_individual_new ("Bert", FALSE, "work:+493023125065");
  g_autoptr (FolksIndividual) anna = mock_individual_new ("Anna", FALSE, "work:+49 30 23125065");
  g_autoptr (FolksIndividual) text = mock_individual_new ("Text", FALSE, "other:mailbox");

  calls_number_index_add (numbers, home);
  calls_number_index_add (numbers, bert);
  calls_number_index_add (numbers, text);

  g_assert_cmpstr (look_up (numbers, "+493023125064"), ==, "Home");
  g_assert_cmpstr (look_up (numbers, "03023125064"), ==, "Home");
  g_assert_cmpstr (look_up (numbers, "0155 50100"), ==, "Home");
  g_assert_cmpstr (look_up (numbers, "mailbox"), ==, "Text");
  g_assert_cmpstr (look_up (numbers, "Mailbox"), ==, NULL);
  /* a part of a number is another number, and so is the same one in another country, if the contact says in which
   * one it is */
  g_assert_cmpstr (look_up (numbers, "23125064"), ==, NULL);
  g_assert_cmpstr (look_up (numbers, "+433023125065"), ==, NULL);
  g_assert_cmpstr (look_up (numbers, "+4930231250641"), ==, NULL);

  /* of two that fit as well the first one by name, whoever came first */
  g_assert_cmpstr (look_up (numbers, "+493023125065"), ==, "Bert");
  calls_number_index_add (numbers, anna);
  g_assert_cmpstr (look_up (numbers, "+493023125065"), ==, "Anna");
  calls_number_index_remove (numbers, anna);
  g_assert_cmpstr (look_up (numbers, "+493023125065"), ==, "Bert");

  /* a number changes: the old one belongs to nobody */
  mock_individual_set_numbers (MOCK_INDIVIDUAL (home), "home:+493023125069");
  calls_number_index_add (numbers, home);
  g_assert_cmpstr (look_up (numbers, "+493023125064"), ==, NULL);
  g_assert_cmpstr (look_up (numbers, "+4915550100"), ==, NULL);
  g_assert_cmpstr (look_up (numbers, "030 23125069"), ==, "Home");

  /* what a number without a country code means */
  mock_individual_set_numbers (MOCK_INDIVIDUAL (home), "home:030 23125 064");
  calls_number_index_add (abroad, home);
  g_assert_cmpstr (look_up (abroad, "+493023125064"), ==, NULL);
}


/* The history hears of contacts that come, change and go, and of another country */
static void
test_names_follow (void)
{
  CallsContactsProvider *provider = calls_manager_get_contacts_provider (calls_manager_get_default ());
  g_autoptr (CallsBestMatch) best_match = calls_contacts_provider_lookup_id (provider, "+491555000007");
  g_autoptr (CallsBestMatch) other = calls_contacts_provider_lookup_id (provider, "+4915550777");
  g_autoptr (CallsBestMatch) national = calls_contacts_provider_lookup_id (provider, "01555 000008");
  g_autoptr (CallsBestMatch) address = calls_contacts_provider_lookup_id (provider, "sip:0007@example.org");
  g_autofree char *before = calls_settings_get_country_code (calls_settings_get_default ());
  GeeMap *individuals = folks_individual_aggregator_get_individuals (NULL);
  g_autoptr (GeeCollection) values = gee_map_get_values (individuals);
  g_autoptr (GeeIterator) iterator = gee_iterable_iterator (GEE_ITERABLE (values));
  g_autoptr (MockIndividual) person = NULL;

  while (!person && gee_iterator_next (iterator)) {
    g_autoptr (FolksIndividual) individual = gee_iterator_get (iterator);

    if (g_strcmp0 (folks_individual_get_display_name (individual), "Person 007") == 0)
      person = MOCK_INDIVIDUAL (g_steal_pointer (&individual));
  }
  g_assert_nonnull (person);

  /* the contacts come when there is nothing else to do */
  wait_for (calls_best_match_has_individual (best_match));
  g_assert_cmpstr (calls_best_match_get_name (best_match), ==, "Person 007");
  g_assert_false (calls_best_match_has_individual (other));
  g_assert_false (calls_best_match_has_individual (address));

  mock_individual_set_numbers (person, "cell:+4915550777");
  wait_for (calls_best_match_has_individual (other));
  g_assert_cmpstr (calls_best_match_get_name (other), ==, "Person 007");
  g_assert_false (calls_best_match_has_individual (best_match));

  mock_individual_set_numbers (person, NULL);
  wait_for (!calls_best_match_has_individual (other));
  mock_individual_set_numbers (person, "cell:+491555000007");
  wait_for (calls_best_match_has_individual (best_match));

  calls_settings_set_country_code (calls_settings_get_default (), "DE");
  wait_for (calls_best_match_has_individual (national));
  g_assert_cmpstr (calls_best_match_get_name (national), ==, "Person 008");
  calls_settings_set_country_code (calls_settings_get_default (), "US");
  wait_for (!calls_best_match_has_individual (national));
  calls_settings_set_country_code (calls_settings_get_default (), before);
}


int
main (int   argc,
      char *argv[])
{
  g_autoptr (GError) error = NULL;
  int ret;

  data_dir = g_dir_make_tmp ("calls-scroll-XXXXXX", &error);
  g_assert_no_error (error);
  g_setenv ("XDG_DATA_HOME", data_dir, TRUE);
  g_setenv ("XDG_CONFIG_HOME", data_dir, TRUE);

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
  g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);

  for (guint i = 0; i < N_CONTACTS; i++) {
    g_autofree char *name = g_strdup_printf ("Person %03u", i);
    g_autofree char *number = g_strdup_printf ("cell:+49155500%04u", i);
    FolksIndividual *individual = mock_individual_new (name, FALSE, number);

    if (has_picture (i)) {
      g_autofree char *path = get_picture_path (i);

      write_picture (path, i, 400, 400);
      mock_individual_set_avatar (MOCK_INDIVIDUAL (individual), path);
    }
    mock_individuals_add (individual);
  }

  g_test_add_func ("/Calls/Scroll/cost", test_cost);
  g_test_add_func ("/Calls/Scroll/whose_picture", test_whose_picture);
  g_test_add_func ("/Calls/Scroll/menu", test_menu);
  g_test_add_func ("/Calls/Scroll/avatar", test_avatar);
  g_test_add_func ("/Calls/Scroll/call_screen", test_call_screen);
  g_test_add_func ("/Calls/Scroll/numbers", test_numbers);
  g_test_add_func ("/Calls/Scroll/names_follow", test_names_follow);

  ret = g_test_run ();

  g_spawn_sync (NULL, (char *[]) { "rm", "-rf", data_dir, NULL }, NULL, G_SPAWN_SEARCH_PATH,
                NULL, NULL, NULL, NULL, NULL, NULL);
  return ret;
}
