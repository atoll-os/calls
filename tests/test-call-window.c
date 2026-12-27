/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* The call window at the sizes of a phone: whatever the height, the text size and the state of the
 * call, the button that ends (or declines) it has to be inside of the window, big enough for a
 * thumb, and covered by nothing.
 *
 * CALLS_TEST_SHOTS=DIR additionally writes a picture of every case to DIR.
 * CALLS_TEST_INJECT=bench/inject of Priel's source additionally plays touches, in a headless mutter with
 * one monitor of 360x780 and PipeWire.
 */

#include "calls-config.h"

#include "calls-call-window.h"
#include "calls-main-window.h"
#include "calls-call-record.h"
#include "calls-manager.h"
#include "calls-other-call-row.h"
#include "calls-message-source.h"
#include "calls-plugin-manager.h"
#include "calls-ui-call-data.h"
#include "frame-warnings.h"

#include <glib/gi18n.h>
#include <adwaita.h>
#include <call-ui.h>
#include <cui-audio-handler-dummy.h>
#include <glib/gstdio.h>
#include <signal.h>

#define MIN_TARGET 48
/* the window's size without what is drawn around it */
#define SHADOW 16

typedef enum {
  CASE_CALLING,
  CASE_ACTIVE,
  CASE_KEYPAD,
  CASE_INCOMING,
  CASE_SECOND_INCOMING,
  CASE_SECOND_ACTIVE,
  CASE_FAILED,
  N_CASES
} Case;

static const char * const case_names[N_CASES] = {
  "calling", "active", "keypad", "incoming", "second-incoming", "second-active", "failed",
};

typedef struct {
  int width;
  int height;
} Size;

static const Size sizes[] = {
  { 360, 360 }, { 360, 600 }, { 360, 780 }, { 780, 360 }, { 900, 640 },
};

static const double text_scales[] = { 1.0, 1.5 };

static GtkApplication *app;
static GList *ui_calls;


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


/* A window that is bigger than asked for because its contents need it stays so, and the checks see it */
static void
wait_for_size (GtkWidget  *window,
               const Size *size)
{
  for (int i = 0; i < 40; i++) {
    spin (25);
    if (ABS (gtk_widget_get_width (window) - size->width) <= SHADOW &&
        ABS (gtk_widget_get_height (window) - size->height) <= SHADOW)
      break;
  }

  /* and a frame or two for what the new size changes */
  spin (60);
}


static CallsCall *
get_call (guint n)
{
  CallsCall *call = NULL;

  g_assert_cmpuint (g_list_length (ui_calls), >, n);
  g_object_get (g_list_nth_data (ui_calls, n), "call", &call, NULL);
  g_object_unref (call); /* the origin keeps it */

  return call;
}


static CallsCall *
add_call (gboolean    inbound,
          const char *name)
{
  guint n = g_list_length (ui_calls);

  if (inbound) {
    raise (SIGUSR1);
  } else {
    g_autoptr (CallsOrigin) origin =
      g_list_model_get_item (calls_manager_get_origins (calls_manager_get_default ()), 0);

    calls_origin_dial (origin, "+49 30 23125 042");
  }

  while (g_list_length (ui_calls) == n)
    g_main_context_iteration (NULL, TRUE);

  /* the window waits 100 ms before it shows an incoming call */
  if (inbound)
    spin (150);

  calls_call_set_name (get_call (n), name);
  return get_call (n);
}


/* The first visible widget below @widget with an icon of that name */
static GtkWidget *
find_icon (GtkWidget  *widget,
           const char *icon_name)
{
  if (!gtk_widget_get_visible (widget))
    return NULL;

  if (GTK_IS_IMAGE (widget) && gtk_widget_get_mapped (widget) &&
      g_strcmp0 (gtk_image_get_icon_name (GTK_IMAGE (widget)), icon_name) == 0)
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget);
       child;
       child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find_icon (child, icon_name);

    if (found)
      return found;
  }

  return NULL;
}


static GtkWidget *
find_label (GtkWidget  *widget,
            const char *text)
{
  if (!gtk_widget_get_visible (widget))
    return NULL;

  if (GTK_IS_LABEL (widget) && g_strcmp0 (gtk_label_get_label (GTK_LABEL (widget)), text) == 0)
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget);
       child;
       child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find_label (child, text);

    if (found)
      return found;
  }

  return NULL;
}


