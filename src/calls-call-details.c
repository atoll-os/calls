/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-config.h"

#include "calls-avatar.h"
#include "calls-best-match.h"
#include "calls-blocklist.h"
#include "calls-call-details.h"
#include "calls-manager.h"
#include "calls-util.h"

#include <call-ui.h>
#include <glib/gi18n.h>

/*
 * CallsCallDetails:
 *
 * The calls behind one row of the history, each with its time and duration. A sheet on a phone.
 */

struct _CallsCallDetails {
  AdwDialog         parent_instance;

  AdwAvatar        *avatar;
  GtkLabel         *name;
  GtkLabel         *number;
  GtkButton        *call;
  GtkWidget        *message;
  GtkWidget        *copy;
  GtkWidget        *add_contact;
  GtkWidget        *block;
  AdwButtonContent *block_content;
  GtkListBox       *calls;

  CallsBestMatch   *contact;
  char             *target;
};

G_DEFINE_TYPE (CallsCallDetails, calls_call_details, ADW_TYPE_DIALOG)

enum {
  DELETE,
  N_SIGNALS
};
static guint signals[N_SIGNALS];


static void
on_message_clicked (CallsCallDetails *self)
{
  calls_write_message (GTK_WIDGET (self), self->target);
  adw_dialog_close (ADW_DIALOG (self));
}


static void
on_copy_clicked (CallsCallDetails *self)
{
  gtk_widget_activate_action (GTK_WIDGET (self), "app.copy-number", "s", self->target);
  adw_dialog_close (ADW_DIALOG (self));
}


static void
on_add_contact_clicked (CallsCallDetails *self)
{
  calls_contacts_provider_add_new_contact (calls_manager_get_contacts_provider (calls_manager_get_default ()),
                                           self->target);
  adw_dialog_close (ADW_DIALOG (self));
}


static void
on_block_clicked (CallsCallDetails *self)
{
  const char *numbers[] = { self->target, NULL };

  gtk_widget_activate_action (GTK_WIDGET (self),
                              calls_blocklist_contains (self->target) ? "win.unblock" : "win.block",
                              "^as", numbers);
  adw_dialog_close (ADW_DIALOG (self));
}


static void
on_delete_clicked (CallsCallDetails *self,
                   GtkButton        *button)
{
  GtkWidget *row = gtk_widget_get_ancestor (GTK_WIDGET (button), GTK_TYPE_LIST_BOX_ROW);
  CallsCallRecord *record = g_object_get_data (G_OBJECT (row), "record");

  g_signal_emit (self, signals[DELETE], 0, record);

  gtk_list_box_remove (self->calls, row);
  if (!gtk_list_box_get_row_at_index (self->calls, 0))
    adw_dialog_close (ADW_DIALOG (self));
}


static void
add_record (CallsCallDetails *self,
            CallsCallRecord  *record)
{
  CallsCallKind kind = calls_call_record_get_kind (record);
  GTimeSpan duration = calls_call_record_get_duration (record);
  g_autoptr (GDateTime) time = calls_call_record_dup_time (record);
  g_autofree char *when = g_date_time_format (time, "%R");
  GtkWidget *row = adw_action_row_new ();
  GtkWidget *icon = gtk_image_new_from_icon_name (calls_call_kind_get_icon_name (kind));
  GtkWidget *delete = gtk_button_new_from_icon_name ("user-trash-symbolic");

  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (row), calls_call_kind_to_string (kind));
  if (duration > 0) {
    g_autofree char *length = cui_call_format_duration (duration / (double) G_TIME_SPAN_SECOND);
    /* Translators: when a call in the history was, and how long it took: "11:58 · 02:14" */
    g_autofree char *subtitle = g_strdup_printf (_("%s · %s"), when, length);

    adw_action_row_set_subtitle (ADW_ACTION_ROW (row), subtitle);
  } else {
    adw_action_row_set_subtitle (ADW_ACTION_ROW (row), when);
  }

  gtk_widget_add_css_class (icon, "kind");
  gtk_accessible_update_state (GTK_ACCESSIBLE (icon), GTK_ACCESSIBLE_STATE_HIDDEN, TRUE, -1);
  if (kind == CALLS_CALL_KIND_MISSED)
    gtk_widget_add_css_class (row, "missed");
  adw_action_row_add_prefix (ADW_ACTION_ROW (row), icon);

  gtk_widget_set_valign (delete, GTK_ALIGN_CENTER);
  gtk_widget_set_size_request (delete, 48, 48);
  gtk_widget_add_css_class (delete, "flat");
  gtk_widget_add_css_class (delete, "circular");
  gtk_widget_set_tooltip_text (delete, _("Delete Call"));
  g_signal_connect_object (delete, "clicked", G_CALLBACK (on_delete_clicked), self, G_CONNECT_SWAPPED);
  adw_action_row_add_suffix (ADW_ACTION_ROW (row), delete);

  g_object_set_data_full (G_OBJECT (row), "record", g_object_ref (record), g_object_unref);
  gtk_list_box_append (self->calls, row);
}


static void
calls_call_details_dispose (GObject *object)
{
  CallsCallDetails *self = CALLS_CALL_DETAILS (object);

  g_clear_object (&self->contact);
  g_clear_pointer (&self->target, g_free);

  G_OBJECT_CLASS (calls_call_details_parent_class)->dispose (object);
}


