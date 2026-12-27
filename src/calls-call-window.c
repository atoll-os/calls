/*
 * Copyright (C) 2018 Purism SPC
 *
 * This file is part of Calls.
 *
 * Calls is free software: you can redistribute it and/or modify it
 * under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Calls is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Calls.  If not, see <http://www.gnu.org/licenses/>.
 *
 * Authors:
 *     Bob Ham <bob.ham@puri.sm>
 *     Adrien Plazas <adrien.plazas@puri.sm>
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 */

#define G_LOG_DOMAIN "CallsCallWindow"

#include "calls-call-window.h"
#include "calls-origin.h"
#include "calls-other-call-row.h"
#include "calls-manager.h"
#include "calls-ui-call-data.h"
#include "calls-util.h"

#include <adwaita.h>
#include <cui-call-display.h>
#include <glib/gi18n.h>
#include <glib-object.h>

#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/wayland/gdkwayland.h>
#endif

/* The Wayland app ID of this window. The other windows have the application's: a lock screen
 * that shows calls has to tell this window from the one with the dial pad and the history */
#define CALL_WINDOW_APP_ID "org.gnome.Calls.CallWindow"


/* Who knows whether the screen is locked. GNOME Shell has a name of its own for it; there, the first
 * one belongs to a helper that need not run */
static const char * const screen_savers[] = { "org.gnome.ScreenSaver", "org.gnome.Shell.ScreenShield" };

struct _CallsCallWindow {
  GtkApplicationWindow    parent_instance;

  GListStore             *displays; /* a CuiCallDisplay per call */

  GtkStack               *call_stack;
  GtkBox                 *other_calls; /* a row for every call that is not on the stack's top */

  guint                   inhibit_cookie;

  AdwHeaderBar           *header_bar;
  GDBusConnection        *bus;
  GCancellable           *cancellable;
  guint                   screen_saver_id;
  guint                   screen_saver_watch[G_N_ELEMENTS (screen_savers)];
  gboolean                locked; /* the screen */
};

G_DEFINE_TYPE (CallsCallWindow, calls_call_window, GTK_TYPE_APPLICATION_WINDOW);


static void
session_inhibit (CallsCallWindow *self, gboolean inhibit)
{
  if (inhibit) {
    if (self->inhibit_cookie == 0)
      self->inhibit_cookie =
        gtk_application_inhibit (gtk_window_get_application (GTK_WINDOW (self)),
                                 GTK_WINDOW (self),
                                 GTK_APPLICATION_INHIBIT_SUSPEND |
                                 GTK_APPLICATION_INHIBIT_IDLE |
                                 GTK_APPLICATION_INHIBIT_LOGOUT |
                                 GTK_APPLICATION_INHIBIT_SWITCH,
                                 "call active");
  } else {
    if (self->inhibit_cookie != 0)
      gtk_application_uninhibit (gtk_window_get_application (GTK_WINDOW (self)),
                                 self->inhibit_cookie);
    self->inhibit_cookie = 0;
  }

}


static CuiCallDisplay *
get_visible_display (CallsCallWindow *self)
{
  GtkWidget *child = gtk_stack_get_visible_child (self->call_stack);

  return child ? CUI_CALL_DISPLAY (child) : NULL;
}


static void
update_other_calls (CallsCallWindow *self)
{
  CuiCallDisplay *visible = get_visible_display (self);

  for (GtkWidget *row = gtk_widget_get_first_child (GTK_WIDGET (self->other_calls));
       row;
       row = gtk_widget_get_next_sibling (row))
    gtk_widget_set_visible (row,
                            calls_other_call_row_get_call (CALLS_OTHER_CALL_ROW (row)) !=
                            cui_call_display_get_call (visible));
}


static void
set_focus (CallsCallWindow *self,
           CuiCallDisplay  *display)
{
  if (!display || gtk_stack_get_visible_child (self->call_stack) == GTK_WIDGET (display))
    return;

  gtk_stack_set_visible_child (self->call_stack, GTK_WIDGET (display));
  update_other_calls (self);
}


