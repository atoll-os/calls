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

#include "calls-config.h"

#include "calls-contact.h"
#include "calls-contact-details.h"
#include "calls-contacts-provider.h"
#include "calls-contacts-box.h"
#include "calls-contacts-row.h"
#include "calls-letter-dialog.h"
#include "calls-list-top.h"
#include "calls-manager.h"
#include "calls-util.h"

#include <glib/gi18n.h>

#include <adwaita.h>

#ifdef HAVE_PRIEL
#include <priel.h>
#endif

/**
 * SECTION:calls-contacts-box
 * @short_description: The contacts that have a phone number
 * @Title: CallsContactsBox
 *
 * Favorites come first, then a section for each letter. With Priel the title of the section stays while
 * its rows pass. A click on a title offers the others to jump to.
 *
 * No gesture on a row calls: only its button does.
 */

struct _CallsContactsBox {
  AdwBin              parent_instance;

  GtkWidget          *top_bin;
  GtkWidget          *bottom_bin;
  GtkWidget          *search;
  GtkEditable        *search_entry;
  GtkStack           *stack;
  GtkScrolledWindow  *scrolled_window;
  AdwClampScrollable *clamp;
  GtkListView        *list;

  GListStore         *contacts;
  GtkSorter          *sorter;
  GtkSorter          *section_sorter;
  GtkFilter          *filter;
  GtkSortListModel   *shown;        /* what the filter leaves, sorted */

  char               *wanted;       /* what is searched for */
  gboolean            narrow;
#ifdef HAVE_PRIEL
  guint               renew_headers_id;
#endif
};

G_DEFINE_TYPE (CallsContactsBox, calls_contacts_box, ADW_TYPE_BIN);

enum {
  PROP_0,
  PROP_NARROW,
  PROP_LAST_PROP,
};
static GParamSpec *props[PROP_LAST_PROP];


static void
update_stack (CallsContactsBox *self)
{
  const char *page = "contacts";

  if (g_list_model_get_n_items (G_LIST_MODEL (self->shown)) == 0)
    page = self->wanted ? "not-found" : "empty";

  gtk_stack_set_visible_child_name (self->stack, page);
}


#ifdef HAVE_PRIEL
/* A GtkListHeader that is shown keeps its start when an item comes or goes above it (GTK 4.24), and the
 * title that stays at the top is looked up by that start: it was the one of another letter */
static gboolean
renew_headers (CallsContactsBox *self)
{
  g_autoptr (GtkListItemFactory) factory = g_object_ref (gtk_list_view_get_header_factory (self->list));

  self->renew_headers_id = 0;
  gtk_list_view_set_header_factory (self->list, NULL);
  gtk_list_view_set_header_factory (self->list, factory);

  return G_SOURCE_REMOVE;
}
#endif


static void
on_items_changed (CallsContactsBox *self)
{
#ifdef HAVE_PRIEL
  /* once for all that come together, as at the start */
  if (!self->renew_headers_id)
    self->renew_headers_id = g_timeout_add (100, G_SOURCE_FUNC (renew_headers), self);
#endif

  update_stack (self);
  calls_list_stay_at_top (self->list, self->scrolled_window);
}


static gboolean
filter_contact (gpointer item,
                gpointer user_data)
{
  CallsContactsBox *self = CALLS_CONTACTS_BOX (user_data);

  g_autoptr (GeeSet) numbers = NULL;

  /* the address book also has contacts that nobody can call */
  g_object_get (item, "phone-numbers", &numbers, NULL);
  if (!numbers || gee_collection_get_is_empty (GEE_COLLECTION (numbers)))
    return FALSE;

  return !self->wanted || calls_contact_matches (FOLKS_INDIVIDUAL (item), self->wanted);
}


static void
on_search_changed (CallsContactsBox *self)
{
  g_autofree char *wanted = g_strstrip (g_strdup (gtk_editable_get_text (self->search_entry)));

  if (g_strcmp0 (wanted, self->wanted ? self->wanted : "") == 0)
    return;

  g_set_str (&self->wanted, *wanted ? wanted : NULL);
  /* the best of the other contacts are not where the list was */
  gtk_adjustment_set_value (gtk_scrolled_window_get_vadjustment (self->scrolled_window), 0);
  gtk_filter_changed (self->filter, GTK_FILTER_CHANGE_DIFFERENT);
}


static void
on_stop_search (CallsContactsBox *self)
{
  gtk_editable_set_text (self->search_entry, "");
}


