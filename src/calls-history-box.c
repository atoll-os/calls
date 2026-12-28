/*
 * Copyright (C) 2018, 2019, 2022 Purism SPC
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
 * Author: Adrien Plazas <adrien.plazas@puri.sm>
 *         Evangelos Ribeiro Tzaras <devrtz@fortysixandtwo.eu>
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 */
#define G_LOG_DOMAIN "CallsHistoryBox"

#include "calls-call-details.h"
#include "calls-history-box.h"
#include "calls-history-model.h"
#include "calls-history-row.h"
#include "calls-list-top.h"
#include "calls-util.h"

#include <glib/gi18n.h>

/* A list view makes 200 rows as soon as there are as many items: too many for the start */
#define N_ROWS_START 40
#define N_ROWS_MORE 20
#define N_ROWS_JUMP 100
#define PAGES_LEFT 3

struct _CallsHistoryBox {
  AdwBin             parent_instance;

  AdwToggleGroup    *filter;
  GtkStack          *stack;
  GtkListView       *list;
  GtkScrolledWindow *scrolled_window;

  GListModel        *model;
  CallsHistoryModel *history;
  GtkSliceListModel *slice;       /* the part of the history that the list view knows */

  AdwToast          *undo_toast;
  GPtrArray         *deleted;     /* the records that the toast can bring back */
  guint              delete_id;   /* until the dismissed toast is off the screen */

  GDateTime         *today;
  guint              new_day_id;
  GtkWindow         *window;      /* unowned: only to disconnect */
};

G_DEFINE_TYPE (CallsHistoryBox, calls_history_box, ADW_TYPE_BIN);


enum {
  PROP_0,
  PROP_MODEL,
  PROP_LAST_PROP,
};
static GParamSpec *props[PROP_LAST_PROP];


static gboolean
is_only_missed (CallsHistoryBox *self)
{
  return g_strcmp0 (adw_toggle_group_get_active_name (self->filter), "missed") == 0;
}


static void
update_stack (CallsHistoryBox *self)
{
  gboolean has_rows;

  /* before the model is there */
  if (!self->history)
    return;

  has_rows = g_list_model_get_n_items (G_LIST_MODEL (self->history)) > 0;
  gtk_widget_set_visible (GTK_WIDGET (self->filter), has_rows || is_only_missed (self));
  gtk_stack_set_visible_child_name (self->stack,
                                    has_rows ? "history" : is_only_missed (self) ? "none-missed" : "empty");
}


static void
on_items_changed (CallsHistoryBox *self)
{
  update_stack (self);
  calls_list_stay_at_top (self->list, self->scrolled_window);
}


/* Gives the list view more before its end is reached, and less again at the top */
static void
on_scrolled (CallsHistoryBox *self,
             GtkAdjustment   *adjustment)
{
  double position = gtk_adjustment_get_value (adjustment);
  double page_size = gtk_adjustment_get_page_size (adjustment);
  guint size;

  if (!self->slice)
    return;

  size = gtk_slice_list_model_get_size (self->slice);
  if (position <= 0)
    gtk_slice_list_model_set_size (self->slice, N_ROWS_START);
  else if (position + (1 + PAGES_LEFT) * page_size > gtk_adjustment_get_upper (adjustment) &&
           size < g_list_model_get_n_items (G_LIST_MODEL (self->history)))
    /* A few, for they are made within one frame. More for who is at the end already: End, or the scrollbar */
    gtk_slice_list_model_set_size (self->slice,
                                   size + (position + page_size < gtk_adjustment_get_upper (adjustment) ?
                                           N_ROWS_MORE : N_ROWS_JUMP));
}


static void
on_filter_changed (CallsHistoryBox *self)
{
  if (!self->history)
    return;

  gtk_adjustment_set_value (gtk_scrolled_window_get_vadjustment (self->scrolled_window), 0);
  calls_history_model_set_only_missed (self->history, is_only_missed (self));
  update_stack (self);
}


/* A toast is dismissed when it starts to go away. Its button is still there for so long, in ms */
#define TOAST_HIDE_TIME 500


