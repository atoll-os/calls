/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-blocklist.h"
#include "calls-call-waiting.h"
#include "calls-in-app-notification.h"
#include "calls-manager.h"
#include "calls-preferences-dialog.h"
#include "calls-settings.h"
#include "calls-util.h"

#include <glib/gi18n.h>

/**
 * SECTION:calls-preferences-dialog
 * @short_description: The preferences
 * @Title: CallsPreferencesDialog
 *
 * The blocked numbers, each with a button that lets it call again.
 */

struct _CallsPreferencesDialog {
  AdwPreferencesDialog  parent_instance;

  AdwPreferencesGroup  *numbers;
  GtkWidget            *no_numbers;
  AdwSwitchRow         *withheld;

  GPtrArray            *rows;
  AdwPreferencesGroup  *call_waiting;
};

G_DEFINE_TYPE (CallsPreferencesDialog, calls_preferences_dialog, ADW_TYPE_PREFERENCES_DIALOG)


static void
on_undo (AdwToast *toast)
{
  calls_blocklist_add (g_object_get_data (G_OBJECT (toast), "number"));
}


static void
on_unblock_clicked (CallsPreferencesDialog *self,
                    GtkButton              *button)
{
  g_autofree char *number = g_strdup (g_object_get_data (G_OBJECT (button), "number"));
  AdwToast *toast =
    adw_toast_new (calls_in_app_notification_get_title (GTK_WIDGET (self),
                                                        ngettext ("Number unblocked", "%u numbers unblocked", 1),
                                                        _("Allowed")));

  /* this removes the row and the button */
  calls_blocklist_remove (number);

  adw_toast_set_button_label (toast, _("Undo"));
  g_object_set_data_full (G_OBJECT (toast), "number", g_steal_pointer (&number), g_free);
  g_signal_connect (toast, "button-clicked", G_CALLBACK (on_undo), NULL);
  adw_preferences_dialog_add_toast (ADW_PREFERENCES_DIALOG (self), toast);
}


static void
add_number (CallsPreferencesDialog *self,
            const char             *number)
{
  CallsContactsProvider *provider = calls_manager_get_contacts_provider (calls_manager_get_default ());
  CallsBestMatch *contact = calls_contacts_provider_lookup_id (provider, number);
  GtkWidget *row = adw_action_row_new ();
  GtkWidget *unblock = gtk_button_new_with_label (_("Unblock"));
  g_autofree char *isolated = calls_number_isolate (number);
  g_autofree char *name = g_strdup_printf ("%s %s", _("Unblock"), isolated);

  adw_preferences_row_set_use_markup (ADW_PREFERENCES_ROW (row), FALSE);
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (row), isolated);
  if (contact) {
    g_object_bind_property_full (contact, "primary-info", row, "title", G_BINDING_SYNC_CREATE,
                                 calls_number_isolate_binding, NULL, NULL, NULL);
    /* the number, once there is a name for it */
    g_object_bind_property_full (contact, "secondary-info", row, "subtitle", G_BINDING_SYNC_CREATE,
                                 calls_number_isolate_binding, NULL, NULL, NULL);
    g_object_set_data_full (G_OBJECT (row), "contact", contact, g_object_unref);
  }

  gtk_widget_set_valign (unblock, GTK_ALIGN_CENTER);
  gtk_widget_set_size_request (unblock, -1, 48);
  gtk_accessible_update_property (GTK_ACCESSIBLE (unblock), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
  g_object_set_data_full (G_OBJECT (unblock), "number", g_strdup (number), g_free);
  g_signal_connect_object (unblock, "clicked", G_CALLBACK (on_unblock_clicked), self, G_CONNECT_SWAPPED);
  adw_action_row_add_suffix (ADW_ACTION_ROW (row), unblock);

  adw_preferences_group_add (self->numbers, row);
  g_ptr_array_add (self->rows, row);
}


static void
update_numbers (CallsPreferencesDialog *self)
{
  g_auto (GStrv) numbers = calls_settings_get_blocked_numbers (calls_settings_get_default ());

  for (guint i = 0; i < self->rows->len; i++)
    adw_preferences_group_remove (self->numbers, g_ptr_array_index (self->rows, i));
  g_ptr_array_set_size (self->rows, 0);

  for (int i = 0; numbers[i]; i++)
    add_number (self, numbers[i]);
  gtk_widget_set_visible (self->no_numbers, self->rows->len == 0);
}


static void
on_call_waiting_toggled (GtkWidget  *row,
                         GParamSpec *pspec,
                         gpointer    origin)
{
  /* until the network has answered */
  gtk_widget_set_sensitive (row, FALSE);
  calls_call_waiting_set_enabled (origin, adw_switch_row_get_active (ADW_SWITCH_ROW (row)));
}


