/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-other-call-row.h"
#include "calls-util.h"

#include <adwaita.h>
#include <glib/gi18n.h>

/**
 * SECTION:calls-other-call-row
 * @short_description: A call beside the one that is shown
 * @Title: CallsOtherCallRow
 *
 * With more than one call, the call window shows one of them. The others are rows above it; a click
 * goes to that call.
 */

struct _CallsOtherCallRow {
  GtkButton  parent_instance;

  CuiCall   *call;

  AdwAvatar *avatar;
  GtkLabel  *name;
  GtkLabel  *status;
  GtkLabel  *action;
};

G_DEFINE_TYPE (CallsOtherCallRow, calls_other_call_row, GTK_TYPE_BUTTON)


static void
update (CallsOtherCallRow *self)
{
  const char *name = cui_call_get_display_name (self->call);
  const char *id = cui_call_get_id (self->call);
  CuiCallState state = cui_call_get_state (self->call);
  gboolean has_name = name && *name;
  g_autofree char *isolated = NULL;

  if (!has_name) {
    isolated = id && *id ? calls_number_isolate (id) : NULL;
    name = id && *id ? id : _("Unknown");
  }

  gtk_label_set_label (self->name, isolated ? isolated : name);
  adw_avatar_set_text (self->avatar, name);
  adw_avatar_set_show_initials (self->avatar, has_name);
  gtk_label_set_label (self->status, cui_call_state_to_string (state));
  gtk_label_set_label (self->action,
                       state == CUI_CALL_STATE_HELD && cui_call_get_can_hold (self->call) ?
                       /* Translators: button that puts the current call on hold and goes on with this one */
                       _("Switch") :
                       /* Translators: button that shows this call */
                       _("Show"));
  gtk_widget_set_sensitive (GTK_WIDGET (self), state != CUI_CALL_STATE_DISCONNECTED);
}


static void
dispose (GObject *object)
{
  CallsOtherCallRow *self = CALLS_OTHER_CALL_ROW (object);

  g_clear_object (&self->call);

  G_OBJECT_CLASS (calls_other_call_row_parent_class)->dispose (object);
}


static void
calls_other_call_row_class_init (CallsOtherCallRowClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->dispose = dispose;

  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/Calls/ui/other-call-row.ui");
  gtk_widget_class_bind_template_child (widget_class, CallsOtherCallRow, avatar);
  gtk_widget_class_bind_template_child (widget_class, CallsOtherCallRow, name);
  gtk_widget_class_bind_template_child (widget_class, CallsOtherCallRow, status);
  gtk_widget_class_bind_template_child (widget_class, CallsOtherCallRow, action);
}


static void
calls_other_call_row_init (CallsOtherCallRow *self)
{
  gtk_widget_init_template (GTK_WIDGET (self));
}


CallsOtherCallRow *
calls_other_call_row_new (CuiCall *call)
{
  CallsOtherCallRow *self = g_object_new (CALLS_TYPE_OTHER_CALL_ROW, NULL);

  self->call = g_object_ref (call);
  g_signal_connect_object (call, "notify::state", G_CALLBACK (update), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (call, "notify::display-name", G_CALLBACK (update), self, G_CONNECT_SWAPPED);
  g_object_bind_property (call, "avatar-icon", self->avatar, "custom-image", G_BINDING_SYNC_CREATE);
  update (self);

  return self;
}


CuiCall *
calls_other_call_row_get_call (CallsOtherCallRow *self)
{
  g_return_val_if_fail (CALLS_IS_OTHER_CALL_ROW (self), NULL);

  return self->call;
}
