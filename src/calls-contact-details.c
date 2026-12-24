/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-blocklist.h"
#include "calls-contact.h"
#include "calls-contact-details.h"
#include "calls-contacts-row.h"
#include "calls-manager.h"
#include "calls-util.h"

#include <glib/gi18n.h>

/**
 * SECTION:calls-contact-details
 * @short_description: A contact and its numbers
 * @Title: CallsContactDetails
 *
 * Every number has a button that calls it and one that writes to it. A sheet on a phone.
 */

struct _CallsContactDetails {
  AdwDialog        parent_instance;

  AdwAvatar       *avatar;
  GtkLabel        *name;
  GtkListBox      *numbers;
  GtkButton       *open;
  GtkButton       *block;

  FolksIndividual *individual;
  gboolean         all_blocked;
};

G_DEFINE_TYPE (CallsContactDetails, calls_contact_details, ADW_TYPE_DIALOG)


static void
on_open_clicked (CallsContactDetails *self)
{
  calls_contacts_provider_show_contact (calls_manager_get_contacts_provider (calls_manager_get_default ()),
                                        folks_individual_get_id (self->individual));
  adw_dialog_close (ADW_DIALOG (self));
}


/* All numbers at once: who does not want a caller wants none of them */
static void
on_block_clicked (CallsContactDetails *self)
{
  g_autoptr (GPtrArray) numbers = calls_contact_get_numbers (self->individual);
  g_autoptr (GStrvBuilder) builder = g_strv_builder_new ();
  g_auto (GStrv) strv = NULL;

  for (guint i = 0; i < numbers->len; i++) {
    CallsContactNumber *number = g_ptr_array_index (numbers, i);

    g_strv_builder_add (builder, number->number);
  }
  strv = g_strv_builder_end (builder);

  gtk_widget_activate_action (GTK_WIDGET (self), self->all_blocked ? "win.unblock" : "win.block", "^as", strv);
  adw_dialog_close (ADW_DIALOG (self));
}


static void
on_message_clicked (CallsContactDetails *self,
                    GtkButton           *button)
{
  calls_write_message (GTK_WIDGET (self), g_object_get_data (G_OBJECT (button), "number"));
  adw_dialog_close (ADW_DIALOG (self));
}


static GtkWidget *
new_button (const char *icon_name,
            const char *action,
            const char *number)
{
  GtkWidget *button = gtk_button_new_from_icon_name (icon_name);
  g_autofree char *isolated = calls_number_isolate (number);
  g_autofree char *name = g_strdup_printf ("%s %s", action, isolated);

  gtk_widget_set_tooltip_text (button, action);
  /* the same button is in every row */
  gtk_accessible_update_property (GTK_ACCESSIBLE (button), GTK_ACCESSIBLE_PROPERTY_LABEL, name, -1);
  gtk_widget_set_size_request (button, 48, 48);
  gtk_widget_set_valign (button, GTK_ALIGN_CENTER);
  gtk_widget_add_css_class (button, "circular");

  return button;
}


static void
add_number (CallsContactDetails *self,
            CallsContactNumber  *number)
{
  GtkWidget *row = gtk_list_box_row_new ();
  GtkWidget *content = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
  GtkWidget *labels = gtk_box_new (GTK_ORIENTATION_VERTICAL, 3);
  GtkWidget *label = gtk_label_new (number->number);
  GtkWidget *call = new_button ("call-start-symbolic", _("Call"), number->number);

  gtk_widget_set_hexpand (labels, TRUE);
  gtk_widget_set_valign (labels, GTK_ALIGN_CENTER);
  if (number->type || calls_blocklist_contains (number->number)) {
    GtkWidget *type = gtk_label_new (number->type);

    if (calls_blocklist_contains (number->number)) {
      /* Translators: what kind of number it is, and that it is blocked: "Mobile · Blocked" */
      g_autofree char *blocked = number->type ? g_strdup_printf (_("%s · Blocked"), number->type) : g_strdup (_("Blocked"));

      gtk_label_set_label (GTK_LABEL (type), blocked);
    }

    gtk_label_set_xalign (GTK_LABEL (type), 0);
    gtk_label_set_ellipsize (GTK_LABEL (type), PANGO_ELLIPSIZE_END);
    gtk_widget_add_css_class (type, "caption");
    gtk_widget_add_css_class (type, "dim-label");
    gtk_box_append (GTK_BOX (labels), type);
  }

  /* This one can be selected and copied: no invisible marks in it. With a direction of its own its start
   * is always at the left */
  gtk_widget_set_halign (label, gtk_widget_get_direction (labels) == GTK_TEXT_DIR_RTL ? GTK_ALIGN_END : GTK_ALIGN_START);
  gtk_widget_set_direction (label, GTK_TEXT_DIR_LTR);
  gtk_label_set_selectable (GTK_LABEL (label), TRUE);
  gtk_label_set_wrap (GTK_LABEL (label), TRUE);
  gtk_label_set_wrap_mode (GTK_LABEL (label), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_widget_set_can_focus (label, FALSE);
  gtk_widget_add_css_class (label, "numeric");
  gtk_box_append (GTK_BOX (labels), label);
  gtk_box_append (GTK_BOX (content), labels);

  if (calls_can_write_message ()) {
    GtkWidget *message = new_button ("chat-message-new-symbolic", _("Message"), number->number);

    gtk_widget_add_css_class (message, "flat");
    g_object_set_data_full (G_OBJECT (message), "number", g_strdup (number->number), g_free);
    g_signal_connect_object (message, "clicked", G_CALLBACK (on_message_clicked), self, G_CONNECT_SWAPPED);
    gtk_box_append (GTK_BOX (content), message);
  }

  gtk_widget_add_css_class (call, "suggested-action");
  gtk_actionable_set_action_target (GTK_ACTIONABLE (call), "s", number->number);
  gtk_actionable_set_action_name (GTK_ACTIONABLE (call), "app.dial");
  calls_widget_only_tap (call);
  g_signal_connect_object (call, "clicked", G_CALLBACK (adw_dialog_close), self,
                           G_CONNECT_SWAPPED | G_CONNECT_AFTER);
  gtk_box_append (GTK_BOX (content), call);

  gtk_widget_add_css_class (content, "contact-number");
  gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (row), FALSE);
  gtk_widget_set_focusable (row, FALSE);
  gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (row), content);
  gtk_list_box_append (self->numbers, row);
}