static void
show_contact (CallsContactsBox *self,
              FolksIndividual  *individual)
{
  adw_dialog_present (calls_contact_details_new (individual), GTK_WIDGET (self));
}


static void
on_row_activated (CallsContactsBox *self,
                  guint             position)
{
  g_autoptr (FolksIndividual) individual = g_list_model_get_item (G_LIST_MODEL (self->shown), position);

  show_contact (self, individual);
}


/* Enter shows the first contact that was found */
static void
on_search_activated (CallsContactsBox *self)
{
  /* the entry waits a moment before it says what was typed */
  on_search_changed (self);

  if (self->wanted && g_list_model_get_n_items (G_LIST_MODEL (self->shown)) > 0)
    on_row_activated (self, 0);
}


/* contacts.show: the target is the ID, because the row may have another contact by now */
static void
show_activated (GSimpleAction *action,
                GVariant      *parameter,
                gpointer       user_data)
{
  CallsContactsBox *self = CALLS_CONTACTS_BOX (user_data);
  const char *id = g_variant_get_string (parameter, NULL);

  for (guint i = 0; i < g_list_model_get_n_items (G_LIST_MODEL (self->contacts)); i++) {
    g_autoptr (FolksIndividual) individual = g_list_model_get_item (G_LIST_MODEL (self->contacts), i);

    if (g_strcmp0 (folks_individual_get_id (individual), id) == 0) {
      show_contact (self, individual);
      return;
    }
  }
}


static const GActionEntry entries[] =
{
  { "show", show_activated, "s" },
};


static gboolean
is_favourite (FolksIndividual *individual)
{
  return folks_favourite_details_get_is_favourite (FOLKS_FAVOURITE_DETAILS (individual));
}


static int
compare_sections (gconstpointer a,
                  gconstpointer b,
                  gpointer      unused)
{
  FolksIndividual *one = FOLKS_INDIVIDUAL (a);
  FolksIndividual *two = FOLKS_INDIVIDUAL (b);
  g_autofree char *letter = NULL;
  g_autofree char *other = NULL;

  if (is_favourite (one) != is_favourite (two))
    return is_favourite (one) ? -1 : 1;
  if (is_favourite (one))
    return 0;

  letter = calls_contact_get_letter (folks_individual_get_display_name (one));
  other = calls_contact_get_letter (folks_individual_get_display_name (two));
  return calls_contact_compare_letters (letter, other);
}


static int
compare_names (gconstpointer a,
               gconstpointer b,
               gpointer      unused)
{
  FolksIndividual *one = FOLKS_INDIVIDUAL (a);
  FolksIndividual *two = FOLKS_INDIVIDUAL (b);
  const char *name = folks_individual_get_display_name (one);
  const char *other = folks_individual_get_display_name (two);
  int order = g_utf8_collate (name ? name : "", other ? other : "");

  return order ? order : g_strcmp0 (folks_individual_get_id (one), folks_individual_get_id (two));
}


static char *
get_section (FolksIndividual *individual)
{
  if (is_favourite (individual))
    /* Translators: the title above the favorite contacts */
    return g_strdup (_("Favorites"));

  return calls_contact_get_letter (folks_individual_get_display_name (individual));
}


static void
on_sorting_changed (CallsContactsBox *self)
{
  gtk_sorter_changed (self->section_sorter, GTK_SORTER_CHANGE_DIFFERENT);
}


static void
on_numbers_changed (CallsContactsBox *self)
{
  gtk_filter_changed (self->filter, GTK_FILTER_CHANGE_DIFFERENT);
}


