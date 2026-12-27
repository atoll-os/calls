/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* A second call with a modem, as far as that goes without one: a stand-in for ModemManager on a bus of its own
 * has a modem with a SIM and two calls. It does with them what ModemManager 1.24 does, and counts what Calls
 * asks for. What a network says to that is for a phone to show. */

#include "calls-call-waiting.h"
#include "calls-message-source.h"
#include "calls-mm-call.h"
#include "calls-mm-origin.h"
#include "calls-origin.h"

#include <libmm-glib.h>

#define MM_PATH "/org/freedesktop/ModemManager1"

typedef struct {
  GTestDBus                *dbus;
  GDBusConnection          *server;
  GDBusConnection          *client;
  GDBusObjectManagerServer *objects;
  MmGdbusModemVoice        *voice;
  MmGdbusSim               *sim;
  MmGdbusCall              *mm_calls[2];
  MMManager                *manager;
  CallsMMOrigin            *origin;
  CallsCall                *calls[2];
  guint                     n_calls;

  gboolean                  call_waiting; /* in the network */
  gboolean                  refuse;
  guint                     n_queries;
  guint                     n_setups;
  guint                     n_holds;
  guint                     n_replaces;
  guint                     n_accepts;
  guint                     n_hang_ups;
  guint                     n_answers;
  guint                     n_errors;
} Fixture;


static void
set_mm_state (MmGdbusCall *call,
              MMCallState  state)
{
  MMCallState old = mm_gdbus_call_get_state (call);

  mm_gdbus_call_set_state (call, state);
  g_dbus_interface_skeleton_flush (G_DBUS_INTERFACE_SKELETON (call));
  mm_gdbus_call_emit_state_changed (call, old, state, MM_CALL_STATE_REASON_UNKNOWN);
}


static gboolean
refuse (Fixture               *f,
        GDBusMethodInvocation *invocation)
{
  if (f->refuse)
    g_dbus_method_invocation_return_dbus_error (invocation, "org.freedesktop.ModemManager1.Error.Core.Failed", "No");

  return f->refuse;
}


static gboolean
on_query (MmGdbusModemVoice     *voice,
          GDBusMethodInvocation *invocation,
          Fixture               *f)
{
  f->n_queries++;
  if (!refuse (f, invocation))
    mm_gdbus_modem_voice_complete_call_waiting_query (voice, invocation, f->call_waiting);

  return TRUE;
}


static gboolean
on_setup (MmGdbusModemVoice     *voice,
          GDBusMethodInvocation *invocation,
          gboolean               enable,
          Fixture               *f)
{
  f->n_setups++;
  if (refuse (f, invocation))
    return TRUE;

  f->call_waiting = enable;
  mm_gdbus_modem_voice_complete_call_waiting_setup (voice, invocation);

  return TRUE;
}


/* The active calls get @state, and the one that waits is answered */
static void
answer_waiting (Fixture     *f,
                MMCallState  state)
{
  for (guint i = 0; i < f->n_calls; i++) {
    MMCallState old = mm_gdbus_call_get_state (f->mm_calls[i]);

    if (old == MM_CALL_STATE_ACTIVE)
      set_mm_state (f->mm_calls[i], state);
    else if (old == MM_CALL_STATE_WAITING || old == MM_CALL_STATE_HELD)
      set_mm_state (f->mm_calls[i], MM_CALL_STATE_ACTIVE);
  }
}


static gboolean
on_hold_and_accept (MmGdbusModemVoice     *voice,
                    GDBusMethodInvocation *invocation,
                    Fixture               *f)
{
  f->n_holds++;
  if (refuse (f, invocation))
    return TRUE;

  answer_waiting (f, MM_CALL_STATE_HELD);
  mm_gdbus_modem_voice_complete_hold_and_accept (voice, invocation);

  return TRUE;
}


static gboolean
on_hangup_and_accept (MmGdbusModemVoice     *voice,
                      GDBusMethodInvocation *invocation,
                      Fixture               *f)
{
  f->n_replaces++;
  if (refuse (f, invocation))
    return TRUE;

  answer_waiting (f, MM_CALL_STATE_TERMINATED);
  mm_gdbus_modem_voice_complete_hangup_and_accept (voice, invocation);

  return TRUE;
}