static GtkWidget *
find_button (GtkWidget  *window,
             const char *icon_name)
{
  GtkWidget *icon = find_icon (window, icon_name);

  return icon ? gtk_widget_get_ancestor (icon, GTK_TYPE_BUTTON) : NULL;
}


static void
save_picture (GtkWidget  *window,
              const Size *size,
              const char *name)
{
  const char *dir = g_getenv ("CALLS_TEST_SHOTS");
  g_autofree char *path = NULL;
  g_autoptr (GdkPaintable) paintable = NULL;
  g_autoptr (GskRenderNode) node = NULL;
  g_autoptr (GdkTexture) texture = NULL;

  if (!dir)
    return;

  paintable = gtk_widget_paintable_new (window);
  /* there is nothing to paint while the window gets its new size */
  for (int i = 0; !node && i < 20; i++) {
    g_autoptr (GtkSnapshot) snapshot = gtk_snapshot_new ();

    if (i > 0)
      spin (50);
    gtk_snapshot_scale (snapshot, 2, 2);
    gdk_paintable_snapshot (paintable, snapshot,
                            gtk_widget_get_width (window), gtk_widget_get_height (window));
    node = gtk_snapshot_free_to_node (g_steal_pointer (&snapshot));
  }
  g_assert_nonnull (node);
  texture = gsk_renderer_render_texture (gtk_native_get_renderer (GTK_NATIVE (window)), node,
                                         &GRAPHENE_RECT_INIT (0, 0, 2 * size->width, 2 * size->height));
  path = g_strdup_printf ("%s/%s.png", dir, name);
  g_assert_true (gdk_texture_save_to_png (texture, path));
}


static void
check_hang_up (GtkWidget  *window,
               const Size *size,
               const char *name)
{
  GtkWidget *button = find_button (window, "call-stop-symbolic");
  graphene_rect_t bounds;
  GtkWidget *picked;

  if (!button) {
    g_test_message ("%s: no button to hang up", name);
    g_test_fail ();
    return;
  }

  g_assert_true (gtk_widget_compute_bounds (button, window, &bounds));
  g_test_message ("%s: window %dx%d, button %.0fx%.0f at %.0f,%.0f", name,
                  gtk_widget_get_width (window), gtk_widget_get_height (window),
                  bounds.size.width, bounds.size.height, bounds.origin.x, bounds.origin.y);

  if (bounds.size.width < MIN_TARGET || bounds.size.height < MIN_TARGET ||
      bounds.origin.x < 0 || bounds.origin.y < 0 ||
      bounds.origin.x + bounds.size.width > size->width ||
      bounds.origin.y + bounds.size.height > size->height) {
    g_test_message ("%s: the button to hang up is outside of the window or too small", name);
    g_test_fail ();
  }

  if (!gtk_widget_is_sensitive (button)) {
    g_test_message ("%s: the button to hang up is insensitive", name);
    g_test_fail ();
  }

  picked = gtk_widget_pick (window,
                            bounds.origin.x + bounds.size.width / 2,
                            bounds.origin.y + bounds.size.height / 2,
                            GTK_PICK_DEFAULT);
  if (!picked || !(picked == button || gtk_widget_is_ancestor (picked, button))) {
    g_test_message ("%s: the button to hang up is covered by a %s", name,
                    picked ? G_OBJECT_TYPE_NAME (picked) : "(nothing)");
    g_test_fail ();
  }
}


/* All twelve keys are there, and wide enough for a thumb */
static void
check_keypad (GtkWidget  *window,
              const char *name)
{
  static const char * const keys[] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "∗", "0", "#" };

  for (guint i = 0; i < G_N_ELEMENTS (keys); i++) {
    GtkWidget *label = find_label (window, keys[i]);
    GtkWidget *button = label ? gtk_widget_get_ancestor (label, GTK_TYPE_BUTTON) : NULL;

    graphene_rect_t bounds;

    if (!button ||
        !gtk_widget_compute_bounds (button, window, &bounds) ||
        bounds.size.width < 80 || bounds.size.height < 36) {
      g_test_message ("%s: the key %s is missing or too small", name, keys[i]);
      g_test_fail ();
    }
  }
}


