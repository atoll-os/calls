/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-call-group.h"
#include "calls-util.h"

#include <glib/gi18n.h>

/*
 * CallsCallGroup:
 *
 * Calls with one number, one after the other on the same day: one row of the history.
 */

struct _CallsCallGroup {
  GObject    parent_instance;

  GPtrArray *records; /* newest first, at least one */
  char      *target;
  char      *protocol;
  GDateTime *time;    /* of the newest, local */
};

G_DEFINE_TYPE (CallsCallGroup, calls_call_group, G_TYPE_OBJECT)


CallsCallKind
calls_call_record_get_kind (CallsCallRecord *record)
{
  g_autoptr (GDateTime) answered = NULL;
  gboolean inbound, blocked;

  g_object_get (record, "inbound", &inbound, "answered", &answered, "blocked", &blocked, NULL);

  if (blocked)
    return CALLS_CALL_KIND_BLOCKED;

  if (inbound)
    return answered ? CALLS_CALL_KIND_INCOMING : CALLS_CALL_KIND_MISSED;

  return answered ? CALLS_CALL_KIND_OUTGOING : CALLS_CALL_KIND_NOT_ANSWERED;
}


/* When the call was over; as long as it is not, when it began */
GDateTime *
calls_call_record_dup_time (CallsCallRecord *record)
{
  g_autoptr (GDateTime) start = NULL;
  g_autoptr (GDateTime) end = NULL;

  g_object_get (record, "start", &start, "end", &end, NULL);

  if (end || start)
    return g_date_time_to_local (end ? end : start);

  return g_date_time_new_from_unix_local (0);
}


/* How long the two talked, 0 if they did not */
GTimeSpan
calls_call_record_get_duration (CallsCallRecord *record)
{
  g_autoptr (GDateTime) answered = NULL;
  g_autoptr (GDateTime) end = NULL;

  g_object_get (record, "answered", &answered, "end", &end, NULL);

  return answered && end ? MAX (0, g_date_time_difference (end, answered)) : 0;
}


const char *
calls_call_kind_get_icon_name (CallsCallKind kind)
{
  if (kind == CALLS_CALL_KIND_BLOCKED)
    return "action-unavailable-symbolic";

  return get_call_icon_symbolic_name (kind == CALLS_CALL_KIND_INCOMING || kind == CALLS_CALL_KIND_MISSED,
                                      kind == CALLS_CALL_KIND_MISSED || kind == CALLS_CALL_KIND_NOT_ANSWERED);
}


const char *
calls_call_kind_to_string (CallsCallKind kind)
{
  switch (kind) {
  case CALLS_CALL_KIND_INCOMING:
    /* Translators: a call in the history that came in and was answered */
    return _("Incoming");
  case CALLS_CALL_KIND_MISSED:
    /* Translators: a call in the history that came in and was not answered */
    return _("Missed");
  case CALLS_CALL_KIND_OUTGOING:
    /* Translators: a call in the history to somebody who answered it */
    return _("Outgoing");
  case CALLS_CALL_KIND_NOT_ANSWERED:
    /* Translators: a call in the history to somebody who did not answer it */
    return _("Not answered");
  case CALLS_CALL_KIND_BLOCKED:
    /* Translators: a call in the history that was declined because the user blocked its number */
    return _("Blocked");
  default:
    g_return_val_if_reached ("");
  }
}


static void
calls_call_group_finalize (GObject *object)
{
  CallsCallGroup *self = CALLS_CALL_GROUP (object);

  g_clear_pointer (&self->records, g_ptr_array_unref);
  g_clear_pointer (&self->target, g_free);
  g_clear_pointer (&self->protocol, g_free);
  g_clear_pointer (&self->time, g_date_time_unref);

  G_OBJECT_CLASS (calls_call_group_parent_class)->finalize (object);
}


static void
calls_call_group_class_init (CallsCallGroupClass *klass)
{
  G_OBJECT_CLASS (klass)->finalize = calls_call_group_finalize;
}


static void
calls_call_group_init (CallsCallGroup *self)
{
}


/**
 * calls_call_group_new:
 * @records: (element-type CallsCallRecord): the calls, the newest first
 */
CallsCallGroup *
calls_call_group_new (GPtrArray *records)
{
  CallsCallGroup *self;

  g_return_val_if_fail (records && records->len > 0, NULL);

  self = g_object_new (CALLS_TYPE_CALL_GROUP, NULL);
  self->records = g_ptr_array_ref (records);
  self->time = calls_call_record_dup_time (g_ptr_array_index (records, 0));
  g_object_get (g_ptr_array_index (records, 0),
                "target", &self->target,
                "protocol", &self->protocol,
                NULL);

  return self;
}


guint
calls_call_group_get_n_records (CallsCallGroup *self)
{
  g_return_val_if_fail (CALLS_IS_CALL_GROUP (self), 0);

  return self->records->len;
}


/* Returns: (transfer none): 0 is the newest call */
CallsCallRecord *
calls_call_group_get_record (CallsCallGroup *self,
                             guint           index)
{
  g_return_val_if_fail (CALLS_IS_CALL_GROUP (self), NULL);
  g_return_val_if_fail (index < self->records->len, NULL);

  return g_ptr_array_index (self->records, index);
}


const char *
calls_call_group_get_target (CallsCallGroup *self)
{
  g_return_val_if_fail (CALLS_IS_CALL_GROUP (self), NULL);

  return self->target;
}


const char *
calls_call_group_get_protocol (CallsCallGroup *self)
{
  g_return_val_if_fail (CALLS_IS_CALL_GROUP (self), NULL);

  return self->protocol;
}


GDateTime *
calls_call_group_get_time (CallsCallGroup *self)
{
  g_return_val_if_fail (CALLS_IS_CALL_GROUP (self), NULL);

  return self->time;
}


/* Returns: (transfer floating): the IDs of the records in the database, "au" */
GVariant *
calls_call_group_get_ids (CallsCallGroup *self)
{
  GVariantBuilder builder;

  g_return_val_if_fail (CALLS_IS_CALL_GROUP (self), NULL);

  g_variant_builder_init (&builder, G_VARIANT_TYPE ("au"));
  for (guint i = 0; i < self->records->len; i++) {
    guint id;

    g_object_get (g_ptr_array_index (self->records, i), "id", &id, NULL);
    g_variant_builder_add (&builder, "u", id);
  }

  return g_variant_builder_end (&builder);
}


gboolean
calls_call_group_has_same_records (CallsCallGroup *self,
                                   GPtrArray      *records)
{
  g_return_val_if_fail (CALLS_IS_CALL_GROUP (self), FALSE);

  if (self->records->len != records->len)
    return FALSE;

  for (guint i = 0; i < records->len; i++)
    if (g_ptr_array_index (self->records, i) != g_ptr_array_index (records, i))
      return FALSE;

  return TRUE;
}