static gboolean
on_list_calls (MmGdbusModemVoice     *voice,
               GDBusMethodInvocation *invocation,
               Fixture               *f)
{
  mm_gdbus_modem_voice_complete_list_calls (voice, invocation, mm_gdbus_modem_voice_get_calls (voice));

  return TRUE;
}


static gboolean
on_delete_call (MmGdbusModemVoice     *voice,
                GDBusMethodInvocation *invocation,
                const char            *path,
                Fixture               *f)
{
  mm_gdbus_modem_voice_complete_delete_call (voice, invocation);

  return TRUE;
}


static gboolean
on_accept (MmGdbusCall           *call,
           GDBusMethodInvocation *invocation,
           Fixture               *f)
{
  f->n_accepts++;
  set_mm_state (call, MM_CALL_STATE_ACTIVE);
  mm_gdbus_call_complete_accept (call, invocation);

  return TRUE;
}


static gboolean
on_hangup (MmGdbusCall           *call,
           GDBusMethodInvocation *invocation,
           Fixture               *f)
{
  f->n_hang_ups++;
  set_mm_state (call, MM_CALL_STATE_TERMINATED);
  mm_gdbus_call_complete_hangup (call, invocation);

  return TRUE;
}


static gboolean
on_timeout (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}


/* Long enough for a few messages over the bus. A test that waits for something uses WAIT_FOR */
static void
spin (guint ms)
{
  gboolean done = FALSE;

  g_timeout_add (ms, on_timeout, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
}

#define WAIT_FOR(condition) G_STMT_START {                              \
  gint64 end = g_get_monotonic_time () + 20 * G_TIME_SPAN_SECOND;       \
  while (!(condition) && g_get_monotonic_time () < end)                 \
    spin (10);                                                          \
  g_assert_true (condition);                                            \
} G_STMT_END


static void
on_name_acquired (GDBusConnection *connection,
                  const char      *name,
                  gpointer         data)
{
  *(gboolean *) data = TRUE;
}


static void
on_manager_new (GObject      *source,
                GAsyncResult *res,
                gpointer      data)
{
  g_autoptr (GError) error = NULL;

  *(MMManager **) data = mm_manager_new_finish (res, &error);
  g_assert_no_error (error);
}


static void
on_answered (CallsCallWaiting *origin,
             Fixture          *f)
{
  f->n_answers++;
}


static void
on_call_added (CallsOrigin *origin,
               CallsCall   *call,
               Fixture     *f)
{
  g_assert_cmpuint (f->n_calls, <, G_N_ELEMENTS (f->calls));
  f->calls[f->n_calls++] = g_object_ref (call);
}


static void
on_message (CallsMessageSource *call,
            const char         *text,
            int                 type,
            Fixture            *f)
{
  f->n_errors++;
}


static CallsCall *
add_call (Fixture     *f,
          MMCallState  state)
{
  guint n = f->n_calls;
  g_autofree char *path = g_strdup_printf (MM_PATH "/Call/%u", n);
  const char *paths[] = { MM_PATH "/Call/0", n ? path : NULL, NULL };
  MmGdbusCall *call = mm_gdbus_call_skeleton_new ();
  g_autoptr (GError) error = NULL;

  mm_gdbus_call_set_state (call, state);
  mm_gdbus_call_set_direction (call, MM_CALL_DIRECTION_INCOMING);
  mm_gdbus_call_set_number (call, n ? "+4915550102" : "+4915550101");
  g_signal_connect (call, "handle-accept", G_CALLBACK (on_accept), f);
  g_signal_connect (call, "handle-hangup", G_CALLBACK (on_hangup), f);
  g_dbus_interface_skeleton_export (G_DBUS_INTERFACE_SKELETON (call), f->server, path, &error);
  g_assert_no_error (error);
  f->mm_calls[n] = call;

  mm_gdbus_modem_voice_set_calls (f->voice, paths);
  g_dbus_interface_skeleton_flush (G_DBUS_INTERFACE_SKELETON (f->voice));
  mm_gdbus_modem_voice_emit_call_added (f->voice, path);
  WAIT_FOR (f->n_calls == n + 1);
  g_signal_connect (f->calls[n], "message", G_CALLBACK (on_message), f);

  return f->calls[n];
}


