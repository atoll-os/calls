/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-letter-dialog.h"

#include <glib/gi18n.h>

/**
 * SECTION:calls-letter-dialog
 * @short_description: Jumps to a section of a list
 * @Title: CallsLetterDialog
 *
 * The sections as keys that are big enough for a finger, as in Atoll's Contacts. "chosen" has the
 * position of the first item of the section.
 */

struct _CallsLetterDialog {
  AdwDialog   parent_instance;

  AdwWrapBox *box;
};

G_DEFINE_TYPE (CallsLetterDialog, calls_letter_dialog, ADW_TYPE_DIALOG)

enum {
  CHOSEN,
  N_SIGNALS
};
static guint signals[N_SIGNALS];


static void
on_clicked (CallsLetterDialog *self,
            GtkButton         *button)
{
  guint position = GPOINTER_TO_UINT (g_object_get_data (G_OBJECT (button), "position"));

  adw_dialog_close (ADW_DIALOG (self));
  g_signal_emit (self, signals[CHOSEN], 0, position);
}


static void
calls_letter_dialog_class_init (CallsLetterDialogClass *klass)
{
  signals[CHOSEN] =
    g_signal_new ("chosen",
                  G_TYPE_FROM_CLASS (klass),
                  G_SIGNAL_RUN_LAST,
                  0, NULL, NULL, NULL,
                  G_TYPE_NONE, 1, G_TYPE_UINT);
}


static void
calls_letter_dialog_init (CallsLetterDialog *self)
{
  GtkWidget *box = adw_wrap_box_new ();
  GtkWidget *scrolled_window = gtk_scrolled_window_new ();
  GtkWidget *view = adw_toolbar_view_new ();

  self->box = ADW_WRAP_BOX (box);
  adw_wrap_box_set_child_spacing (self->box, 6);
  adw_wrap_box_set_line_spacing (self->box, 6);
  gtk_widget_set_margin_start (box, 12);
  gtk_widget_set_margin_end (box, 12);
  gtk_widget_set_margin_top (box, 6);
  gtk_widget_set_margin_bottom (box, 18);

  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled_window), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_propagate_natural_height (GTK_SCROLLED_WINDOW (scrolled_window), TRUE);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled_window), box);

  adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (view), adw_header_bar_new ());
  adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (view), scrolled_window);

  /* Translators: the title above the letters of the alphabet: choose one to go there in the list */
  adw_dialog_set_title (ADW_DIALOG (self), _("Jump to"));
  adw_dialog_set_content_width (ADW_DIALOG (self), 360);
  adw_dialog_set_child (ADW_DIALOG (self), view);
}


AdwDialog *
calls_letter_dialog_new (void)
{
  return g_object_new (CALLS_TYPE_LETTER_DIALOG, NULL);
}


void
calls_letter_dialog_add_section (CallsLetterDialog *self,
                                 const char        *label,
                                 guint              position)
{
  GtkWidget *button = gtk_button_new_with_label (label);

  g_return_if_fail (CALLS_IS_LETTER_DIALOG (self));

  gtk_widget_set_size_request (button, 48, 48);
  gtk_widget_add_css_class (button, "letter");
  g_object_set_data (G_OBJECT (button), "position", GUINT_TO_POINTER (position));
  g_signal_connect_object (button, "clicked", G_CALLBACK (on_clicked), self, G_CONNECT_SWAPPED);
  adw_wrap_box_append (self->box, button);
}
