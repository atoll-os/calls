/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* In a narrow window the menu of a button is a sheet at the bottom, with rows that are tall enough
 * for fingers. In a wide one it stays a popover. The sheet is a widget of Priel, without it the menu
 * is always a popover. */

#include "calls-config.h"

#include "calls-menu-sheet.h"

#ifdef HAVE_PRIEL
#include <priel.h>


typedef struct {
  GMenuModel   *model;
  char         *title;
  GObject      *object;   /* unowned, the button is in it */
  char         *property;
  char         *prefix;
  GActionGroup *actions;
} MenuSheet;


static void
menu_sheet_free (gpointer data)
{
  MenuSheet *self = data;

  g_clear_object (&self->model);
  g_clear_weak_pointer (&self->object);
  g_free (self->title);
  g_free (self->property);
  g_free (self->prefix);
  g_clear_object (&self->actions);
  g_free (self);
}


/* GTK calls this before each opening. Without a menu the button leaves it to us. */
static void
create_popup_cb (GtkMenuButton *button,
                 gpointer       user_data)
{
  MenuSheet *self = user_data;
  gboolean narrow = FALSE;
  AdwDialog *sheet;

  if (self->object)
    g_object_get (self->object, self->property, &narrow, NULL);

  if (!narrow) {
    if (!gtk_menu_button_get_menu_model (button))
      gtk_menu_button_set_menu_model (button, self->model);
    return;
  }

  gtk_menu_button_set_menu_model (button, NULL);
  sheet = priel_menu_sheet_new (self->model);
  adw_dialog_set_title (sheet, self->title);
  if (self->actions)
    priel_menu_sheet_add_action_group (PRIEL_MENU_SHEET (sheet), self->prefix, self->actions);
  g_signal_connect_object (sheet, "closed", G_CALLBACK (gtk_menu_button_popdown), button, G_CONNECT_SWAPPED);
  adw_dialog_present (sheet, GTK_WIDGET (button));
}
#endif


/**
 * calls_menu_sheet_use_when:
 * @button: a button with a menu model
 * @title: the title of the sheet
 * @object: an object that knows whether the window is narrow
 * @property: its boolean property for that
 * @prefix: (nullable): the prefix of @actions
 * @actions: (nullable): a group that a widget of the window has. The sheet finds only those of the
 *   application by itself.
 *
 * Opens the menu of @button in a sheet while @property is %TRUE.
 */
void
calls_menu_sheet_use_when (GtkMenuButton *button,
                           const char    *title,
                           GObject       *object,
                           const char    *property,
                           const char    *prefix,
                           GActionGroup  *actions)
{
#ifdef HAVE_PRIEL
  MenuSheet *self = g_new0 (MenuSheet, 1);

  self->model = g_object_ref (gtk_menu_button_get_menu_model (button));
  self->title = g_strdup (title);
  self->property = g_strdup (property);
  self->prefix = g_strdup (prefix);
  g_set_object (&self->actions, actions);
  g_set_weak_pointer (&self->object, object);
  gtk_menu_button_set_create_popup_func (button, create_popup_cb, self, menu_sheet_free);
#endif
}
