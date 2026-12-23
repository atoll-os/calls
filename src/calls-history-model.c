/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-history-model.h"
#include "calls-util.h"

/*
 * CallsHistoryModel:
 *
 * The rows of the history: a list of CallsCallGroup, made of the call records. Every day is a
 * section of the list.
 *
 * It holds back what the user deleted as long as that can be undone.
 */

struct _CallsHistoryModel {
  GObject     parent_instance;

  GListModel *records;
  GPtrArray  *groups;
  GHashTable *hidden;
  gboolean    only_missed;
};

static void list_model_init (GListModelInterface *iface);
static void section_model_init (GtkSectionModelInterface *iface);

G_DEFINE_TYPE_WITH_CODE (CallsHistoryModel, calls_history_model, G_TYPE_OBJECT,
                         G_IMPLEMENT_INTERFACE (G_TYPE_LIST_MODEL, list_model_init)
                         G_IMPLEMENT_INTERFACE (GTK_TYPE_SECTION_MODEL, section_model_init))


static GType
get_item_type (GListModel *model)
{
  return CALLS_TYPE_CALL_GROUP;
}


static guint
get_n_items (GListModel *model)
{
  return CALLS_HISTORY_MODEL (model)->groups->len;
}


static gpointer
get_item (GListModel *model,
          guint       position)
{
  CallsHistoryModel *self = CALLS_HISTORY_MODEL (model);

  return position < self->groups->len ? g_object_ref (g_ptr_array_index (self->groups, position)) : NULL;
}


static void
list_model_init (GListModelInterface *iface)
{
  iface->get_item_type = get_item_type;
  iface->get_n_items = get_n_items;
  iface->get_item = get_item;
}


static gboolean
is_same_day (CallsHistoryModel *self,
             guint              a,
             guint              b)
{
  return calls_date_time_is_same_day (calls_call_group_get_time (g_ptr_array_index (self->groups, a)),
                                      calls_call_group_get_time (g_ptr_array_index (self->groups, b)));
}


static void
get_section (GtkSectionModel *model,
             guint            position,
             guint           *start,
             guint           *end)
{
  CallsHistoryModel *self = CALLS_HISTORY_MODEL (model);

  if (position >= self->groups->len) {
    *start = self->groups->len;
    *end = G_MAXUINT;
    return;
  }

  *start = position;
  while (*start > 0 && is_same_day (self, *start - 1, position))
    (*start)--;

  *end = position + 1;
  while (*end < self->groups->len && is_same_day (self, *end, position))
    (*end)++;
}


static void
section_model_init (GtkSectionModelInterface *iface)
{
  iface->get_section = get_section;
}


static gboolean
is_shown (CallsHistoryModel *self,
          CallsCallRecord   *record)
{
  g_autoptr (GDateTime) end = NULL;

  if (g_hash_table_contains (self->hidden, record))
    return FALSE;

  if (!self->only_missed)
    return TRUE;

  /* a call that still rings is not a missed one */
  g_object_get (record, "end", &end, NULL);
  return end && calls_call_record_get_kind (record) == CALLS_CALL_KIND_MISSED;
}


static GPtrArray *
make_groups (CallsHistoryModel *self)
{
  GPtrArray *groups = g_ptr_array_new_with_free_func ((GDestroyNotify) g_ptr_array_unref);
  guint n = g_list_model_get_n_items (self->records);
  g_autofree char *last_target = NULL;
  g_autoptr (GDateTime) last_time = NULL;
  GPtrArray *group = NULL;

  for (guint i = 0; i < n; i++) {
    g_autoptr (CallsCallRecord) record = g_list_model_get_item (self->records, i);
    g_autoptr (GDateTime) time = NULL;
    g_autofree char *target = NULL;

    if (!is_shown (self, record))
      continue;

    g_object_get (record, "target", &target, NULL);
    time = calls_call_record_dup_time (record);

    if (!group ||
        g_strcmp0 (target, last_target) != 0 ||
        !calls_date_time_is_same_day (time, last_time)) {
      group = g_ptr_array_new_with_free_func (g_object_unref);
      g_ptr_array_add (groups, group);
    }

    g_ptr_array_add (group, g_steal_pointer (&record));
    g_free (last_target);
    last_target = g_steal_pointer (&target);
    g_clear_pointer (&last_time, g_date_time_unref);
    last_time = g_steal_pointer (&time);
  }

  return groups;
}