static void
update_numbers (CallsContactDetails *self)
{
  g_autoptr (GPtrArray) numbers = calls_contact_get_numbers (self->individual);

  guint n_blocked = 0, n_free = 0;

  gtk_list_box_remove_all (self->numbers);
  for (guint i = 0; i < numbers->len; i++) {
    CallsContactNumber *number = g_ptr_array_index (numbers, i);

    add_number (self, number);
    if (calls_blocklist_contains (number->number))
      n_blocked++;
    else if (calls_blocklist_can_block (number->number))
      n_free++;
  }

  self->all_blocked = n_blocked > 0 && n_free == 0;
  gtk_button_set_label (self->block, self->all_blocked ? _("Unblock") : _("Block"));
  gtk_widget_set_visible (GTK_WIDGET (self->block), n_blocked + n_free > 0);
  gtk_widget_set_visible (GTK_WIDGET (self->numbers), numbers->len > 0);
}


static void
calls_contact_details_dispose (GObject *object)
{
  CallsContactDetails *self = CALLS_CONTACT_DETAILS (object);

  g_clear_object (&self->individual);

  G_OBJECT_CLASS (calls_contact_details_parent_class)->dispose (object);
}


static void
calls_contact_details_class_init (CallsContactDetailsClass *klass)
{
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  G_OBJECT_CLASS (klass)->dispose = calls_contact_details_dispose;

  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/Calls/ui/contact-details.ui");
  gtk_widget_class_bind_template_child (widget_class, CallsContactDetails, avatar);
  gtk_widget_class_bind_template_child (widget_class, CallsContactDetails, name);
  gtk_widget_class_bind_template_child (widget_class, CallsContactDetails, numbers);
  gtk_widget_class_bind_template_child (widget_class, CallsContactDetails, open);
  gtk_widget_class_bind_template_child (widget_class, CallsContactDetails, block);
  gtk_widget_class_bind_template_callback (widget_class, on_open_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_block_clicked);
}


static void
calls_contact_details_init (CallsContactDetails *self)
{
  gtk_widget_init_template (GTK_WIDGET (self));
}


AdwDialog *
calls_contact_details_new (FolksIndividual *individual)
{
  CallsContactDetails *self;
  g_autoptr (GdkPaintable) picture = NULL;

  g_return_val_if_fail (FOLKS_IS_INDIVIDUAL (individual), NULL);

  self = g_object_new (CALLS_TYPE_CONTACT_DETAILS, NULL);
  self->individual = g_object_ref (individual);
  picture = calls_contacts_row_get_avatar (individual);
  adw_avatar_set_custom_image (self->avatar, picture);

  g_object_bind_property_full (individual, "display-name", self->name, "label", G_BINDING_SYNC_CREATE,
                               calls_number_isolate_binding, NULL, NULL, NULL);
  g_object_bind_property (individual, "display-name", self->avatar, "text", G_BINDING_SYNC_CREATE);
  g_object_bind_property (calls_manager_get_contacts_provider (calls_manager_get_default ()), "can-show-contacts",
                          self->open, "visible", G_BINDING_SYNC_CREATE);
  g_signal_connect_object (individual, "notify::phone-numbers", G_CALLBACK (update_numbers), self, G_CONNECT_SWAPPED);
  update_numbers (self);

  return ADW_DIALOG (self);
}
