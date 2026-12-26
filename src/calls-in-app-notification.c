/*
 * Copyright (C) 2020 Purism SPC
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
 * Author: Julian Sparber <julian@sparber.net>
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 */

#include "calls-in-app-notification.h"

#include <glib/gi18n.h>

#define DEFAULT_TIMEOUT_SECONDS 5
/* What a toast has next to its text: margins, padding and the button that closes it */
#define TOAST_EXTRA_WIDTH 110
/* The same with a second button */
#define TOAST_UNDO_EXTRA_WIDTH 160


/* A toast does not ask how high its title is at the width that it gets */
static void
on_title_mapped (GtkWidget *title,
                 GtkWidget *overlay)
{
  int height;

  gtk_widget_measure (title, GTK_ORIENTATION_VERTICAL,
                      MAX (gtk_widget_get_width (overlay) - TOAST_EXTRA_WIDTH, 1), NULL, &height, NULL, NULL);
  gtk_widget_set_size_request (title, -1, height);
}


void
calls_in_app_notification_show (AdwToastOverlay *overlay, const gchar *message)
{
  AdwToast* toast;
  GtkWidget *label;

  g_return_if_fail (ADW_IS_TOAST_OVERLAY (overlay));

  /* The label of a toast has one line, and a phone cuts most messages. Never markup: a message can hold a
   * contact's name or the text of a tel: link */
  label = g_object_new (GTK_TYPE_LABEL,
                        "label", message,
                        "wrap", TRUE,
                        "wrap-mode", PANGO_WRAP_WORD_CHAR,
                        "natural-wrap-mode", GTK_NATURAL_WRAP_NONE,
                        "lines", 5,
                        "ellipsize", PANGO_ELLIPSIZE_END,
                        "xalign", 0.0,
                        "css-classes", (const char *[]) { "heading", NULL },
                        NULL);
  g_signal_connect_object (label, "map", G_CALLBACK (on_title_mapped), overlay, 0);
  toast = g_object_new (ADW_TYPE_TOAST, "custom-title", label, NULL);
  adw_toast_set_timeout (toast, DEFAULT_TIMEOUT_SECONDS);
  adw_toast_overlay_add_toast (overlay, toast);
}


static int
get_bold_width (GtkWidget  *widget,
                const char *text)
{
  g_autoptr (PangoLayout) layout = gtk_widget_create_pango_layout (widget, text);
  g_autoptr (PangoAttrList) attributes = pango_attr_list_new ();
  int width;

  pango_attr_list_insert (attributes, pango_attr_weight_new (PANGO_WEIGHT_BOLD));
  pango_layout_set_attributes (layout, attributes);
  pango_layout_get_pixel_size (layout, &width, NULL);

  return width;
}


/* The title for a toast in @parent that also has "Undo": @title, or only @word when a phone has no room for
 * both of them */
const char *
calls_in_app_notification_get_title (GtkWidget  *parent,
                                     const char *title,
                                     const char *word)
{
  int width = get_bold_width (parent, title) + get_bold_width (parent, _("Undo")) + TOAST_UNDO_EXTRA_WIDTH;

  return width <= gtk_widget_get_width (parent) ? title : word;
}