/* Says only what is different, so that the list stays where it is */
static void
update (CallsHistoryModel *self,
        CallsCallRecord   *changed)
{
  g_autoptr (GPtrArray) groups = make_groups (self);
  guint start = 0, end = 0, n_old = self->groups->len, removed, added;

#define SAME(old, new) (calls_call_group_has_same_records (g_ptr_array_index (self->groups, (old)), \
                                                           g_ptr_array_index (groups, (new))) &&    \
                        !(changed && g_ptr_array_find (g_ptr_array_index (groups, (new)), changed, NULL)))

  while (start < n_old && start < groups->len && SAME (start, start))
    start++;
  while (end < n_old - start && end < groups->len - start && SAME (n_old - 1 - end, groups->len - 1 - end))
    end++;
#undef SAME

  removed = n_old - start - end;
  added = groups->len - start - end;
  if (removed == 0 && added == 0)
    return;

  if (removed > 0)
    g_ptr_array_remove_range (self->groups, start, removed);
  for (guint i = 0; i < added; i++)
    g_ptr_array_insert (self->groups, start + i,
                        calls_call_group_new (g_ptr_array_index (groups, start + i)));

  g_list_model_items_changed (G_LIST_MODEL (self), start, removed, added);
}


/* The records are there from the start of a call, and get to know how it went */
static void
on_record_changed (CallsHistoryModel *self,
                   GParamSpec        *pspec,
                   CallsCallRecord   *record)
{
  update (self, record);
}


static void
on_records_changed (CallsHistoryModel *self,
                    guint              position,
                    guint              removed,
                    guint              added)
{
  for (guint i = position; i < position + added; i++) {
    g_autoptr (CallsCallRecord) record = g_list_model_get_item (self->records, i);
    g_autoptr (GDateTime) end = NULL;

    g_object_get (record, "end", &end, NULL);
    if (end)
      continue;

    g_signal_connect_object (record, "notify::answered",
                             G_CALLBACK (on_record_changed), self, G_CONNECT_SWAPPED);
    g_signal_connect_object (record, "notify::end",
                             G_CALLBACK (on_record_changed), self, G_CONNECT_SWAPPED);
  }

  update (self, NULL);
}


static void
calls_history_model_finalize (GObject *object)
{
  CallsHistoryModel *self = CALLS_HISTORY_MODEL (object);

  g_clear_object (&self->records);
  g_clear_pointer (&self->groups, g_ptr_array_unref);
  g_clear_pointer (&self->hidden, g_hash_table_unref);

  G_OBJECT_CLASS (calls_history_model_parent_class)->finalize (object);
}


static void
calls_history_model_class_init (CallsHistoryModelClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = calls_history_model_finalize;
}


static void
calls_history_model_init (CallsHistoryModel *self)
{
  self->groups = g_ptr_array_new_with_free_func (g_object_unref);
  self->hidden = g_hash_table_new_full (NULL, NULL, g_object_unref, NULL);
}


/**
 * calls_history_model_new:
 * @records: a list of #CallsCallRecord, the newest first
 */
CallsHistoryModel *
calls_history_model_new (GListModel *records)
{
  CallsHistoryModel *self;

  g_return_val_if_fail (G_IS_LIST_MODEL (records), NULL);

  self = g_object_new (CALLS_TYPE_HISTORY_MODEL, NULL);
  self->records = g_object_ref (records);
  g_signal_connect_object (records, "items-changed",
                           G_CALLBACK (on_records_changed), self, G_CONNECT_SWAPPED);
  on_records_changed (self, 0, 0, g_list_model_get_n_items (records));

  return self;
}


void
calls_history_model_set_only_missed (CallsHistoryModel *self,
                                     gboolean           only_missed)
{
  g_return_if_fail (CALLS_IS_HISTORY_MODEL (self));

  if (self->only_missed == only_missed)
    return;

  self->only_missed = only_missed;
  update (self, NULL);
}


void
calls_history_model_hide (CallsHistoryModel *self,
                          CallsCallRecord   *record)
{
  g_return_if_fail (CALLS_IS_HISTORY_MODEL (self));

  if (g_hash_table_add (self->hidden, g_object_ref (record)))
    update (self, NULL);
}


void
calls_history_model_unhide (CallsHistoryModel *self,
                            CallsCallRecord   *record)
{
  g_return_if_fail (CALLS_IS_HISTORY_MODEL (self));

  if (g_hash_table_remove (self->hidden, record))
    update (self, NULL);
}


/* The titles of the sections, such as "Today", have to be made again */
void
calls_history_model_new_day (CallsHistoryModel *self)
{
  g_return_if_fail (CALLS_IS_HISTORY_MODEL (self));

  g_list_model_items_changed (G_LIST_MODEL (self), 0, self->groups->len, self->groups->len);
}