static void
calls_call_details_class_init (CallsCallDetailsClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = calls_call_details_dispose;

  /* The user wants to delete one call */
  signals[DELETE] =
    g_signal_new ("delete",
                  G_TYPE_FROM_CLASS (klass),
                  G_SIGNAL_RUN_LAST,
                  0, NULL, NULL, NULL,
                  G_TYPE_NONE, 1, CALLS_TYPE_CALL_RECORD);

  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/Calls/ui/call-details.ui");
  gtk_widget_class_bind_template_child (widget_class, CallsCallDetails, avatar);
  gtk_widget_class_bind_template_child (widget_class, CallsCallDetails, name);
  gtk_widget_class_bind_template_child (widget_class, CallsCallDetails, number);
  gtk_widget_class_bind_template_child (widget_class, CallsCallDetails, call);
  gtk_widget_class_bind_template_child (widget_class, CallsCallDetails, message);
  gtk_widget_class_bind_template_child (widget_class, CallsCallDetails, copy);
  gtk_widget_class_bind_template_child (widget_class, CallsCallDetails, add_contact);
  gtk_widget_class_bind_template_child (widget_class, CallsCallDetails, block);
  gtk_widget_class_bind_template_child (widget_class, CallsCallDetails, block_content);
  gtk_widget_class_bind_template_callback (widget_class, on_block_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_message_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_copy_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_add_contact_clicked);
  gtk_widget_class_bind_template_child (widget_class, CallsCallDetails, calls);
}


static void
calls_call_details_init (CallsCallDetails *self)
{
  gtk_widget_init_template (GTK_WIDGET (self));
  calls_widget_only_tap (GTK_WIDGET (self->call));
}


static void
update_avatar (CallsCallDetails *self)
{
  calls_avatar_set_icon (self->avatar, calls_best_match_get_avatar_icon (self->contact));
}


AdwDialog *
calls_call_details_new (CallsCallGroup *group)
{
  CallsCallDetails *self;
  const char *target;
  const char *protocol;

  g_return_val_if_fail (CALLS_IS_CALL_GROUP (group), NULL);

  self = g_object_new (CALLS_TYPE_CALL_DETAILS, NULL);
  target = calls_call_group_get_target (group);
  protocol = calls_call_group_get_protocol (group);

  self->contact =
    calls_contacts_provider_lookup_id (calls_manager_get_contacts_provider (calls_manager_get_default ()), target);
  if (self->contact) {
    g_object_bind_property_full (self->contact, "primary-info", self->name, "label", G_BINDING_SYNC_CREATE,
                                 calls_number_isolate_binding, NULL, NULL, NULL);
    g_object_bind_property (self->contact, "primary-info", self->avatar, "text", G_BINDING_SYNC_CREATE);
    g_signal_connect_object (self->contact, "notify::avatar", G_CALLBACK (update_avatar), self, G_CONNECT_SWAPPED);
    update_avatar (self);
    g_object_bind_property (self->contact, "has-individual", self->avatar, "show-initials", G_BINDING_SYNC_CREATE);
    /* without a contact the number is the name */
    g_object_bind_property (self->contact, "has-individual", self->number, "visible", G_BINDING_SYNC_CREATE);
  } else {
    gtk_label_set_label (self->name, calls_best_match_get_primary_info (NULL));
  }
  /* this one can be selected and copied: no invisible marks in it */
  gtk_widget_set_direction (GTK_WIDGET (self->number), GTK_TEXT_DIR_LTR);
  gtk_label_set_label (self->number, target ? target : "");

  if (STR_IS_NULL_OR_EMPTY (target)) {
    gtk_widget_set_visible (GTK_WIDGET (self->call), FALSE);
  } else {
    CallsContactsProvider *provider = calls_manager_get_contacts_provider (calls_manager_get_default ());
    g_autofree char *action = g_strdup_printf ("app.dial-%s", protocol ? protocol : "tel");

    gtk_actionable_set_action_target (GTK_ACTIONABLE (self->call), "(ss)", target, "");
    gtk_actionable_set_action_name (GTK_ACTIONABLE (self->call), action);
    g_signal_connect_object (self->call, "clicked", G_CALLBACK (adw_dialog_close), self,
                             G_CONNECT_SWAPPED | G_CONNECT_AFTER);

    self->target = g_strdup (target);
    gtk_widget_set_visible (self->copy, TRUE);
    gtk_widget_set_visible (self->message, g_strcmp0 (protocol, "tel") == 0 && calls_can_write_message ());
    gtk_widget_set_visible (self->add_contact,
                            !calls_best_match_has_individual (self->contact) &&
                            calls_contacts_provider_get_can_add_contacts (provider));
    if (calls_blocklist_contains (target)) {
      gtk_widget_set_visible (self->block, TRUE);
      adw_button_content_set_label (self->block_content, _("Unblock"));
    } else {
      gtk_widget_set_visible (self->block, calls_blocklist_can_block (target));
    }
  }

  for (guint i = 0; i < calls_call_group_get_n_records (group); i++)
    add_record (self, calls_call_group_get_record (group, i));

  return ADW_DIALOG (self);
}