static CuiCallDisplay *
find_display (CallsCallWindow *self,
              CuiCall         *call)
{
  guint n = g_list_model_get_n_items (G_LIST_MODEL (self->displays));

  for (guint i = 0; i < n; i++) {
    g_autoptr (CuiCallDisplay) display = g_list_model_get_item (G_LIST_MODEL (self->displays), i);

    if (cui_call_display_get_call (display) == call)
      return display;
  }

  return NULL;
}


/* The call to show when the one that was shown is gone: one that rings, the active one, any */
static CuiCallDisplay *
find_next_display (CallsCallWindow *self)
{
  static const CuiCallState order[] = {
    CUI_CALL_STATE_INCOMING, CUI_CALL_STATE_ACTIVE, CUI_CALL_STATE_CALLING, CUI_CALL_STATE_HELD,
  };
  guint n = g_list_model_get_n_items (G_LIST_MODEL (self->displays));
  g_autoptr (CuiCallDisplay) first = NULL;

  for (guint s = 0; s < G_N_ELEMENTS (order); s++) {
    for (guint i = 0; i < n; i++) {
      g_autoptr (CuiCallDisplay) display = g_list_model_get_item (G_LIST_MODEL (self->displays), i);

      if (cui_call_get_state (cui_call_display_get_call (display)) == order[s])
        return display;
    }
  }

  first = g_list_model_get_item (G_LIST_MODEL (self->displays), 0);
  return first;
}


/* A call that rings while another one is active: tell its display what can become of that one. The network
 * holds only one, so with a second one on hold the active one has to end */
static void
update_waiting (CallsCallWindow *self)
{
  guint n = g_list_model_get_n_items (G_LIST_MODEL (self->displays));

  for (guint i = 0; i < n; i++) {
    g_autoptr (CuiCallDisplay) display = g_list_model_get_item (G_LIST_MODEL (self->displays), i);
    CuiCall *call = cui_call_display_get_call (display);
    gboolean waiting = FALSE;
    gboolean can_hold = TRUE;

    for (guint j = 0; call && j < n; j++) {
      g_autoptr (CuiCallDisplay) other_display = g_list_model_get_item (G_LIST_MODEL (self->displays), j);
      CuiCall *other = cui_call_display_get_call (other_display);

      if (!other || !calls_ui_call_data_waits_for (CALLS_UI_CALL_DATA (call), CALLS_UI_CALL_DATA (other)))
        continue;

      if (cui_call_get_state (other) == CUI_CALL_STATE_ACTIVE) {
        waiting = TRUE;
        can_hold &= cui_call_get_can_hold (other);
      } else if (cui_call_get_state (other) == CUI_CALL_STATE_HELD) {
        can_hold = FALSE;
      }
    }

    cui_call_display_set_waiting (display, waiting, can_hold);
  }
}


static void
update_visibility (CallsCallWindow *self)
{
  guint calls = g_list_model_get_n_items (G_LIST_MODEL (self->displays));

  gtk_widget_set_visible (GTK_WIDGET (self), calls > 0);

  session_inhibit (self, !!calls);
}


static void
on_other_call_clicked (CallsOtherCallRow *row,
                       CallsCallWindow   *self)
{
  CuiCall *call = calls_other_call_row_get_call (row);

  set_focus (self, find_display (self, call));

  /* to go to a call that waits is to talk to it; the network puts the other one on hold */
  if (cui_call_get_state (call) == CUI_CALL_STATE_HELD && cui_call_get_can_hold (call))
    cui_call_set_hold (call, FALSE);
}


static void
on_call_state_changed (CallsCallWindow *self,
                       GParamSpec      *pspec,
                       CuiCall         *call)
{
  CuiCallDisplay *visible = get_visible_display (self);
  CuiCallState state = cui_call_get_state (call);

  update_waiting (self);

  if (!visible || cui_call_display_get_call (visible) == call) {
    /* the shown call is over: do not wait with the other one until its display is gone */
    if (state == CUI_CALL_STATE_DISCONNECTED)
      set_focus (self, find_next_display (self));
    return;
  }

  /* the call that is talked to is the one that is shown, unless another one rings */
  if (state == CUI_CALL_STATE_ACTIVE &&
      cui_call_get_state (cui_call_display_get_call (visible)) != CUI_CALL_STATE_INCOMING)
    set_focus (self, find_display (self, call));
}


