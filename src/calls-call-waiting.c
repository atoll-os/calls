/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-call-waiting.h"

/**
 * SECTION:calls-call-waiting
 * @short_description: An interface for origins with call waiting
 * @Title: CallsCallWaiting
 *
 * Whether a second call gets through during a call is a setting of the line. The network keeps it, also for
 * another phone with the same SIM. So Calls keeps no copy: it asks when somebody wants to see the setting, and
 * changes it only when somebody asks for that.
 */

G_DEFINE_INTERFACE (CallsCallWaiting, calls_call_waiting, G_TYPE_OBJECT)

enum {
  ANSWERED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];


static void
calls_call_waiting_default_init (CallsCallWaitingInterface *iface)
{
  /**
   * CallsCallWaiting::call-waiting-answered:
   * @self: a #CallsCallWaiting
   *
   * The network has answered a query or a change, whether it did what was asked or not.
   * calls_call_waiting_get_state() has what is the case now.
   */
  signals[ANSWERED] =
    g_signal_new ("call-waiting-answered",
                  CALLS_TYPE_CALL_WAITING,
                  G_SIGNAL_RUN_LAST,
                  0, NULL, NULL, NULL,
                  G_TYPE_NONE, 0);
}


/**
 * calls_call_waiting_get_state:
 * @self: a #CallsCallWaiting
 *
 * Returns: What the network answered last
 */
CallsCallWaitingState
calls_call_waiting_get_state (CallsCallWaiting *self)
{
  g_return_val_if_fail (CALLS_IS_CALL_WAITING (self), CALLS_CALL_WAITING_STATE_UNKNOWN);

  return CALLS_CALL_WAITING_GET_IFACE (self)->get_state (self);
}


/**
 * calls_call_waiting_query:
 * @self: a #CallsCallWaiting
 *
 * Ask the network whether call waiting is on
 */
void
calls_call_waiting_query (CallsCallWaiting *self)
{
  g_return_if_fail (CALLS_IS_CALL_WAITING (self));

  CALLS_CALL_WAITING_GET_IFACE (self)->query (self);
}


/**
 * calls_call_waiting_set_enabled:
 * @self: a #CallsCallWaiting
 * @enabled: whether a second call should come in
 *
 * Change the setting in the network
 */
void
calls_call_waiting_set_enabled (CallsCallWaiting *self,
                                gboolean          enabled)
{
  g_return_if_fail (CALLS_IS_CALL_WAITING (self));

  CALLS_CALL_WAITING_GET_IFACE (self)->set_enabled (self, enabled);
}


/**
 * calls_call_waiting_answered:
 * @self: a #CallsCallWaiting
 *
 * For implementations: emit #CallsCallWaiting::call-waiting-answered
 */
void
calls_call_waiting_answered (CallsCallWaiting *self)
{
  g_return_if_fail (CALLS_IS_CALL_WAITING (self));

  g_signal_emit (self, signals[ANSWERED], 0);
}