/* Deletes what was only hidden until now */
static void
delete_now (CallsHistoryBox *self)
{
  g_autoptr (GPtrArray) deleted = g_steal_pointer (&self->deleted);

  g_clear_handle_id (&self->delete_id, g_source_remove);

  self->deleted = g_ptr_array_new_with_free_func (g_object_unref);

  for (guint i = 0; i < deleted->len; i++) {
    CallsCallRecord *record = g_ptr_array_index (deleted, i);
    guint position;

    g_signal_emit_by_name (record, "call-delete");
    if (calls_find_in_model (self->model, record, &position))
      g_list_store_remove (G_LIST_STORE (self->model), position);
    calls_history_model_unhide (self->history, record);
  }
}


static void
on_undo (CallsHistoryBox *self)
{
  g_autoptr (GPtrArray) deleted = g_steal_pointer (&self->deleted);

  self->deleted = g_ptr_array_new_with_free_func (g_object_unref);

  for (guint i = 0; i < deleted->len; i++)
    calls_history_model_unhide (self->history, g_ptr_array_index (deleted, i));
}


static void
on_toast_hidden (gpointer user_data)
{
  CallsHistoryBox *self = CALLS_HISTORY_BOX (user_data);

  self->delete_id = 0;
  delete_now (self);
}


static void
on_toast_dismissed (CallsHistoryBox *self)
{
  self->undo_toast = NULL;
  g_clear_handle_id (&self->delete_id, g_source_remove);
  self->delete_id = g_timeout_add_once (TOAST_HIDE_TIME, on_toast_hidden, self);
}


/* @records are hidden until the toast is gone, and deleted then. Those that are deleted while it shows
 * share it: Undo brings all of them back. */
static void
delete_with_undo (CallsHistoryBox *self,
                  GPtrArray       *records)
{
  GtkWidget *overlay = gtk_widget_get_ancestor (GTK_WIDGET (self), ADW_TYPE_TOAST_OVERLAY);
  g_autofree char *title = NULL;
  AdwToast *toast;

  /* the ones of a toast that is just going away can be brought back with this one */
  g_clear_handle_id (&self->delete_id, g_source_remove);

  for (guint i = 0; i < records->len; i++) {
    CallsCallRecord *record = g_ptr_array_index (records, i);

    g_ptr_array_add (self->deleted, g_object_ref (record));
    calls_history_model_hide (self->history, record);
  }

  if (!overlay) {
    delete_now (self);
    return;
  }

  if (!self->undo_toast) {
    self->undo_toast = adw_toast_new ("");
    adw_toast_set_button_label (self->undo_toast, _("Undo"));
    adw_toast_set_priority (self->undo_toast, ADW_TOAST_PRIORITY_HIGH);
    g_signal_connect_object (self->undo_toast, "button-clicked",
                             G_CALLBACK (on_undo), self, G_CONNECT_SWAPPED);
    g_signal_connect_object (self->undo_toast, "dismissed",
                             G_CALLBACK (on_toast_dismissed), self, G_CONNECT_SWAPPED);
    toast = self->undo_toast;
  } else {
    toast = g_object_ref (self->undo_toast);
  }

  /* With large text a phone has room for one word next to "Undo" */
  if (gtk_widget_get_width (overlay) < adw_length_unit_to_px (ADW_LENGTH_UNIT_SP, 300, gtk_widget_get_settings (overlay)))
    /* Translators: Calls were deleted. One short word */
    title = g_strdup (_("Deleted"));
  else
    title = g_strdup_printf (ngettext ("Call deleted", "%u calls deleted", self->deleted->len),
                             self->deleted->len);
  adw_toast_set_title (toast, title);
  /* if it is on the screen already, this gives it its full time again */
  adw_toast_overlay_add_toast (ADW_TOAST_OVERLAY (overlay), toast);
}


/* history.delete-calls: the target has the IDs of the records, because the rows may have moved since
 * the user chose what to delete */