static void
on_contact_added (CallsContactsBox *self,
                  FolksIndividual  *individual)
{
  if (g_list_store_find (self->contacts, individual, NULL))
    return;

  g_list_store_append (self->contacts, individual);
  g_signal_connect_object (individual, "notify::is-favourite",
                           G_CALLBACK (on_sorting_changed), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (individual, "notify::display-name",
                           G_CALLBACK (on_sorting_changed), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (individual, "notify::phone-numbers",
                           G_CALLBACK (on_numbers_changed), self, G_CONNECT_SWAPPED);
}


static void
on_contact_removed (CallsContactsBox *self,
                    FolksIndividual  *individual)
{
  guint position;

  if (!g_list_store_find (self->contacts, individual, &position))
    return;

  g_signal_handlers_disconnect_by_data (individual, self);
  g_list_store_remove (self->contacts, position);
}


static void
on_main_window_closed (CallsContactsBox *self)
{
  gtk_editable_set_text (self->search_entry, "");
}


static void
on_setup_row (GtkSignalListItemFactory *factory,
              GtkListItem              *item,
              CallsContactsBox         *self)
{
  gtk_list_item_set_child (item, calls_contacts_row_new ());
}


static void
on_bind_row (GtkSignalListItemFactory *factory,
             GtkListItem              *item,
             CallsContactsBox         *self)
{
  FolksIndividual *individual = FOLKS_INDIVIDUAL (gtk_list_item_get_item (item));

  calls_contacts_row_set_item (CALLS_CONTACTS_ROW (gtk_list_item_get_child (item)), individual);
  /* without this a screen reader has no name for the row itself */
  gtk_list_item_set_accessible_label (item, folks_individual_get_display_name (individual));
}


static void
on_unbind_row (GtkSignalListItemFactory *factory,
               GtkListItem              *item,
               CallsContactsBox         *self)
{
  calls_contacts_row_set_item (CALLS_CONTACTS_ROW (gtk_list_item_get_child (item)), NULL);
}


/* Where the title of the section begins that @row is the first of */
static gboolean
get_title_top (CallsContactsBox *self,
               GtkWidget        *row,
               double           *top)
{
  GtkWidget *viewport = GTK_WIDGET (self->scrolled_window);
  graphene_rect_t row_bounds, bounds;
  gboolean found = FALSE;

  if (!gtk_widget_compute_bounds (row, viewport, &row_bounds))
    return FALSE;

  *top = row_bounds.origin.y;
  for (GtkWidget *child = gtk_widget_get_first_child (GTK_WIDGET (self->list));
       child;
       child = gtk_widget_get_next_sibling (child)) {
    if (g_strcmp0 (gtk_widget_get_css_name (child), "header") != 0 ||
        !gtk_widget_get_child_visible (child) ||
        !gtk_widget_compute_bounds (child, viewport, &bounds) ||
        bounds.origin.y >= row_bounds.origin.y)
      continue;

    /* the last one above the row */
    if (!found || bounds.origin.y > *top)
      *top = bounds.origin.y;
    found = TRUE;
  }

  return TRUE;
}


typedef struct {
  GtkWidget *row;
  guint      frames;
  guint      still;
} Jump;


static gboolean
on_jump_frame (GtkWidget     *widget,
               GdkFrameClock *clock,
               gpointer       user_data)
{
  CallsContactsBox *self = CALLS_CONTACTS_BOX (widget);
  GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (self->scrolled_window);
  double before = gtk_adjustment_get_value (adjustment);
  Jump *jump = user_data;
  double top;

  if (get_title_top (self, jump->row, &top))
    gtk_adjustment_set_value (adjustment, before + top);

  jump->still = ABS (gtk_adjustment_get_value (adjustment) - before) < 1 ? jump->still + 1 : 0;
  return jump->still < 3 && ++jump->frames < 30 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}


static void
jump_free (Jump *jump)
{
  g_object_unref (jump->row);
  g_free (jump);
}


/* The list scrolls only as far as it has to for the row to be visible, so the title of its section is
 * moved to the top after that. The list also guesses the heights of rows that were never shown, and so
 * its own height: go on until the row stays where it is */
static void
jump_to (CallsContactsBox *self,
         guint             position)
{
  GtkWidget *row;
  Jump *jump;

  gtk_list_view_scroll_to (self->list, position, GTK_LIST_SCROLL_FOCUS, NULL);
  row = gtk_widget_get_focus_child (GTK_WIDGET (self->list));
  if (!row)
    return;

  jump = g_new0 (Jump, 1);
  jump->row = g_object_ref (row);
  gtk_widget_add_tick_callback (GTK_WIDGET (self), on_jump_frame, jump, (GDestroyNotify) jump_free);
}


static void
on_header_clicked (CallsContactsBox *self)
{
  AdwDialog *dialog = calls_letter_dialog_new ();
  guint n = g_list_model_get_n_items (G_LIST_MODEL (self->shown));
  guint start, end;

  for (guint i = 0; i < n; i = end) {
    g_autoptr (FolksIndividual) individual = g_list_model_get_item (G_LIST_MODEL (self->shown), i);
    g_autofree char *section = get_section (individual);

    gtk_section_model_get_section (GTK_SECTION_MODEL (self->shown), i, &start, &end);
    calls_letter_dialog_add_section (CALLS_LETTER_DIALOG (dialog), section, start);
  }

  g_signal_connect_object (dialog, "chosen", G_CALLBACK (jump_to), self, G_CONNECT_SWAPPED);
  adw_dialog_present (dialog, GTK_WIDGET (self));
}


static void
on_setup_header (GtkSignalListItemFactory *factory,
                 GtkListHeader            *header,
                 CallsContactsBox         *self)
{
  GtkWidget *button = gtk_button_new ();
  GtkWidget *content = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 3);
  GtkWidget *arrow = gtk_image_new_from_icon_name ("pan-down-symbolic");

  gtk_box_append (GTK_BOX (content), gtk_label_new (NULL));
  gtk_box_append (GTK_BOX (content), arrow);
  gtk_button_set_child (GTK_BUTTON (button), content);
  gtk_widget_set_halign (button, GTK_ALIGN_START);
  gtk_widget_set_tooltip_text (button, _("Jump to Another Letter"));
  gtk_widget_add_css_class (button, "flat");
  g_signal_connect_object (button, "clicked", G_CALLBACK (on_header_clicked), self, G_CONNECT_SWAPPED);
  gtk_list_header_set_child (header, button);
}


static void
on_bind_header (GtkSignalListItemFactory *factory,
                GtkListHeader            *header,
                CallsContactsBox         *self)
{
  GtkWidget *content = gtk_button_get_child (GTK_BUTTON (gtk_list_header_get_child (header)));
  g_autofree char *section = get_section (FOLKS_INDIVIDUAL (gtk_list_header_get_item (header)));

  gtk_label_set_label (GTK_LABEL (gtk_widget_get_first_child (content)), section);
}


/* The search is where the thumb is while the window is narrow, and at the top as usual when it is wide */
static void
set_narrow (CallsContactsBox *self,
            gboolean          narrow)
{
  if (self->narrow == narrow)
    return;

  self->narrow = narrow;

  g_object_ref (self->search);
  adw_bin_set_child (ADW_BIN (narrow ? self->top_bin : self->bottom_bin), NULL);
  adw_bin_set_child (ADW_BIN (narrow ? self->bottom_bin : self->top_bin), self->search);
  g_object_unref (self->search);
  gtk_widget_set_visible (self->top_bin, !narrow);
  gtk_widget_set_visible (self->bottom_bin, narrow);

  g_object_notify_by_pspec (G_OBJECT (self), props[PROP_NARROW]);
}


static void
get_property (GObject    *object,
              guint       property_id,
              GValue     *value,
              GParamSpec *pspec)
{
  CallsContactsBox *self = CALLS_CONTACTS_BOX (object);

  switch (property_id) {
  case PROP_NARROW:
    g_value_set_boolean (value, self->narrow);
    break;

  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
set_property (GObject      *object,
              guint         property_id,
              const GValue *value,
              GParamSpec   *pspec)
{
  CallsContactsBox *self = CALLS_CONTACTS_BOX (object);

  switch (property_id) {
  case PROP_NARROW:
    set_narrow (self, g_value_get_boolean (value));
    break;

  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
calls_contacts_box_dispose (GObject *object)
{
  CallsContactsBox *self = CALLS_CONTACTS_BOX (object);

#ifdef HAVE_PRIEL
  g_clear_handle_id (&self->renew_headers_id, g_source_remove);
#endif
  g_clear_object (&self->contacts);
  g_clear_object (&self->sorter);
  g_clear_object (&self->section_sorter);
  g_clear_object (&self->filter);
  g_clear_object (&self->shown);
  g_clear_pointer (&self->wanted, g_free);

  G_OBJECT_CLASS (calls_contacts_box_parent_class)->dispose (object);
}


static void
calls_contacts_box_class_init (CallsContactsBoxClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->get_property = get_property;
  object_class->set_property = set_property;
  object_class->dispose = calls_contacts_box_dispose;

  props[PROP_NARROW] =
    g_param_spec_boolean ("narrow",
                          "Narrow",
                          "Whether the window is narrow, and so the search at the bottom",
                          FALSE,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);

  g_object_class_install_properties (object_class, PROP_LAST_PROP, props);

  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/Calls/ui/contacts-box.ui");
  gtk_widget_class_bind_template_child (widget_class, CallsContactsBox, top_bin);
  gtk_widget_class_bind_template_child (widget_class, CallsContactsBox, bottom_bin);
  gtk_widget_class_bind_template_child (widget_class, CallsContactsBox, search);
  gtk_widget_class_bind_template_child (widget_class, CallsContactsBox, search_entry);
  gtk_widget_class_bind_template_child (widget_class, CallsContactsBox, stack);
  gtk_widget_class_bind_template_child (widget_class, CallsContactsBox, scrolled_window);
  gtk_widget_class_bind_template_child (widget_class, CallsContactsBox, clamp);
  gtk_widget_class_bind_template_child (widget_class, CallsContactsBox, list);
  gtk_widget_class_bind_template_callback (widget_class, on_search_changed);
  gtk_widget_class_bind_template_callback (widget_class, on_stop_search);
  gtk_widget_class_bind_template_callback (widget_class, on_search_activated);
  gtk_widget_class_bind_template_callback (widget_class, on_row_activated);
}


static void
calls_contacts_box_init (CallsContactsBox *self)
{
  CallsContactsProvider *provider = calls_manager_get_contacts_provider (calls_manager_get_default ());
  g_autoptr (GeeCollection) individuals = calls_contacts_provider_get_individuals (provider);
  g_autoptr (GSimpleActionGroup) actions = g_simple_action_group_new ();
  g_autoptr (GtkListItemFactory) factory = gtk_signal_list_item_factory_new ();
  g_autoptr (GtkListItemFactory) header_factory = gtk_signal_list_item_factory_new ();
  g_autoptr (GtkNoSelection) selection = NULL;
  GtkFilterListModel *found;

  gtk_widget_init_template (GTK_WIDGET (self));

  g_action_map_add_action_entries (G_ACTION_MAP (actions), entries, G_N_ELEMENTS (entries), self);
  gtk_widget_insert_action_group (GTK_WIDGET (self), "contacts", G_ACTION_GROUP (actions));

  self->contacts = g_list_store_new (FOLKS_TYPE_INDIVIDUAL);
  self->filter = GTK_FILTER (gtk_custom_filter_new (filter_contact, self, NULL));
  self->sorter = GTK_SORTER (gtk_custom_sorter_new (compare_names, NULL, NULL));
  self->section_sorter = GTK_SORTER (gtk_custom_sorter_new (compare_sections, NULL, NULL));
  found = gtk_filter_list_model_new (G_LIST_MODEL (g_object_ref (self->contacts)), g_object_ref (self->filter));
  self->shown = gtk_sort_list_model_new (G_LIST_MODEL (found), g_object_ref (self->sorter));
  gtk_sort_list_model_set_section_sorter (self->shown, self->section_sorter);
  g_signal_connect_object (self->shown, "items-changed",
                           G_CALLBACK (on_items_changed), self, G_CONNECT_SWAPPED);

  g_signal_connect_object (factory, "setup", G_CALLBACK (on_setup_row), self, 0);
  g_signal_connect_object (factory, "bind", G_CALLBACK (on_bind_row), self, 0);
  g_signal_connect_object (factory, "unbind", G_CALLBACK (on_unbind_row), self, 0);
  gtk_list_view_set_factory (self->list, factory);
  g_signal_connect_object (header_factory, "setup", G_CALLBACK (on_setup_header), self, 0);
  g_signal_connect_object (header_factory, "bind", G_CALLBACK (on_bind_header), self, 0);
  gtk_list_view_set_header_factory (self->list, header_factory);

  selection = gtk_no_selection_new (G_LIST_MODEL (g_object_ref (self->shown)));
  gtk_list_view_set_model (self->list, GTK_SELECTION_MODEL (selection));

#ifdef HAVE_PRIEL
  {
    GtkWidget *pinned_header = priel_pinned_header_new ();

    g_object_ref (self->list);
    adw_clamp_scrollable_set_child (self->clamp, NULL);
    priel_pinned_header_set_child (PRIEL_PINNED_HEADER (pinned_header), self->list);
    adw_clamp_scrollable_set_child (self->clamp, pinned_header);
    g_object_unref (self->list);
  }
#endif

  update_stack (self);

  g_signal_connect_object (provider, "added", G_CALLBACK (on_contact_added), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (provider, "removed", G_CALLBACK (on_contact_removed), self, G_CONNECT_SWAPPED);
  g_signal_connect_object (g_application_get_default (), "main-window-closed",
                           G_CALLBACK (on_main_window_closed), self, G_CONNECT_SWAPPED);

  if (!gee_collection_get_is_empty (individuals))
    calls_contacts_provider_consume_iter_on_idle (gee_iterable_iterator (GEE_ITERABLE (individuals)),
                                                  (IdleCallback) on_contact_added,
                                                  self);
}


GtkWidget *
calls_contacts_box_new (void)
{
  return g_object_new (CALLS_TYPE_CONTACTS_BOX, NULL);
}
