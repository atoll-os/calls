/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-config.h"

#include "calls-best-match.h"
#include "calls-contacts-provider.h"
#include "calls-contacts-row.h"
#include "calls-dial-suggestions.h"
#include "calls-manager.h"
#include "calls-util.h"

#include <glib/gi18n.h>

/*
 * CallsDialSuggestions:
 *
 * The contacts that fit what was typed on the dial pad: a part of their number, or their name
 * spelled with the letters on the keys.
 */

#define MAX_SUGGESTIONS 5

struct _CallsDialSuggestions {
  AdwBin      parent_instance;

  GtkListBox *list;
};

G_DEFINE_TYPE (CallsDialSuggestions, calls_dial_suggestions, ADW_TYPE_BIN)

typedef struct {
  FolksIndividual *individual;
  char            *number;
} Suggestion;


static void
suggestion_free (Suggestion *suggestion)
{
  g_object_unref (suggestion->individual);
  g_free (suggestion->number);
  g_free (suggestion);
}


static int
compare (gconstpointer a,
         gconstpointer b)
{
  FolksIndividual *one = (*(Suggestion **) a)->individual;
  FolksIndividual *two = (*(Suggestion **) b)->individual;
  gboolean one_favourite, two_favourite;

  g_object_get (one, "is-favourite", &one_favourite, NULL);
  g_object_get (two, "is-favourite", &two_favourite, NULL);
  if (one_favourite != two_favourite)
    return one_favourite ? -1 : 1;

  return g_utf8_collate (folks_individual_get_display_name (one), folks_individual_get_display_name (two));
}


static void
find_in_individual (GPtrArray       *found,
                    FolksIndividual *individual,
                    const char      *typed)
{
  const char *name = folks_individual_get_display_name (individual);
  gboolean name_fits = name && calls_name_matches_digits (name, typed);
  g_autoptr (GeeSet) numbers = NULL;
  g_autoptr (GeeIterator) iter = NULL;

  g_object_get (individual, "phone-numbers", &numbers, NULL);
  if (!numbers)
    return;

  iter = gee_iterable_iterator (GEE_ITERABLE (numbers));
  while (gee_iterator_next (iter)) {
    g_autoptr (FolksAbstractFieldDetails) detail = gee_iterator_get (iter);
    g_autofree char *number = NULL;
    Suggestion *suggestion;

    if (!FOLKS_IS_PHONE_FIELD_DETAILS (detail))
      continue;

    number = calls_contacts_row_get_number (FOLKS_PHONE_FIELD_DETAILS (detail));
    if (!number || !(name_fits || calls_number_matches_digits (number, typed)))
      continue;

    suggestion = g_new0 (Suggestion, 1);
    suggestion->individual = g_object_ref (individual);
    suggestion->number = g_steal_pointer (&number);
    g_ptr_array_add (found, suggestion);
  }
}


static GtkWidget *
new_row (Suggestion *suggestion)
{
  const char *name = folks_individual_get_display_name (suggestion->individual);
  GtkWidget *row = adw_action_row_new ();
  GtkWidget *avatar = adw_avatar_new (32, name, TRUE);
  GtkWidget *icon = gtk_image_new_from_icon_name ("call-start-symbolic");
  CallsContactsProvider *provider = calls_manager_get_contacts_provider (calls_manager_get_default ());
  g_autofree char *isolated = calls_number_isolate (suggestion->number);
  CallsBestMatch *contact = calls_contacts_provider_lookup_id (provider, suggestion->number);

  if (contact) {
    g_object_set_data_full (G_OBJECT (row), "contact", contact, g_object_unref);
    g_object_bind_property (contact, "avatar", avatar, "custom-image", G_BINDING_SYNC_CREATE);
  }

  adw_preferences_row_set_use_markup (ADW_PREFERENCES_ROW (row), FALSE);
  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (row), name);
  adw_action_row_set_title_lines (ADW_ACTION_ROW (row), 1);
  adw_action_row_set_subtitle (ADW_ACTION_ROW (row), isolated);
  adw_action_row_add_prefix (ADW_ACTION_ROW (row), avatar);
  adw_action_row_add_suffix (ADW_ACTION_ROW (row), icon);
  gtk_widget_set_tooltip_text (row, _("Call"));

  gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (row), TRUE);
  gtk_actionable_set_action_target (GTK_ACTIONABLE (row), "s", suggestion->number);
  gtk_actionable_set_action_name (GTK_ACTIONABLE (row), "app.dial");
  calls_widget_only_tap (row);

  return row;
}


void
calls_dial_suggestions_set_number (CallsDialSuggestions *self,
                                   const char           *number)
{
  g_autoptr (GPtrArray) found = NULL;

  g_return_if_fail (CALLS_IS_DIAL_SUGGESTIONS (self));

  found = g_ptr_array_new_with_free_func ((GDestroyNotify) suggestion_free);

  /* one digit fits nearly everybody */
  if (number && strlen (number) >= 2) {
    g_autoptr (GeeCollection) individuals =
      calls_contacts_provider_get_individuals (calls_manager_get_contacts_provider (calls_manager_get_default ()));
    g_autoptr (GeeIterator) iter = gee_iterable_iterator (GEE_ITERABLE (individuals));

    while (gee_iterator_next (iter)) {
      g_autoptr (FolksIndividual) individual = gee_iterator_get (iter);

      find_in_individual (found, individual, number);
    }
  }

  g_ptr_array_sort (found, compare);

  gtk_list_box_remove_all (self->list);
  for (guint i = 0; i < MIN (found->len, MAX_SUGGESTIONS); i++)
    gtk_list_box_append (self->list, new_row (g_ptr_array_index (found, i)));

  gtk_widget_set_visible (GTK_WIDGET (self->list), found->len > 0);
}


static void
calls_dial_suggestions_class_init (CallsDialSuggestionsClass *klass)
{
}


static void
calls_dial_suggestions_init (CallsDialSuggestions *self)
{
  GtkWidget *scrolled_window = gtk_scrolled_window_new ();
  GtkWidget *clamp = adw_clamp_new ();
  GtkWidget *list = gtk_list_box_new ();

  self->list = GTK_LIST_BOX (list);
  gtk_list_box_set_selection_mode (self->list, GTK_SELECTION_NONE);
  gtk_widget_add_css_class (list, "boxed-list");
  gtk_widget_set_visible (list, FALSE);
  gtk_widget_set_margin_top (list, 6);
  gtk_widget_set_margin_bottom (list, 6);
  gtk_widget_set_margin_start (list, 12);
  gtk_widget_set_margin_end (list, 12);
  gtk_accessible_update_property (GTK_ACCESSIBLE (list),
                                  GTK_ACCESSIBLE_PROPERTY_LABEL, _("Matching contacts"),
                                  -1);

  adw_clamp_set_maximum_size (ADW_CLAMP (clamp), 400);
  adw_clamp_set_child (ADW_CLAMP (clamp), list);
  /* right above the number */
  gtk_widget_set_valign (clamp, GTK_ALIGN_END);

  /* EXTERNAL: a scrollbar would ask for height that a small phone does not have */
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scrolled_window), GTK_POLICY_NEVER, GTK_POLICY_EXTERNAL);
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scrolled_window), clamp);
  adw_bin_set_child (ADW_BIN (self), scrolled_window);
}
