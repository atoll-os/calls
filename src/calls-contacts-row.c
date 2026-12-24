/* -*- mode: c; c-basic-offset: 2; indent-tabs-mode: nil; -*- */
/* calls-contacts-row.c
 *
 * Copyright 2020 Purism SPC
 *
 * Author(s):
 *   Mohammed Sadiq <sadiq@sadiqpk.org>
 *   Julian Sparber <julian@sparber.net>
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <adwaita.h>
#include <folks/folks.h>
#include <glib/gi18n.h>

#include "calls-contact.h"
#include "calls-contacts-row.h"
#include "calls-contacts-provider.h"
#include "calls-util.h"

/**
 * SECTION:calls-contacts-row
 * @short_description: A contact in the list
 * @Title: CallsContactsRow
 *
 * The list view uses a row again for other contacts, so everything that belongs to a contact is set in
 * calls_contacts_row_set_item (). The button calls the only number; with more of them it shows the
 * contact ("contacts.show"), where each number has a button of its own.
 */

struct _CallsContactsRow {
  AdwBin           parent_instance;

  AdwAvatar       *avatar;
  GtkLabel        *name;
  GtkLabel        *number;
  GtkButton       *call;

  FolksIndividual *item;
  GBindingGroup   *bindings;
  GSignalGroup    *signals;
  GCancellable    *loading;
};

G_DEFINE_TYPE (CallsContactsRow, calls_contacts_row, ADW_TYPE_BIN)


/**
 * calls_contacts_row_get_number:
 * @phone: A phone number of a contact
 *
 * Folks keeps the "+" of a number only where it is the first character, so
 * invisible characters go before it gets to see the number.
 *
 * Returns: (transfer full) (nullable): The number to show and to dial
 */
char *
calls_contacts_row_get_number (FolksPhoneFieldDetails *phone)
{
  const char *value = folks_abstract_field_details_get_value (FOLKS_ABSTRACT_FIELD_DETAILS (phone));
  g_autofree char *clean = NULL;
  g_autoptr (FolksPhoneFieldDetails) cleaned = NULL;

  if (!value)
    return NULL;

  clean = calls_number_clean (value);
  cleaned = folks_phone_field_details_new (clean, NULL);

  return folks_phone_field_details_get_normalised (cleaned);
}

/**
 * calls_contacts_row_get_avatar:
 * @individual: (nullable): A contact
 *
 * Loads the picture in its full size, and waits for it.
 *
 * Returns: (transfer full) (nullable): The picture of @individual
 */
GdkPaintable *
calls_contacts_row_get_avatar (FolksIndividual *individual)
{
  GLoadableIcon *icon = individual ? folks_avatar_details_get_avatar (FOLKS_AVATAR_DETAILS (individual)) : NULL;
  g_autoptr (GError) error = NULL;
  GdkTexture *texture;

  if (!G_IS_FILE_ICON (icon))
    return NULL;

  texture = gdk_texture_new_from_file (g_file_icon_get_file (G_FILE_ICON (icon)), &error);
  if (!texture)
    g_debug ("Failed to load avatar icon: %s", error->message);

  return GDK_PAINTABLE (texture);
}