static void
set_up (Fixture       *f,
        gconstpointer  unused)
{
  const char *none[] = { NULL };
  const GDBusConnectionFlags flags = G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
                                     G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION;
  MmGdbusModem *modem = mm_gdbus_modem_skeleton_new ();
  g_autoptr (MmGdbusObjectSkeleton) object = mm_gdbus_object_skeleton_new (MM_PATH "/Modem/0");
  g_autoptr (GError) error = NULL;
  g_autolist (GDBusObject) found = NULL;
  gboolean acquired = FALSE;

  f->dbus = g_test_dbus_new (G_TEST_DBUS_NONE);
  g_test_dbus_up (f->dbus);
  f->server = g_dbus_connection_new_for_address_sync (g_test_dbus_get_bus_address (f->dbus), flags, NULL, NULL, &error);
  g_assert_no_error (error);
  f->client = g_dbus_connection_new_for_address_sync (g_test_dbus_get_bus_address (f->dbus), flags, NULL, NULL, &error);
  g_assert_no_error (error);
  g_dbus_connection_set_exit_on_close (f->server, FALSE);
  g_dbus_connection_set_exit_on_close (f->client, FALSE);

  f->sim = mm_gdbus_sim_skeleton_new ();
  mm_gdbus_sim_set_imsi (f->sim, "262990000000000");
  mm_gdbus_sim_set_emergency_numbers (f->sim, none);
  g_dbus_interface_skeleton_export (G_DBUS_INTERFACE_SKELETON (f->sim), f->server, MM_PATH "/SIM/0", &error);
  g_assert_no_error (error);

  mm_gdbus_modem_set_sim (modem, MM_PATH "/SIM/0");
  mm_gdbus_modem_set_model (modem, "Test");
  mm_gdbus_modem_set_manufacturer (modem, "Test");
  f->voice = mm_gdbus_modem_voice_skeleton_new ();
  mm_gdbus_modem_voice_set_calls (f->voice, none);
  g_signal_connect (f->voice, "handle-call-waiting-query", G_CALLBACK (on_query), f);
  g_signal_connect (f->voice, "handle-call-waiting-setup", G_CALLBACK (on_setup), f);
  g_signal_connect (f->voice, "handle-hold-and-accept", G_CALLBACK (on_hold_and_accept), f);
  g_signal_connect (f->voice, "handle-hangup-and-accept", G_CALLBACK (on_hangup_and_accept), f);
  g_signal_connect (f->voice, "handle-list-calls", G_CALLBACK (on_list_calls), f);
  g_signal_connect (f->voice, "handle-delete-call", G_CALLBACK (on_delete_call), f);
  mm_gdbus_object_skeleton_set_modem (object, modem);
  g_object_unref (modem);
  mm_gdbus_object_skeleton_set_modem_voice (object, f->voice);

  f->objects = g_dbus_object_manager_server_new (MM_PATH);
  g_dbus_object_manager_server_export (f->objects, G_DBUS_OBJECT_SKELETON (object));
  g_dbus_object_manager_server_set_connection (f->objects, f->server);
  g_bus_own_name_on_connection (f->server, "org.freedesktop.ModemManager1", G_BUS_NAME_OWNER_FLAGS_NONE,
                                on_name_acquired, NULL, &acquired, NULL);
  WAIT_FOR (acquired);

  mm_manager_new (f->client, G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_DO_NOT_AUTO_START, NULL, on_manager_new, &f->manager);
  WAIT_FOR (f->manager);
  found = g_dbus_object_manager_get_objects (G_DBUS_OBJECT_MANAGER (f->manager));
  g_assert_cmpuint (g_list_length (found), ==, 1);

  /* the network has it on, as most do */
  f->call_waiting = TRUE;
  f->origin = calls_mm_origin_new (MM_OBJECT (found->data), "test");
  g_signal_connect (f->origin, "call-added", G_CALLBACK (on_call_added), f);
  g_signal_connect (f->origin, "call-waiting-answered", G_CALLBACK (on_answered), f);
  spin (300);
}