static void
add_call_to_window (CallsCallWindow *self,
                    CallsUiCallData *ui_call_data)
{
  CuiCall *call = (CuiCall *) ui_call_data;
  CuiCallDisplay *display;
  GtkWidget *row;

  g_assert (CALLS_IS_CALL_WINDOW (self));
  g_assert (CUI_IS_CALL (call));

  display = cui_call_display_new (call);
  gtk_stack_add_child (self->call_stack, GTK_WIDGET (display));
  g_list_store_append (self->displays, display);

  row = GTK_WIDGET (calls_other_call_row_new (call));
  g_signal_connect (row, "clicked", G_CALLBACK (on_other_call_clicked), self);
  gtk_box_append (self->other_calls, row);

  g_signal_connect_object (call, "notify::state",
                           G_CALLBACK (on_call_state_changed),
                           self,
                           G_CONNECT_SWAPPED);

  set_focus (self, display);
  update_other_calls (self);
  update_waiting (self);
  update_visibility (self);

  /* no button has the focus: a key that was meant for something else must not answer or hang up */
  gtk_window_set_focus (GTK_WINDOW (self), NULL);
}


static void
on_call_notify_active_ui (CallsUiCallData *call,
                          GParamSpec      *unused,
                          CallsCallWindow *self)
{
  g_assert (CALLS_IS_CALL_WINDOW (self));
  g_assert (CALLS_IS_UI_CALL_DATA (call));

  if (!calls_ui_call_data_get_ui_active (call)) {
    g_warning ("UI for a call should never switch back to being inactive");
    return;
  }

  add_call_to_window (self, call);
}


static void
add_call (CallsCallWindow *self,
          CallsUiCallData *call)
{
  g_assert (CALLS_IS_CALL_WINDOW (self));
  g_assert (CALLS_IS_UI_CALL_DATA (call));

  if (calls_ui_call_data_get_ui_active (call)) {
    add_call_to_window (self, call);
    return;
  }

  g_signal_connect (call,
                    "notify::ui-active",
                    G_CALLBACK (on_call_notify_active_ui),
                    self);
}


static void
remove_call (CallsCallWindow *self,
             CallsUiCallData *ui_call_data,
             const gchar     *reason)
{
  guint n_calls;

  g_assert (CALLS_IS_CALL_WINDOW (self));
  g_assert (CALLS_IS_UI_CALL_DATA (ui_call_data));

  g_signal_handlers_disconnect_by_data (ui_call_data, self);

  g_signal_handlers_disconnect_by_func (ui_call_data, on_call_state_changed, self);

  for (GtkWidget *row = gtk_widget_get_first_child (GTK_WIDGET (self->other_calls));
       row;
       row = gtk_widget_get_next_sibling (row)) {
    if (calls_other_call_row_get_call (CALLS_OTHER_CALL_ROW (row)) == CUI_CALL (ui_call_data)) {
      gtk_box_remove (self->other_calls, row);
      break;
    }
  }

  n_calls = g_list_model_get_n_items (G_LIST_MODEL (self->displays));
  for (guint i = 0; i < n_calls; i++) {
    g_autoptr (CuiCallDisplay) display = g_list_model_get_item (G_LIST_MODEL (self->displays), i);

    if (cui_call_display_get_call (display) == CUI_CALL (ui_call_data)) {
      gboolean visible = get_visible_display (self) == display;

      g_list_store_remove (self->displays, i);
      if (visible && n_calls > 1)
        set_focus (self, find_next_display (self));
      gtk_stack_remove (self->call_stack, GTK_WIDGET (display));
      break;
    }
  }

  if (n_calls > 1)
    update_other_calls (self);
  update_waiting (self);
  update_visibility (self);
}