static void
delete_calls_activated (GSimpleAction *action,
                        GVariant      *parameter,
                        gpointer       user_data)
{
  CallsHistoryBox *self = CALLS_HISTORY_BOX (user_data);
  g_autoptr (GPtrArray) records = g_ptr_array_new_with_free_func (g_object_unref);
  guint n = g_list_model_get_n_items (self->model);
  gsize n_ids;
  const guint *ids = g_variant_get_fixed_array (parameter, &n_ids, sizeof (guint));

  for (guint i = 0; i < n && records->len < n_ids; i++) {
    g_autoptr (CallsCallRecord) record = g_list_model_get_item (self->model, i);
    guint id;

    g_object_get (record, "id", &id, NULL);
    for (gsize j = 0; j < n_ids; j++) {
      if (ids[j] == id) {
        g_ptr_array_add (records, g_object_ref (record));
        break;
      }
    }
  }

  if (records->len > 0)
    delete_with_undo (self, records);
}


/* history.new-sms: the target is the number, for the same reason */
static void
new_sms_activated (GSimpleAction *action,
                   GVariant      *parameter,
                   gpointer       user_data)
{
  CallsHistoryBox *self = CALLS_HISTORY_BOX (user_data);

  calls_write_message (GTK_WIDGET (self), g_variant_get_string (parameter, NULL));
}


static const GActionEntry entries[] =
{
  { "delete-calls", delete_calls_activated, "au" },
  { "new-sms", new_sms_activated, "s" },
};


static void
on_delete_record (CallsHistoryBox *self,
                  CallsCallRecord *record)
{
  g_autoptr (GPtrArray) records = g_ptr_array_new_with_free_func (g_object_unref);

  g_ptr_array_add (records, g_object_ref (record));
  delete_with_undo (self, records);
}


static void
on_row_activated (CallsHistoryBox *self,
                  guint            position)
{
  g_autoptr (CallsCallGroup) group = g_list_model_get_item (G_LIST_MODEL (self->history), position);
  AdwDialog *details = calls_call_details_new (group);

  g_signal_connect_object (details, "delete", G_CALLBACK (on_delete_record), self, G_CONNECT_SWAPPED);
  adw_dialog_present (details, GTK_WIDGET (self));
}


static void
on_setup_row (GtkSignalListItemFactory *factory,
              GtkListItem              *item,
              CallsHistoryBox          *self)
{
  gtk_list_item_set_child (item, calls_history_row_new ());
}


static void
on_bind_row (GtkSignalListItemFactory *factory,
             GtkListItem              *item,
             CallsHistoryBox          *self)
{
  calls_history_row_set_group (CALLS_HISTORY_ROW (gtk_list_item_get_child (item)),
                               CALLS_CALL_GROUP (gtk_list_item_get_item (item)));
}


static void
on_unbind_row (GtkSignalListItemFactory *factory,
               GtkListItem              *item,
               CallsHistoryBox          *self)
{
  calls_history_row_set_group (CALLS_HISTORY_ROW (gtk_list_item_get_child (item)), NULL);
}


static char *
format_day (GDateTime *time)
{
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();

  if (calls_date_time_is_same_day (now, time))
    return g_strdup (_("Today"));

  if (calls_date_time_is_yesterday (now, time))
    return g_strdup (_("Yesterday"));

  if (g_date_time_compare (time, now) < 0 && g_date_time_difference (now, time) < 6 * G_TIME_SPAN_DAY)
    return g_date_time_format (time, "%A");

  /* Translators: a day in the history, see https://docs.gtk.org/glib/method.DateTime.format.html */
  return g_date_time_format (time, calls_date_time_is_same_year (now, time) ? _("%B %-d") : _("%B %-d, %Y"));
}


static void
on_setup_header (GtkSignalListItemFactory *factory,
                 GtkListHeader            *header,
                 CallsHistoryBox          *self)
{
  GtkWidget *label = gtk_label_new (NULL);

  gtk_label_set_xalign (GTK_LABEL (label), 0);
  gtk_label_set_ellipsize (GTK_LABEL (label), PANGO_ELLIPSIZE_END);
  gtk_widget_add_css_class (label, "heading");
  gtk_list_header_set_child (header, label);
}