static void
set_text_scale (double scale)
{
  g_object_set (gtk_settings_get_default (),
                "gtk-xft-dpi", (int) (96 * 1024 * scale),
                NULL);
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


static GtkWidget *
new_window (void)
{
  return GTK_WIDGET (calls_call_window_new (app));
}


static void
test_hang_up_visible (gconstpointer data)
{
  Case c = GPOINTER_TO_INT (data);
  GtkWidget *window = new_window ();

  switch (c) {
  case CASE_CALLING:
    add_call (FALSE, "Annika Brandt");
    break;

  case CASE_ACTIVE:
  case CASE_KEYPAD:
    calls_call_set_state (add_call (FALSE, "Annika Brandt"), CALLS_CALL_STATE_ACTIVE);
    break;

  case CASE_INCOMING:
    add_call (TRUE, "Jonas Petersen");
    break;

  case CASE_SECOND_INCOMING:
    calls_call_set_state (add_call (FALSE, "Annika Brandt"), CALLS_CALL_STATE_ACTIVE);
    add_call (TRUE, "Jonas Petersen");
    break;

  case CASE_SECOND_ACTIVE:
    calls_call_set_state (add_call (FALSE, "Annika Brandt"), CALLS_CALL_STATE_HELD);
    calls_call_set_state (add_call (TRUE, "Jonas Petersen"), CALLS_CALL_STATE_ACTIVE);
    break;

  /* what can be on, is; a headset is in; and the call does not end */
  case CASE_FAILED:
  {
    static const CuiAudioOutputKind kinds[] = {
      CUI_AUDIO_OUTPUT_HEADSET, CUI_AUDIO_OUTPUT_EARPIECE, CUI_AUDIO_OUTPUT_SPEAKER,
    };

    calls_call_set_state (add_call (FALSE, "Annika Brandt"), CALLS_CALL_STATE_ACTIVE);
    cui_audio_handler_dummy_set_outputs (CUI_AUDIO_HANDLER_DUMMY (cui_get_default_audio_handler ()),
                                         kinds, G_N_ELEMENTS (kinds));
    cui_audio_handler_mute_mic (cui_get_default_audio_handler (), TRUE);
    g_setenv ("CALLS_DUMMY_HANG_UP", "error", TRUE);
    cui_call_hang_up (g_list_nth_data (ui_calls, 0));
    break;
  }

  case N_CASES:
  default:
    g_assert_not_reached ();
  }

  if (c == CASE_KEYPAD) {
    GtkWidget *keypad;

    spin (100);
    keypad = find_button (window, "input-dialpad-symbolic");
    g_assert_true (GTK_IS_TOGGLE_BUTTON (keypad));
    gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (keypad), TRUE);
  }

  /* the window is on the screen before it gets other sizes */
  spin (300);

  for (guint t = 0; t < G_N_ELEMENTS (text_scales); t++) {
    set_text_scale (text_scales[t]);

    for (guint s = 0; s < G_N_ELEMENTS (sizes); s++) {
      g_autofree char *name = g_strdup_printf ("%s-%dx%d-text%d.%d", case_names[c],
                                               sizes[s].width, sizes[s].height,
                                               (int) text_scales[t], (int) (text_scales[t] * 10) % 10);
      g_autofree char *dark = g_strconcat (name, "-dark", NULL);

      gtk_window_set_default_size (GTK_WINDOW (window), sizes[s].width, sizes[s].height);
      gtk_window_present (GTK_WINDOW (window));
      wait_for_size (window, &sizes[s]);

      check_hang_up (window, &sizes[s], name);
      if (c == CASE_KEYPAD)
        check_keypad (window, name);
      save_picture (window, &sizes[s], name);

      if (g_getenv ("CALLS_TEST_SHOTS") && t == 0) {
        adw_style_manager_set_color_scheme (adw_style_manager_get_default (),
                                            ADW_COLOR_SCHEME_FORCE_DARK);
        spin (60);
        save_picture (window, &sizes[s], dark);
        adw_style_manager_set_color_scheme (adw_style_manager_get_default (),
                                            ADW_COLOR_SCHEME_FORCE_LIGHT);
      }
    }
  }

  set_text_scale (1.0);
  g_unsetenv ("CALLS_DUMMY_HANG_UP");
  end_calls ();
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
click (GtkWidget *button)
{
  g_assert_true (GTK_IS_BUTTON (button));
  g_assert_true (gtk_widget_is_sensitive (button));
  g_signal_emit_by_name (button, "clicked");
}


/* An error is said in the window, and hanging up can be tried again */
static void
test_hang_up_error (void)
{
  GtkWidget *window = new_window ();
  CallsCall *call = add_call (FALSE, "Annika Brandt");

  calls_call_set_state (call, CALLS_CALL_STATE_ACTIVE);
  spin (300);
  /* the network's name for the caller came after the call was added */
  g_assert_nonnull (find_label (window, "Annika Brandt"));

  g_setenv ("CALLS_DUMMY_HANG_UP", "error", TRUE);
  click (find_button (window, "call-stop-symbolic"));
  g_assert_nonnull (find_label (window, "Could not hang up: no network"));

  /* a message of the application does not cover the button either */
  calls_message_source_emit_message (CALLS_MESSAGE_SOURCE (calls_manager_get_default ()),
                                     "Something else", GTK_MESSAGE_ERROR);
  spin (300);
  g_assert_nonnull (find_label (window, "Something else"));
  check_hang_up (window, &(Size) { gtk_widget_get_width (window), gtk_widget_get_height (window) }, "message");

  g_unsetenv ("CALLS_DUMMY_HANG_UP");
  click (find_button (window, "call-stop-symbolic"));
  g_assert_cmpint (calls_call_get_state (call), ==, CALLS_CALL_STATE_DISCONNECTED);

  end_calls ();
  gtk_window_destroy (GTK_WINDOW (window));
}


/* The window cannot be closed under a call */
static void
test_close (void)
{
  GtkWidget *window = new_window ();

  calls_call_set_state (add_call (FALSE, "Annika Brandt"), CALLS_CALL_STATE_ACTIVE);
  spin (300);
  gtk_window_close (GTK_WINDOW (window));
  spin (100);
  g_assert_true (gtk_widget_get_visible (window));

  end_calls ();
  g_assert_false (gtk_widget_get_visible (window));
  gtk_window_destroy (GTK_WINDOW (window));
}


static gboolean screen_locked;

static void
screen_saver_call (GDBusConnection       *connection,
                   const char            *sender,
                   const char            *object_path,
                   const char            *interface_name,
                   const char            *method_name,
                   GVariant              *parameters,
                   GDBusMethodInvocation *invocation,
                   gpointer               user_data)
{
  g_dbus_method_invocation_return_value (invocation, g_variant_new ("(b)", screen_locked));
}


static void
lock_screen (GDBusConnection *bus,
             gboolean         lock)
{
  g_autoptr (GError) error = NULL;

  screen_locked = lock;
  g_dbus_connection_emit_signal (bus, NULL, "/org/gnome/ScreenSaver", "org.gnome.ScreenSaver",
                                 "ActiveChanged", g_variant_new ("(b)", lock), &error);
  g_assert_no_error (error);
  spin (200);
}


/* On the lock screen nothing can take the window away: it could not be brought back */
static void
test_locked (void)
{
  static const GDBusInterfaceVTable vtable = { .method_call = screen_saver_call };
  g_autoptr (GError) error = NULL;
  g_autoptr (GDBusConnection) bus = g_bus_get_sync (G_BUS_TYPE_SESSION, NULL, &error);
  g_autoptr (GDBusNodeInfo) info = NULL;
  GtkWidget *window;
  guint object;
  guint name;

  g_assert_no_error (error);
  info = g_dbus_node_info_new_for_xml ("<node><interface name='org.gnome.ScreenSaver'>"
                                       "<method name='GetActive'><arg type='b' direction='out'/></method>"
                                       "<signal name='ActiveChanged'><arg type='b'/></signal>"
                                       "</interface></node>", &error);
  g_assert_no_error (error);
  object = g_dbus_connection_register_object (bus, "/org/gnome/ScreenSaver", info->interfaces[0],
                                              &vtable, NULL, NULL, &error);
  g_assert_no_error (error);
  name = g_bus_own_name_on_connection (bus, "org.gnome.ScreenSaver", G_BUS_NAME_OWNER_FLAGS_NONE,
                                       NULL, NULL, NULL, NULL);

  /* it was locked before the window was there */
  screen_locked = TRUE;
  g_object_set (gtk_settings_get_default (), "gtk-decoration-layout", ":minimize,close", NULL);
  window = new_window ();
  calls_call_set_state (add_call (TRUE, "Jonas Petersen"), CALLS_CALL_STATE_ACTIVE);
  spin (300);
  g_assert_null (find_icon (window, "window-close-symbolic"));
  g_assert_null (find_icon (window, "window-minimize-symbolic"));
  gtk_window_close (GTK_WINDOW (window));
  spin (100);
  g_assert_true (gtk_widget_get_mapped (window));
  check_hang_up (window, &(Size) { gtk_widget_get_width (window), gtk_widget_get_height (window) }, "locked");

  lock_screen (bus, FALSE);
  g_assert_nonnull (find_icon (window, "window-close-symbolic"));
  lock_screen (bus, TRUE);
  g_assert_null (find_icon (window, "window-close-symbolic"));

  end_calls ();
  gtk_window_destroy (GTK_WINDOW (window));
  g_bus_unown_name (name);
  g_dbus_connection_unregister_object (bus, object);
}


/* The main window leads back to a call, as long as there is one */
static void
test_back_to_call (void)
{
  g_autoptr (GListStore) records = g_list_store_new (CALLS_TYPE_CALL_RECORD);
  GtkWidget *window = new_window ();
  GtkWidget *main_window =
    GTK_WIDGET (calls_main_window_new (app, G_LIST_MODEL (records)));
  GtkWidget *banner;

  calls_main_window_set_call_window (CALLS_MAIN_WINDOW (main_window), GTK_WINDOW (window));
  gtk_window_present (GTK_WINDOW (main_window));
  spin (200);
  banner = gtk_widget_get_ancestor (find_label (main_window, "Call in progress"), ADW_TYPE_BANNER);
  g_assert_false (adw_banner_get_revealed (ADW_BANNER (banner)));

  calls_call_set_state (add_call (FALSE, "Annika Brandt"), CALLS_CALL_STATE_ACTIVE);
  spin (200);
  g_assert_true (adw_banner_get_revealed (ADW_BANNER (banner)));

  end_calls ();
  g_assert_false (adw_banner_get_revealed (ADW_BANNER (banner)));
  gtk_window_destroy (GTK_WINDOW (main_window));
  gtk_window_destroy (GTK_WINDOW (window));
}


/* Two calls: the one that is talked to is shown, and one click goes to the other */
static void
click_label (GtkWidget  *window,
             const char *text)
{
  GtkWidget *label = find_label (window, text);

  g_assert_nonnull (label);
  g_assert_true (gtk_widget_get_mapped (label));
  click (gtk_widget_get_ancestor (label, GTK_TYPE_BUTTON));
}


/* The buttons for a second call do what they say, to both calls */
static void
test_waiting (void)
{
  static const struct { const char *label; CallsCallState one, two; } buttons[] = {
    { "Hold and answer", CALLS_CALL_STATE_HELD, CALLS_CALL_STATE_ACTIVE },
    { "Hang up and answer", CALLS_CALL_STATE_DISCONNECTED, CALLS_CALL_STATE_ACTIVE },
    { "Decline", CALLS_CALL_STATE_ACTIVE, CALLS_CALL_STATE_DISCONNECTED },
  };
  GtkWidget *window = new_window ();

  for (guint i = 0; i < G_N_ELEMENTS (buttons); i++) {
    g_autoptr (CallsCall) one = g_object_ref (add_call (FALSE, "Annika Brandt"));
    g_autoptr (CallsCall) two = NULL;

    calls_call_set_state (one, CALLS_CALL_STATE_ACTIVE);
    two = g_object_ref (add_call (TRUE, "Jonas Petersen"));
    spin (600);
    click_label (window, buttons[i].label);
    g_assert_cmpint (calls_call_get_state (one), ==, buttons[i].one);
    g_assert_cmpint (calls_call_get_state (two), ==, buttons[i].two);
    spin (300);

    /* both are there: which one is on hold, and how to go back to it */
    if (i == 0) {
      GtkWidget *row = gtk_widget_get_ancestor (find_label (window, "Switch"), CALLS_TYPE_OTHER_CALL_ROW);

      g_assert_nonnull (row);
      g_assert_nonnull (find_label (row, "Annika Brandt"));
      g_assert_nonnull (find_label (row, "Call held"));
    }
    end_calls ();
  }

  /* the first call ends while the second one rings: nothing to hold or to hang up any more */
  calls_call_set_state (add_call (FALSE, "Annika Brandt"), CALLS_CALL_STATE_ACTIVE);
  add_call (TRUE, "Jonas Petersen");
  g_assert_nonnull (find_label (window, "Hang up and answer"));
  calls_call_hang_up (get_call (0));
  spin (100);
  g_assert_null (find_label (window, "Hang up and answer"));
  g_assert_nonnull (find_label (window, "Answer"));
  end_calls ();

  /* a third call: the network holds only one */
  calls_call_set_state (add_call (FALSE, "Annika Brandt"), CALLS_CALL_STATE_HELD);
  calls_call_set_state (add_call (FALSE, "Clemens Vogt"), CALLS_CALL_STATE_ACTIVE);
  add_call (TRUE, "Jonas Petersen");
  g_assert_null (find_label (window, "Hold and answer"));
  g_assert_nonnull (find_label (window, "Hang up and answer"));
  end_calls ();

  gtk_window_destroy (GTK_WINDOW (window));
}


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


/* A finger that slides over the buttons for a second call answers nothing, and hangs nothing up */
static void
test_touch_waiting (void)
{
  static const struct { int from, to; guint ms, rest; } swipes[] = {
    { 180, 205, 32, 0 }, { 180, 155, 32, 0 }, { 60, 300, 80, 0 }, { 60, 300, 400, 0 }, { 300, 60, 200, 300 },
  };
  static const char *const labels[] = { "Hang up and answer", "Decline", "Hold and answer" };
  GtkWidget *window;
  CallsCall *one, *two;

  if (!g_getenv ("CALLS_TEST_INJECT")) {
    g_test_skip ("CALLS_TEST_INJECT is not set");
    return;
  }

  window = new_window ();
  gtk_window_fullscreen (GTK_WINDOW (window));
  one = add_call (FALSE, "Annika Brandt");
  calls_call_set_state (one, CALLS_CALL_STATE_ACTIVE);
  two = add_call (TRUE, "Jonas Petersen");
  spin (900);
  g_assert_cmpint (gtk_widget_get_width (window), ==, 360);
  g_assert_cmpint (gtk_widget_get_height (window), ==, 780);

  for (guint i = 0; i < G_N_ELEMENTS (labels); i++) {
    GtkWidget *button = gtk_widget_get_ancestor (find_label (window, labels[i]), GTK_TYPE_BUTTON);
    graphene_rect_t bounds;
    double y;

    g_assert_true (gtk_widget_compute_bounds (button, window, &bounds));
    y = bounds.origin.y + bounds.size.height / 2;
    for (guint j = 0; j < G_N_ELEMENTS (swipes); j++) {
      touch (swipes[j].from, swipes[j].to, y, swipes[j].ms, swipes[j].rest);
      g_test_message ("%s, %d to %d in %u ms: %d, %d", labels[i], swipes[j].from, swipes[j].to, swipes[j].ms,
                      calls_call_get_state (one), calls_call_get_state (two));
      g_assert_cmpint (calls_call_get_state (one), ==, CALLS_CALL_STATE_ACTIVE);
      g_assert_cmpint (calls_call_get_state (two), ==, CALLS_CALL_STATE_INCOMING);
    }
    /* and all of that did arrive: a tap at the same place answers */
    if (i == G_N_ELEMENTS (labels) - 1)
      touch (180, 180, y, 56, 0);
  }
  g_assert_cmpint (calls_call_get_state (one), ==, CALLS_CALL_STATE_HELD);
  g_assert_cmpint (calls_call_get_state (two), ==, CALLS_CALL_STATE_ACTIVE);

  end_calls ();
  gtk_window_destroy (GTK_WINDOW (window));
}


static void
test_swap (void)
{
  GtkWidget *window = new_window ();
  CallsCall *one = add_call (FALSE, "Annika Brandt");
  CallsCall *two;

  calls_call_set_state (one, CALLS_CALL_STATE_ACTIVE);
  two = add_call (TRUE, "Jonas Petersen");
  spin (300);
  /* it rings: it can be answered, and the way back to the first call is there */
  g_assert_nonnull (find_label (window, "Hold and answer"));
  g_assert_nonnull (find_label (window, "Annika Brandt"));

  /* on hold now would answer the call that rings */
  click (gtk_widget_get_ancestor (find_label (window, "Show"), GTK_TYPE_BUTTON));
  spin (100);
  click (gtk_widget_get_ancestor (find_label (window, "Hold"), GTK_TYPE_BUTTON));
  spin (100);
  g_assert_cmpint (calls_call_get_state (one), ==, CALLS_CALL_STATE_ACTIVE);
  g_assert_cmpint (calls_call_get_state (two), ==, CALLS_CALL_STATE_INCOMING);
  g_assert_nonnull (find_label (window, "Answer or decline the other call first"));

  calls_call_answer (two);
  spin (100);
  g_assert_cmpint (calls_call_get_state (one), ==, CALLS_CALL_STATE_HELD);

  click (gtk_widget_get_ancestor (find_label (window, "Switch"), GTK_TYPE_BUTTON));
  spin (100);
  g_assert_cmpint (calls_call_get_state (one), ==, CALLS_CALL_STATE_ACTIVE);
  g_assert_cmpint (calls_call_get_state (two), ==, CALLS_CALL_STATE_HELD);

  /* the button ends the call that is shown, and the other one comes up at once */
  click (find_button (window, "call-stop-symbolic"));
  g_assert_cmpint (calls_call_get_state (one), ==, CALLS_CALL_STATE_DISCONNECTED);
  spin (100);
  click (find_button (window, "call-stop-symbolic"));
  g_assert_cmpint (calls_call_get_state (two), ==, CALLS_CALL_STATE_DISCONNECTED);

  end_calls ();
  gtk_window_destroy (GTK_WINDOW (window));
}


int
main (int   argc,
      char *argv[])
{
  g_autoptr (GError) error = NULL;
  CallsManager *manager;
  int ret;

  g_test_init (&argc, &argv, NULL);
  ignore_frame_warnings ();
  textdomain (GETTEXT_PACKAGE);
  bindtextdomain (GETTEXT_PACKAGE, LOCALEDIR);
  gtk_init ();

  app = GTK_APPLICATION (adw_application_new ("org.gnome.Calls", G_APPLICATION_NON_UNIQUE));
  /* The main window listens to this signal of CallsApplication */
  g_signal_new ("main-window-closed", ADW_TYPE_APPLICATION, G_SIGNAL_RUN_FIRST,
                0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  g_assert_true (g_application_register (G_APPLICATION (app), NULL, &error));
  g_assert_no_error (error);
  cui_init (FALSE);
  g_object_set (gtk_settings_get_default (), "gtk-enable-animations", FALSE, NULL);

  manager = calls_manager_get_default ();
  g_signal_connect (manager, "ui-call-added", G_CALLBACK (on_call_added), NULL);
  g_signal_connect (manager, "ui-call-removed", G_CALLBACK (on_call_removed), NULL);
  g_assert_true (calls_plugin_manager_load_plugin (calls_plugin_manager_get_default (), "dummy", &error));
  g_assert_no_error (error);

  for (int c = 0; c < N_CASES; c++) {
    g_autofree char *path = g_strconcat ("/Calls/CallWindow/hang_up_visible/", case_names[c], NULL);

    g_test_add_data_func (path, GINT_TO_POINTER (c), test_hang_up_visible);
  }

  g_test_add_func ("/Calls/CallWindow/hang_up_error", test_hang_up_error);
  g_test_add_func ("/Calls/CallWindow/close", test_close);
  g_test_add_func ("/Calls/CallWindow/locked", test_locked);
  g_test_add_func ("/Calls/CallWindow/swap", test_swap);
  g_test_add_func ("/Calls/CallWindow/waiting", test_waiting);
  g_test_add_func ("/Calls/CallWindow/touch", test_touch_waiting);
  g_test_add_func ("/Calls/CallWindow/back_to_call", test_back_to_call);

  ret = g_test_run ();

  g_object_unref (app);
  return ret;
}