static void
remove_calls (CallsCallWindow *self)
{
  GtkWidget *child;

  while ((child = gtk_widget_get_first_child (GTK_WIDGET (self->other_calls))))
    gtk_box_remove (self->other_calls, child);

  /* Safely remove the call stack's children. */
  while ((child = gtk_widget_get_first_child (GTK_WIDGET (self->call_stack))))
    gtk_stack_remove (self->call_stack, child);

  g_list_store_remove_all (self->displays);

  update_visibility (self);
}


/* Not as a toast: it would lie on the button to hang up */
static void
on_message (CallsCallWindow *self,
            const char      *message)
{
  CuiCallDisplay *display = get_visible_display (self);

  if (display)
    cui_call_display_show_message (display, message);
}


/* On the lock screen there is nothing to go to but the lock screen itself, and the shell has a way
 * there and back. Without the window there would be nothing left to hang up with */
static void
set_locked (CallsCallWindow *self,
            gboolean         locked)
{
  if (self->locked == locked)
    return;

  g_debug ("The screen is %s", locked ? "locked" : "unlocked");
  self->locked = locked;
  adw_header_bar_set_show_start_title_buttons (self->header_bar, !locked);
  adw_header_bar_set_show_end_title_buttons (self->header_bar, !locked);
}


static void
on_screen_saver_changed (GDBusConnection *connection,
                         const char      *sender_name,
                         const char      *object_path,
                         const char      *interface_name,
                         const char      *signal_name,
                         GVariant        *parameters,
                         gpointer         user_data)
{
  gboolean active;

  g_variant_get (parameters, "(b)", &active);
  set_locked (CALLS_CALL_WINDOW (user_data), active);
}


static void
on_screen_saver_active (GObject      *source,
                        GAsyncResult *res,
                        gpointer      user_data)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GVariant) reply = g_dbus_connection_call_finish (G_DBUS_CONNECTION (source), res, &error);
  gboolean active;

  if (!reply) {
    if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
      g_debug ("Could not ask whether the screen is locked: %s", error->message);
    return;
  }

  g_variant_get (reply, "(b)", &active);
  set_locked (CALLS_CALL_WINDOW (user_data), active);
}


static void
on_screen_saver_appeared (GDBusConnection *connection,
                          const char      *name,
                          const char      *name_owner,
                          gpointer         user_data)
{
  CallsCallWindow *self = CALLS_CALL_WINDOW (user_data);

  g_dbus_connection_call (connection, name, "/org/gnome/ScreenSaver",
                          "org.gnome.ScreenSaver", "GetActive", NULL, G_VARIANT_TYPE ("(b)"),
                          G_DBUS_CALL_FLAGS_NO_AUTO_START, -1, self->cancellable,
                          on_screen_saver_active, self);
}


static void
on_bus (GObject      *source,
        GAsyncResult *res,
        gpointer      user_data)
{
  g_autoptr (GError) error = NULL;
  GDBusConnection *bus = g_bus_get_finish (res, &error);
  CallsCallWindow *self;

  if (!bus) {
    if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
      g_debug ("No session bus: %s", error->message);
    return;
  }

  self = CALLS_CALL_WINDOW (user_data);
  self->bus = bus;
  self->screen_saver_id =
    g_dbus_connection_signal_subscribe (bus, NULL, "org.gnome.ScreenSaver",
                                        "ActiveChanged", "/org/gnome/ScreenSaver", NULL,
                                        G_DBUS_SIGNAL_FLAGS_NONE,
                                        on_screen_saver_changed, self, NULL);
  for (guint i = 0; i < G_N_ELEMENTS (screen_savers); i++)
    self->screen_saver_watch[i] =
      g_bus_watch_name_on_connection (bus, screen_savers[i], G_BUS_NAME_WATCHER_FLAGS_NONE,
                                      on_screen_saver_appeared, NULL, self, NULL);
}


/* A call whose window is gone could not be hung up any more, so it stays as long as there is a call:
 * minimized, which on a phone leaves it in the overview */