static void
tear_down (Fixture       *f,
           gconstpointer  unused)
{
  for (guint i = 0; i < f->n_calls; i++) {
    g_clear_object (&f->calls[i]);
    g_clear_object (&f->mm_calls[i]);
  }
  g_clear_object (&f->origin);
  g_clear_object (&f->manager);
  spin (50);
  g_clear_object (&f->objects);
  g_clear_object (&f->voice);
  g_clear_object (&f->sim);
  g_clear_object (&f->client);
  g_clear_object (&f->server);
  g_test_dbus_stop (f->dbus);
  g_clear_object (&f->dbus);
}


/* Calls turned it off in the network whenever it started */
static void
test_left_alone (Fixture       *f,
                 gconstpointer  unused)
{
  add_call (f, MM_CALL_STATE_ACTIVE);
  spin (300);
  g_assert_cmpuint (f->n_setups, ==, 0);
  g_assert_true (f->call_waiting);
  /* and does not ask either, before somebody wants to know */
  g_assert_cmpuint (f->n_queries, ==, 0);
}


static void
test_setting (Fixture       *f,
              gconstpointer  unused)
{
  CallsCallWaiting *line = CALLS_CALL_WAITING (f->origin);

  g_assert_cmpint (calls_call_waiting_get_state (line), ==, CALLS_CALL_WAITING_STATE_UNKNOWN);
  calls_call_waiting_query (line);
  WAIT_FOR (f->n_answers == 1);
  g_assert_cmpint (calls_call_waiting_get_state (line), ==, CALLS_CALL_WAITING_STATE_ON);
  g_assert_cmpuint (f->n_setups, ==, 0);

  calls_call_waiting_set_enabled (line, FALSE);
  WAIT_FOR (f->n_answers == 2);
  g_assert_false (f->call_waiting);
  g_assert_cmpint (calls_call_waiting_get_state (line), ==, CALLS_CALL_WAITING_STATE_OFF);

  calls_call_waiting_set_enabled (line, TRUE);
  WAIT_FOR (f->n_answers == 3);
  g_assert_true (f->call_waiting);

  /* the network says no: it stays as it was */
  f->refuse = TRUE;
  g_test_expect_message ("CallsMMOrigin", G_LOG_LEVEL_MESSAGE, "Could not change call waiting*");
  calls_call_waiting_set_enabled (line, FALSE);
  WAIT_FOR (f->n_answers == 4);
  g_test_assert_expected_messages ();
  g_assert_cmpint (calls_call_waiting_get_state (line), ==, CALLS_CALL_WAITING_STATE_ON);

  calls_call_waiting_query (line);
  WAIT_FOR (f->n_answers == 5);
  g_assert_cmpint (calls_call_waiting_get_state (line), ==, CALLS_CALL_WAITING_STATE_UNKNOWN);
}


static void
test_hold_and_answer (Fixture       *f,
                      gconstpointer  unused)
{
  CallsCall *one = add_call (f, MM_CALL_STATE_ACTIVE);
  CallsCall *two = add_call (f, MM_CALL_STATE_WAITING);

  g_assert_cmpint (calls_call_get_state (two), ==, CALLS_CALL_STATE_INCOMING);
  calls_call_answer (two);
  WAIT_FOR (calls_call_get_state (two) == CALLS_CALL_STATE_ACTIVE);
  g_assert_cmpint (calls_call_get_state (one), ==, CALLS_CALL_STATE_HELD);
  g_assert_cmpuint (f->n_holds, ==, 1);
  g_assert_cmpuint (f->n_accepts + f->n_replaces + f->n_hang_ups, ==, 0);

  /* and back */
  calls_call_set_hold (one, FALSE);
  WAIT_FOR (calls_call_get_state (one) == CALLS_CALL_STATE_ACTIVE);
  WAIT_FOR (calls_call_get_state (two) == CALLS_CALL_STATE_HELD);
  g_assert_cmpuint (f->n_holds, ==, 2);
}