static void
on_bind_header (GtkSignalListItemFactory *factory,
                GtkListHeader            *header,
                CallsHistoryBox          *self)
{
  CallsCallGroup *group = CALLS_CALL_GROUP (gtk_list_header_get_item (header));
  g_autofree char *day = format_day (calls_call_group_get_time (group));

  gtk_label_set_label (GTK_LABEL (gtk_list_header_get_child (header)), day);
}


static gboolean on_midnight (gpointer user_data);

/* Makes "Today" right again. A timeout does not count the time the phone slept, so this is also
 * called whenever the window becomes active */
static void
update_day (CallsHistoryBox *self)
{
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autoptr (GDateTime) tomorrow = g_date_time_add_days (now, 1);
  g_autoptr (GDateTime) midnight = NULL;

  if (self->today && calls_date_time_is_same_day (now, self->today))
    return;

  if (self->today)
    calls_history_model_new_day (self->history);
  g_clear_pointer (&self->today, g_date_time_unref);
  self->today = g_date_time_ref (now);

  midnight = g_date_time_new_local (g_date_time_get_year (tomorrow),
                                    g_date_time_get_month (tomorrow),
                                    g_date_time_get_day_of_month (tomorrow),
                                    0, 0, 0);
  g_clear_handle_id (&self->new_day_id, g_source_remove);
  self->new_day_id =
    g_timeout_add_seconds (midnight ? g_date_time_difference (midnight, now) / G_TIME_SPAN_SECOND + 1 : 3600,
                           on_midnight, self);
}


static gboolean
on_midnight (gpointer user_data)
{
  CallsHistoryBox *self = CALLS_HISTORY_BOX (user_data);

  self->new_day_id = 0;
  update_day (self);
  /* the clock was set back in between: once more */
  if (!self->new_day_id)
    self->new_day_id = g_timeout_add_seconds (3600, on_midnight, self);

  return G_SOURCE_REMOVE;
}


static void
calls_history_box_root (GtkWidget *widget)
{
  CallsHistoryBox *self = CALLS_HISTORY_BOX (widget);
  GtkRoot *root;

  GTK_WIDGET_CLASS (calls_history_box_parent_class)->root (widget);

  root = gtk_widget_get_root (widget);
  if (GTK_IS_WINDOW (root)) {
    self->window = GTK_WINDOW (root);
    g_signal_connect_swapped (root, "notify::is-active", G_CALLBACK (update_day), self);
  }
}


static void
calls_history_box_unroot (GtkWidget *widget)
{
  CallsHistoryBox *self = CALLS_HISTORY_BOX (widget);

  if (self->window)
    g_signal_handlers_disconnect_by_data (self->window, self);
  self->window = NULL;

  GTK_WIDGET_CLASS (calls_history_box_parent_class)->unroot (widget);
}


static void
calls_history_box_unmap (GtkWidget *widget)
{
  CallsHistoryBox *self = CALLS_HISTORY_BOX (widget);
  GtkWidget *root = GTK_WIDGET (gtk_widget_get_root (widget));

  /* the window was closed: do not wait any longer. On another page the toast still shows. */
  if (!root || !gtk_widget_get_visible (root)) {
    if (self->undo_toast)
      adw_toast_dismiss (self->undo_toast);
    delete_now (self);
  }

  GTK_WIDGET_CLASS (calls_history_box_parent_class)->unmap (widget);
}


static void
set_property (GObject      *object,
              guint         property_id,
              const GValue *value,
              GParamSpec   *pspec)
{
  CallsHistoryBox *self = CALLS_HISTORY_BOX (object);

  switch (property_id) {
  case PROP_MODEL:
    g_set_object (&self->model,
                  G_LIST_MODEL (g_value_get_object (value)));
    break;

  default:
    G_OBJECT_WARN_INVALID_PROPERTY_ID (object, property_id, pspec);
    break;
  }
}