/* In a thread. The shorter side gets @size pixels: the avatar is round and shows the middle */
static void
load_small_picture (GTask        *task,
                    gpointer      unused,
                    gpointer      size,
                    GCancellable *cancellable)
{
  GFile *file = g_task_get_source_object (task);
  g_autoptr (GdkTexture) texture = NULL;
  g_autoptr (GdkTextureDownloader) downloader = NULL;
  g_autoptr (GBytes) bytes = NULL;
  g_autoptr (GError) error = NULL;
  cairo_surface_t *big, *small;
  cairo_t *cr;
  gsize stride;
  double scale;
  int width, height;

  if (g_task_return_error_if_cancelled (task))
    return;

  texture = gdk_texture_new_from_file (file, &error);
  if (!texture) {
    g_task_return_error (task, g_steal_pointer (&error));
    return;
  }

  scale = (double) GPOINTER_TO_INT (size) / MIN (gdk_texture_get_width (texture), gdk_texture_get_height (texture));
  if (scale >= 1) {
    g_task_return_pointer (task, g_steal_pointer (&texture), g_object_unref);
    return;
  }

  downloader = gdk_texture_downloader_new (texture);
  gdk_texture_downloader_set_format (downloader, GDK_MEMORY_DEFAULT);
  bytes = gdk_texture_downloader_download_bytes (downloader, &stride);
  big = cairo_image_surface_create_for_data ((guchar *) g_bytes_get_data (bytes, NULL), CAIRO_FORMAT_ARGB32,
                                             gdk_texture_get_width (texture), gdk_texture_get_height (texture),
                                             stride);

  width = ceil (gdk_texture_get_width (texture) * scale);
  height = ceil (gdk_texture_get_height (texture) * scale);
  small = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, width, height);
  cr = cairo_create (small);
  cairo_scale (cr, scale, scale);
  cairo_set_source_surface (cr, big, 0, 0);
  cairo_pattern_set_filter (cairo_get_source (cr), CAIRO_FILTER_GOOD);
  cairo_pattern_set_extend (cairo_get_source (cr), CAIRO_EXTEND_PAD);
  cairo_paint (cr);
  cairo_destroy (cr);
  cairo_surface_flush (small);
  cairo_surface_destroy (big);

  g_clear_pointer (&bytes, g_bytes_unref);
  bytes = g_bytes_new_with_free_func (cairo_image_surface_get_data (small),
                                      height * cairo_image_surface_get_stride (small),
                                      (GDestroyNotify) cairo_surface_destroy, small);
  g_task_return_pointer (task,
                         gdk_memory_texture_new (width, height, GDK_MEMORY_DEFAULT, bytes,
                                                 cairo_image_surface_get_stride (small)),
                         g_object_unref);
}


static int
get_picture_size (CallsContactsRow *self)
{
  return adw_avatar_get_size (self->avatar) * gtk_widget_get_scale_factor (GTK_WIDGET (self));
}


typedef struct {
  CallsContactsRow *row;        /* weak */
  GLoadableIcon    *icon;
  int               size;
} SmallPicture;


static void
on_small_picture (GObject      *file,
                  GAsyncResult *result,
                  gpointer      user_data)
{
  SmallPicture *picture = user_data;
  g_autoptr (GError) error = NULL;
  g_autoptr (GdkTexture) texture = g_task_propagate_pointer (G_TASK (result), &error);

  if (texture) {
    g_object_set_data_full (G_OBJECT (picture->icon), "calls-small-picture", g_object_ref (texture), g_object_unref);
    g_object_set_data (G_OBJECT (picture->icon), "calls-small-picture-size", GINT_TO_POINTER (picture->size));
    /* it is cancelled when the row is for somebody else by now */
    if (picture->row)
      adw_avatar_set_custom_image (picture->row->avatar, GDK_PAINTABLE (texture));
  } else if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CANCELLED)) {
    g_debug ("Failed to load avatar icon: %s", error->message);
  }

  g_clear_weak_pointer (&picture->row);
  g_object_unref (picture->icon);
  g_free (picture);
}


/* A photo is as big as the camera made it, and to load one takes longer than a frame. So the list loads
 * them in a thread, shows the initials until then, and keeps a small copy. That belongs to the icon, of which
 * Folks makes a new one for a new photo */
static void
update_avatar (CallsContactsRow *self)
{
  GLoadableIcon *icon = self->item ? folks_avatar_details_get_avatar (FOLKS_AVATAR_DETAILS (self->item)) : NULL;
  int size = get_picture_size (self);
  g_autoptr (GTask) task = NULL;
  SmallPicture *picture;

  g_cancellable_cancel (self->loading);
  g_clear_object (&self->loading);

  if (!G_IS_FILE_ICON (icon)) {
    adw_avatar_set_custom_image (self->avatar, NULL);
    return;
  }

  if (GPOINTER_TO_INT (g_object_get_data (G_OBJECT (icon), "calls-small-picture-size")) == size) {
    adw_avatar_set_custom_image (self->avatar, g_object_get_data (G_OBJECT (icon), "calls-small-picture"));
    return;
  }

  adw_avatar_set_custom_image (self->avatar, NULL);
  picture = g_new0 (SmallPicture, 1);
  g_set_weak_pointer (&picture->row, self);
  picture->icon = g_object_ref (icon);
  picture->size = size;

  self->loading = g_cancellable_new ();
  task = g_task_new (g_file_icon_get_file (G_FILE_ICON (icon)), self->loading, on_small_picture, picture);
  g_task_set_task_data (task, GINT_TO_POINTER (size), NULL);
  g_task_run_in_thread (task, load_small_picture);
}