static void
test_hang_up_and_answer (Fixture       *f,
                         gconstpointer  unused)
{
  CallsCall *one = add_call (f, MM_CALL_STATE_ACTIVE);
  CallsCall *two = add_call (f, MM_CALL_STATE_WAITING);

  g_assert_true (calls_call_can_hang_up_and_answer (two));
  calls_call_hang_up_and_answer (two);
  WAIT_FOR (calls_call_get_state (two) == CALLS_CALL_STATE_ACTIVE);
  g_assert_cmpint (calls_call_get_state (one), ==, CALLS_CALL_STATE_DISCONNECTED);
  g_assert_cmpuint (f->n_replaces, ==, 1);
  g_assert_cmpuint (f->n_accepts + f->n_holds + f->n_hang_ups, ==, 0);
}


/* The first call ended while the finger was on its way */
static void
test_not_waiting_any_more (Fixture       *f,
                           gconstpointer  unused)
{
  CallsCall *one = add_call (f, MM_CALL_STATE_ACTIVE);
  CallsCall *two = add_call (f, MM_CALL_STATE_WAITING);

  set_mm_state (f->mm_calls[0], MM_CALL_STATE_TERMINATED);
  set_mm_state (f->mm_calls[1], MM_CALL_STATE_RINGING_IN);
  WAIT_FOR (calls_call_get_state (one) == CALLS_CALL_STATE_DISCONNECTED);
  spin (100);
  calls_call_hang_up_and_answer (two);
  WAIT_FOR (calls_call_get_state (two) == CALLS_CALL_STATE_ACTIVE);
  g_assert_cmpuint (f->n_accepts, ==, 1);
  g_assert_cmpuint (f->n_replaces, ==, 0);
}


static void
test_decline (Fixture       *f,
              gconstpointer  unused)
{
  CallsCall *one = add_call (f, MM_CALL_STATE_ACTIVE);
  CallsCall *two = add_call (f, MM_CALL_STATE_WAITING);

  calls_call_hang_up (two);
  WAIT_FOR (calls_call_get_state (two) == CALLS_CALL_STATE_DISCONNECTED);
  g_assert_cmpint (calls_call_get_state (one), ==, CALLS_CALL_STATE_ACTIVE);
  g_assert_cmpuint (f->n_hang_ups, ==, 1);
  g_assert_cmpuint (f->n_accepts + f->n_holds + f->n_replaces, ==, 0);
}


/* Both calls stay as they are, and the user is told */
static void
test_refused (Fixture       *f,
              gconstpointer  unused)
{
  CallsCall *one = add_call (f, MM_CALL_STATE_ACTIVE);
  CallsCall *two = add_call (f, MM_CALL_STATE_WAITING);

  f->refuse = TRUE;
  g_test_expect_message ("CallsMMCall", G_LOG_LEVEL_WARNING, "Error hanging up and accepting*");
  calls_call_hang_up_and_answer (two);
  WAIT_FOR (f->n_errors == 1);
  g_test_assert_expected_messages ();
  g_assert_cmpint (calls_call_get_state (one), ==, CALLS_CALL_STATE_ACTIVE);
  g_assert_cmpint (calls_call_get_state (two), ==, CALLS_CALL_STATE_INCOMING);
}


int
main (int   argc,
      char *argv[])
{
  g_test_init (&argc, &argv, NULL);

#define ADD(name, function) \
  g_test_add ("/Calls/MM/" name, Fixture, NULL, set_up, function, tear_down)

  ADD ("left_alone", test_left_alone);
  ADD ("setting", test_setting);
  ADD ("hold_and_answer", test_hold_and_answer);
  ADD ("hang_up_and_answer", test_hang_up_and_answer);
  ADD ("not_waiting_any_more", test_not_waiting_any_more);
  ADD ("decline", test_decline);
  ADD ("refused", test_refused);

  return g_test_run ();
}