static gboolean
close_request (GtkWindow *window)
{
  CallsCallWindow *self = CALLS_CALL_WINDOW (window);
  guint n = g_list_model_get_n_items (G_LIST_MODEL (self->displays));

  for (guint i = 0; i < n; i++) {
    g_autoptr (CuiCallDisplay) display = g_list_model_get_item (G_LIST_MODEL (self->displays), i);

    if (cui_call_get_state (cui_call_display_get_call (display)) != CUI_CALL_STATE_DISCONNECTED) {
      if (!self->locked)
        gtk_window_minimize (window);
      return GDK_EVENT_STOP;
    }
  }

  return GTK_WINDOW_CLASS (calls_call_window_parent_class)->close_request (window);
}


static void
constructed (GObject *object)
{
  CallsCallWindow *self = CALLS_CALL_WINDOW (object);

  update_visibility (self);

  G_OBJECT_CLASS (calls_call_window_parent_class)->constructed (object);
}


static void
calls_call_window_init (CallsCallWindow *self)
{
  g_autoptr (GList) calls = NULL;
  GList *c;

  gtk_widget_init_template (GTK_WIDGET (self));

  self->displays = g_list_store_new (CUI_TYPE_CALL_DISPLAY);

  g_signal_connect_object (calls_manager_get_default (),
                           "message",
                           G_CALLBACK (on_message),
                           self,
                           G_CONNECT_SWAPPED);

  g_signal_connect_object (calls_manager_get_default (),
                           "ui-call-added",
                           G_CALLBACK (add_call),
                           self,
                           G_CONNECT_SWAPPED);

  g_signal_connect_object (calls_manager_get_default (),
                           "ui-call-removed",
                           G_CALLBACK (remove_call),
                           self,
                           G_CONNECT_SWAPPED);

  self->cancellable = g_cancellable_new ();
  g_bus_get (G_BUS_TYPE_SESSION, self->cancellable, on_bus, self);

  calls = calls_manager_get_calls (calls_manager_get_default ());
  for (c = calls; c != NULL; c = c->next) {
    add_call (self, c->data);
  }
}


static void
map (GtkWidget *widget)
{
  GTK_WIDGET_CLASS (calls_call_window_parent_class)->map (widget);

  /* GDK takes an application ID only for a toplevel the compositor knows, and forgets it when the
   * window is hidden. This is still before the first frame, with which the window appears */
#ifdef GDK_WINDOWING_WAYLAND
  {
    GdkSurface *surface = gtk_native_get_surface (GTK_NATIVE (widget));

    if (GDK_IS_WAYLAND_TOPLEVEL (surface))
      gdk_wayland_toplevel_set_application_id (GDK_TOPLEVEL (surface), CALL_WINDOW_APP_ID);
  }
#endif
}


static void
dispose (GObject *object)
{
  CallsCallWindow *self = CALLS_CALL_WINDOW (object);

  g_cancellable_cancel (self->cancellable);
  g_clear_object (&self->cancellable);
  if (self->screen_saver_id) {
    g_dbus_connection_signal_unsubscribe (self->bus, self->screen_saver_id);
    self->screen_saver_id = 0;
  }
  for (guint i = 0; i < G_N_ELEMENTS (screen_savers); i++)
    g_clear_handle_id (&self->screen_saver_watch[i], g_bus_unwatch_name);
  g_clear_object (&self->bus);

  if (self->displays)
    remove_calls (self);

  g_clear_object (&self->displays);

  G_OBJECT_CLASS (calls_call_window_parent_class)->dispose (object);
}


static void
calls_call_window_class_init (CallsCallWindowClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);
  GtkWindowClass *window_class = GTK_WINDOW_CLASS (klass);

  window_class->close_request = close_request;

  object_class->constructed = constructed;
  object_class->dispose = dispose;

  widget_class->map = map;

  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/Calls/ui/call-window.ui");
  gtk_widget_class_bind_template_child (widget_class, CallsCallWindow, header_bar);
  gtk_widget_class_bind_template_child (widget_class, CallsCallWindow, call_stack);
  gtk_widget_class_bind_template_child (widget_class, CallsCallWindow, other_calls);
}


CallsCallWindow *
calls_call_window_new (GtkApplication *application)
{
  return g_object_new (CALLS_TYPE_CALL_WINDOW,
                       "application", application,
                       NULL);
}