static void
update_numbers (CallsContactsRow *self)
{
  g_autoptr (GPtrArray) numbers = NULL;

  /* the action first: a target of another type does not fit the old one */
  gtk_actionable_set_action_name (GTK_ACTIONABLE (self->call), NULL);
  if (!self->item)
    return;

  numbers = calls_contact_get_numbers (self->item);
  gtk_widget_set_visible (GTK_WIDGET (self->call), numbers->len > 0);

  if (numbers->len == 1) {
    CallsContactNumber *number = g_ptr_array_index (numbers, 0);
    g_autofree char *isolated = calls_number_isolate (number->number);

    gtk_label_set_label (self->number, isolated);
    gtk_widget_set_tooltip_text (GTK_WIDGET (self->call), _("Call"));
    gtk_actionable_set_action_target (GTK_ACTIONABLE (self->call), "s", number->number);
    gtk_actionable_set_action_name (GTK_ACTIONABLE (self->call), "app.dial");
  } else {
    g_autofree char *count = g_strdup_printf (ngettext ("%u number", "%u numbers", numbers->len), numbers->len);

    gtk_label_set_label (self->number, count);
    gtk_widget_set_tooltip_text (GTK_WIDGET (self->call), _("Choose a Number to Call"));
    gtk_actionable_set_action_target (GTK_ACTIONABLE (self->call), "s", folks_individual_get_id (self->item));
    gtk_actionable_set_action_name (GTK_ACTIONABLE (self->call), "contacts.show");
  }
}


static void
calls_contacts_row_dispose (GObject *object)
{
  CallsContactsRow *self = CALLS_CONTACTS_ROW (object);

  g_cancellable_cancel (self->loading);
  g_clear_object (&self->loading);
  g_clear_object (&self->bindings);
  g_clear_object (&self->signals);
  g_clear_object (&self->item);

  G_OBJECT_CLASS (calls_contacts_row_parent_class)->dispose (object);
}


static void
calls_contacts_row_class_init (CallsContactsRowClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->dispose = calls_contacts_row_dispose;

  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/Calls/ui/contacts-row.ui");
  gtk_widget_class_bind_template_child (widget_class, CallsContactsRow, avatar);
  gtk_widget_class_bind_template_child (widget_class, CallsContactsRow, name);
  gtk_widget_class_bind_template_child (widget_class, CallsContactsRow, number);
  gtk_widget_class_bind_template_child (widget_class, CallsContactsRow, call);
}


static void
calls_contacts_row_init (CallsContactsRow *self)
{
  gtk_widget_init_template (GTK_WIDGET (self));
  calls_widget_only_tap (GTK_WIDGET (self));

  self->bindings = g_binding_group_new ();
  g_binding_group_bind_full (self->bindings, "display-name", self->name, "label", G_BINDING_SYNC_CREATE,
                             calls_number_isolate_binding, NULL, NULL, NULL);
  g_binding_group_bind (self->bindings, "display-name", self->avatar, "text", G_BINDING_SYNC_CREATE);

  self->signals = g_signal_group_new (FOLKS_TYPE_INDIVIDUAL);
  g_signal_group_connect_swapped (self->signals, "notify::phone-numbers", G_CALLBACK (update_numbers), self);
  g_signal_group_connect_swapped (self->signals, "notify::avatar", G_CALLBACK (update_avatar), self);
  g_signal_connect (self, "notify::scale-factor", G_CALLBACK (update_avatar), NULL);
}


GtkWidget *
calls_contacts_row_new (void)
{
  return g_object_new (CALLS_TYPE_CONTACTS_ROW, NULL);
}


/* @item: (nullable): NULL when the list view has no use for the row */
void
calls_contacts_row_set_item (CallsContactsRow *self,
                             FolksIndividual  *item)
{
  g_return_if_fail (CALLS_IS_CONTACTS_ROW (self));
  g_return_if_fail (!item || FOLKS_IS_INDIVIDUAL (item));

  if (!g_set_object (&self->item, item))
    return;

  g_binding_group_set_source (self->bindings, item);
  g_signal_group_set_target (self->signals, item);
  update_numbers (self);
  update_avatar (self);
}


FolksIndividual *
calls_contacts_row_get_item (CallsContactsRow *self)
{
  g_return_val_if_fail (CALLS_IS_CONTACTS_ROW (self), NULL);

  return self->item;
}