static void
on_call_waiting_answered (GtkWidget        *row,
                          CallsCallWaiting *origin)
{
  CallsCallWaitingState state = calls_call_waiting_get_state (origin);
  gboolean active = state == CALLS_CALL_WAITING_STATE_ON;
  GtkWidget *self = gtk_widget_get_ancestor (row, CALLS_TYPE_PREFERENCES_DIALOG);

  if (!self || state == CALLS_CALL_WAITING_STATE_UNKNOWN)
    return;

  /* asked for the other one */
  if (gtk_widget_get_visible (row) && adw_switch_row_get_active (ADW_SWITCH_ROW (row)) != active)
    adw_preferences_dialog_add_toast (ADW_PREFERENCES_DIALOG (self), adw_toast_new (_("Could not change call waiting")));

  g_signal_handlers_block_by_func (row, on_call_waiting_toggled, origin);
  adw_switch_row_set_active (ADW_SWITCH_ROW (row), active);
  g_signal_handlers_unblock_by_func (row, on_call_waiting_toggled, origin);
  gtk_widget_set_sensitive (row, TRUE);
  gtk_widget_set_visible (row, TRUE);
  gtk_widget_set_visible (GTK_WIDGET (CALLS_PREFERENCES_DIALOG (self)->call_waiting), TRUE);
}


/* The network has the setting: a row comes when it has said what it is */
static void
add_call_waiting (CallsPreferencesDialog *self)
{
  GListModel *origins = calls_manager_get_origins (calls_manager_get_default ());
  guint n = g_list_model_get_n_items (origins);
  guint n_lines = 0;

  for (guint i = 0; i < n; i++) {
    g_autoptr (CallsOrigin) origin = g_list_model_get_item (origins, i);

    n_lines += CALLS_IS_CALL_WAITING (origin);
  }

  for (guint i = 0; i < n; i++) {
    g_autoptr (CallsOrigin) origin = g_list_model_get_item (origins, i);
    GtkWidget *row;

    if (!CALLS_IS_CALL_WAITING (origin))
      continue;

    row = adw_switch_row_new ();
    /* Translators: the service of a phone network that lets a second call in during a call */
    adw_preferences_row_set_title (ADW_PREFERENCES_ROW (row), _("Call Waiting"));
    if (n_lines > 1) {
      g_autofree char *name = calls_origin_get_name (origin);
      g_autofree char *escaped = g_markup_escape_text (name, -1);

      adw_action_row_set_subtitle (ADW_ACTION_ROW (row), escaped);
    }
    gtk_widget_set_visible (row, FALSE);
    g_object_set_data_full (G_OBJECT (row), "origin", g_object_ref (origin), g_object_unref);
    g_signal_connect (row, "notify::active", G_CALLBACK (on_call_waiting_toggled), origin);
    g_signal_connect_object (origin, "call-waiting-answered",
                             G_CALLBACK (on_call_waiting_answered), row, G_CONNECT_SWAPPED);
    adw_preferences_group_add (self->call_waiting, row);
    calls_call_waiting_query (CALLS_CALL_WAITING (origin));
  }
}


static void
calls_preferences_dialog_finalize (GObject *object)
{
  CallsPreferencesDialog *self = CALLS_PREFERENCES_DIALOG (object);

  g_ptr_array_unref (self->rows);

  G_OBJECT_CLASS (calls_preferences_dialog_parent_class)->finalize (object);
}


static void
calls_preferences_dialog_class_init (CallsPreferencesDialogClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->finalize = calls_preferences_dialog_finalize;

  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/Calls/ui/preferences-dialog.ui");
  gtk_widget_class_bind_template_child (widget_class, CallsPreferencesDialog, call_waiting);
  gtk_widget_class_bind_template_child (widget_class, CallsPreferencesDialog, numbers);
  gtk_widget_class_bind_template_child (widget_class, CallsPreferencesDialog, no_numbers);
  gtk_widget_class_bind_template_child (widget_class, CallsPreferencesDialog, withheld);
}


static void
calls_preferences_dialog_init (CallsPreferencesDialog *self)
{
  CallsSettings *settings = calls_settings_get_default ();

  self->rows = g_ptr_array_new ();
  gtk_widget_init_template (GTK_WIDGET (self));

  calls_settings_bind_block_withheld (settings, G_OBJECT (self->withheld), "active");
  g_signal_connect_object (settings, "blocked-numbers-changed",
                           G_CALLBACK (update_numbers), self, G_CONNECT_SWAPPED);
  update_numbers (self);
  add_call_waiting (self);
}


AdwDialog *
calls_preferences_dialog_new (void)
{
  return g_object_new (CALLS_TYPE_PREFERENCES_DIALOG, NULL);
}