static void
constructed (GObject *object)
{
  CallsHistoryBox *self = CALLS_HISTORY_BOX (object);
  g_autoptr (GtkNoSelection) selection = NULL;

  g_assert (self->model != NULL);

  G_OBJECT_CLASS (calls_history_box_parent_class)->constructed (object);

  self->history = calls_history_model_new (self->model);
  g_signal_connect_object (self->history, "items-changed",
                           G_CALLBACK (on_items_changed), self, G_CONNECT_SWAPPED);
  self->slice = gtk_slice_list_model_new (G_LIST_MODEL (g_object_ref (self->history)), 0, N_ROWS_START);
  g_signal_connect_object (gtk_scrolled_window_get_vadjustment (self->scrolled_window), "value-changed",
                           G_CALLBACK (on_scrolled), self, G_CONNECT_SWAPPED);
  selection = gtk_no_selection_new (G_LIST_MODEL (g_object_ref (self->slice)));
  gtk_list_view_set_model (self->list, GTK_SELECTION_MODEL (selection));

  update_day (self);
  on_items_changed (self);
}


static void
dispose (GObject *object)
{
  CallsHistoryBox *self = CALLS_HISTORY_BOX (object);

  g_clear_handle_id (&self->new_day_id, g_source_remove);
  g_clear_pointer (&self->today, g_date_time_unref);
  g_clear_handle_id (&self->delete_id, g_source_remove);
  g_clear_pointer (&self->deleted, g_ptr_array_unref);
  g_clear_object (&self->slice);
  g_clear_object (&self->history);
  g_clear_object (&self->model);

  G_OBJECT_CLASS (calls_history_box_parent_class)->dispose (object);
}


static void
calls_history_box_class_init (CallsHistoryBoxClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->set_property = set_property;
  object_class->constructed = constructed;
  object_class->dispose = dispose;
  widget_class->root = calls_history_box_root;
  widget_class->unroot = calls_history_box_unroot;
  widget_class->unmap = calls_history_box_unmap;

  props[PROP_MODEL] =
    g_param_spec_object ("model",
                         "model",
                         "The data store containing call records",
                         G_TYPE_LIST_MODEL,
                         G_PARAM_WRITABLE | G_PARAM_CONSTRUCT_ONLY);

  g_object_class_install_properties (object_class, PROP_LAST_PROP, props);


  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/Calls/ui/history-box.ui");
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryBox, filter);
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryBox, stack);
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryBox, list);
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryBox, scrolled_window);
  gtk_widget_class_bind_template_callback (widget_class, on_filter_changed);
  gtk_widget_class_bind_template_callback (widget_class, on_row_activated);
}


static void
calls_history_box_init (CallsHistoryBox *self)
{
  g_autoptr (GtkListItemFactory) rows = gtk_signal_list_item_factory_new ();
  g_autoptr (GtkListItemFactory) headers = gtk_signal_list_item_factory_new ();
  g_autoptr (GSimpleActionGroup) actions = g_simple_action_group_new ();

  self->deleted = g_ptr_array_new_with_free_func (g_object_unref);

  gtk_widget_init_template (GTK_WIDGET (self));

  g_action_map_add_action_entries (G_ACTION_MAP (actions), entries, G_N_ELEMENTS (entries), self);
  gtk_widget_insert_action_group (GTK_WIDGET (self), "history", G_ACTION_GROUP (actions));

  g_signal_connect_object (rows, "setup", G_CALLBACK (on_setup_row), self, 0);
  g_signal_connect_object (rows, "bind", G_CALLBACK (on_bind_row), self, 0);
  g_signal_connect_object (rows, "unbind", G_CALLBACK (on_unbind_row), self, 0);
  gtk_list_view_set_factory (self->list, rows);

  g_signal_connect_object (headers, "setup", G_CALLBACK (on_setup_header), self, 0);
  g_signal_connect_object (headers, "bind", G_CALLBACK (on_bind_header), self, 0);
  gtk_list_view_set_header_factory (self->list, headers);
}


CallsHistoryBox *
calls_history_box_new (GListModel *model)
{
  return g_object_new (CALLS_TYPE_HISTORY_BOX,
                       "model", model,
                       NULL);
}
