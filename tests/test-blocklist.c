/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* Blocked numbers, with calls of the dummy provider. All numbers are invented.
 *
 * Whoever could ring, notify or show a call listens to the manager's "ui-call-added" or to its list of
 * calls, so a call that is in neither is silent.
 */

#include "calls-blocklist.h"
#include "calls-call-group.h"
#include "calls-call-record.h"
#include "calls-manager.h"
#include "calls-plugin-manager.h"
#include "calls-record-store.h"
#include "calls-ringer.h"
#include "calls-settings.h"
#include "calls-ui-call-data.h"
#include "calls-util.h"
#include "mock-call.h"

#include <glib/gstdio.h>
#include <gmodule.h>
#include <gom/gom.h>
#include <gtk/gtk.h>

typedef struct {
  CallsManager  *manager;
  CallsOrigin   *origin;
  CallsRinger   *ringer;
  CallsSettings *settings;
  CallsCall     *call;          /* the last one of the provider */
  guint          n_announced;
  guint          n_blocked;
  guint          n_missed;      /* over without being announced */
  gboolean       rang;
} Fixture;

/* From the dummy provider, which is a plugin and not linked */
static void (*create_inbound) (CallsOrigin *origin,
                               const char  *number);


static gboolean
on_timeout (gpointer data)
{
  *(gboolean *) data = TRUE;
  return G_SOURCE_REMOVE;
}


static void
spin (guint ms)
{
  gboolean done = FALSE;

  g_timeout_add (ms, on_timeout, &done);
  while (!done)
    g_main_context_iteration (NULL, TRUE);
}


static void
on_origin_call_added (Fixture   *fixture,
                      CallsCall *call)
{
  g_set_object (&fixture->call, call);
}


static void
on_ui_call_added (Fixture *fixture)
{
  fixture->n_announced++;
}


static void
on_unannounced_call (Fixture   *fixture,
                     CallsCall *call,
                     gboolean   blocked)
{
  if (blocked)
    fixture->n_blocked++;
  else
    fixture->n_missed++;
}


static void
on_ringer_state (Fixture *fixture)
{
  if (calls_ringer_get_state (fixture->ringer) != CALLS_RING_STATE_INACTIVE)
    fixture->rang = TRUE;
}


static void
set_up (Fixture       *fixture,
        gconstpointer  unused)
{
  const char *none[] = { NULL };
  g_autoptr (GError) error = NULL;

  fixture->settings = calls_settings_get_default ();
  calls_settings_set_blocked_numbers (fixture->settings, none);
  calls_settings_set_last_emergency_call (fixture->settings, 0);
  calls_settings_set_country_code (fixture->settings, "de");

  fixture->manager = calls_manager_get_default ();
  g_assert_true (calls_plugin_manager_load_plugin (calls_plugin_manager_get_default (), "dummy", &error));
  g_assert_no_error (error);
  if (!create_inbound) {
    g_autofree char *path = g_build_filename (g_getenv ("CALLS_PLUGIN_DIR"), "provider", "dummy", "libdummy.so", NULL);
    GModule *plugin = g_module_open (path, 0);

    g_assert_nonnull (plugin);
    g_assert_true (g_module_symbol (plugin, "calls_dummy_origin_create_inbound", (gpointer *) &create_inbound));
  }
  fixture->origin = g_list_model_get_item (calls_manager_get_origins (fixture->manager), 0);
  g_assert_nonnull (fixture->origin);
  fixture->ringer = calls_ringer_new ();

  g_signal_connect_swapped (fixture->origin, "call-added", G_CALLBACK (on_origin_call_added), fixture);
  g_signal_connect_swapped (fixture->manager, "ui-call-added", G_CALLBACK (on_ui_call_added), fixture);
  g_signal_connect_swapped (fixture->manager, "unannounced-call", G_CALLBACK (on_unannounced_call), fixture);
  g_signal_connect_swapped (fixture->ringer, "notify::state", G_CALLBACK (on_ringer_state), fixture);
}


static void
tear_down (Fixture       *fixture,
           gconstpointer  unused)
{
  if (calls_call_get_state (fixture->call) != CALLS_CALL_STATE_DISCONNECTED)
    calls_call_hang_up (fixture->call);
  /* the manager keeps a call for three seconds */
  while (calls_manager_get_calls (fixture->manager))
    spin (100);

  g_signal_handlers_disconnect_by_data (fixture->origin, fixture);
  g_signal_handlers_disconnect_by_data (fixture->manager, fixture);
  g_clear_object (&fixture->call);
  g_clear_object (&fixture->ringer);
  g_clear_object (&fixture->origin);
}


static void
receive_call (Fixture    *fixture,
              const char *number)
{
  fixture->n_announced = fixture->n_blocked = fixture->n_missed = 0;
  fixture->rang = FALSE;
  create_inbound (fixture->origin, number);
}


static void
assert_declined (Fixture *fixture,
                 guint    n_calls)
{
  g_autoptr (GList) calls = calls_manager_get_calls (fixture->manager);

  g_assert_cmpuint (fixture->n_announced, ==, 0);
  g_assert_cmpuint (g_list_length (calls), ==, n_calls);
  g_assert_cmpuint (fixture->n_blocked, ==, 1);
  g_assert_cmpuint (fixture->n_missed, ==, 0);
  g_assert_false (fixture->rang);
  g_assert_cmpint (calls_call_get_state (fixture->call), ==, CALLS_CALL_STATE_DISCONNECTED);
}


static void
assert_rings (Fixture *fixture)
{
  g_assert_cmpuint (fixture->n_announced, ==, 1);
  g_assert_cmpuint (fixture->n_blocked, ==, 0);
  g_assert_true (fixture->rang);
  g_assert_cmpint (calls_call_get_state (fixture->call), ==, CALLS_CALL_STATE_INCOMING);
}


static void
test_normalize (void)
{
  static const struct { const char *number, *country, *wanted; } numbers[] = {
    { "030 23125 001", "de", "+493023125001" },
    { "+49 30 23125 001", "de", "+493023125001" },
    { "0049 (30) 23125-001", "DE", "+493023125001" },
    { "+49 (0)30 23125 001", "de", "+493023125001" },
    { "\u2066+49 30 23125001\u2069", "", "+493023125001" },
    { "0155 5010 0123", "de", "+4915550100123" },
    /* it needs a country */
    { "030 23125 001", "", "03023125001" },
    { "030 23125 001", NULL, "03023125001" },
    { "030 23125 001", "at", "+433023125001" },
    /* nobody dials it like that, so it may be something else */
    { "4930 23125 001", "de", "493023125001" },
    { "30 23125 001", "de", "3023125001" },
    /* short, a code, an address, a name */
    { "22044", "de", "22044" },
    { "*100#", "de", "*100#" },
    { "sip:alice@example.org", "de", "sip:alice@example.org" },
    { "Example", "de", "Example" },
  };

  for (guint i = 0; i < G_N_ELEMENTS (numbers); i++) {
    g_autofree char *normalized = calls_blocklist_normalize (numbers[i].number, numbers[i].country);

    if (g_str_equal (numbers[i].number, "22044"))
      g_assert_true (g_str_has_suffix (normalized, numbers[i].wanted));
    else
      g_assert_cmpstr (normalized, ==, numbers[i].wanted);
  }
}


static void
test_list (Fixture       *fixture,
           gconstpointer  unused)
{
  g_auto (GStrv) numbers = NULL;
  const char *emergency[] = { "112", "1 1 2", "911", "110", "123", "456" };

  calls_blocklist_add ("030 23125 001");
  calls_blocklist_add ("+493023125001");
  calls_blocklist_add ("+49 155 5010 0123");
  calls_blocklist_add ("sip:alice@example.org");
  numbers = calls_settings_get_blocked_numbers (fixture->settings);
  g_assert_cmpuint (g_strv_length (numbers), ==, 3);
  g_assert_cmpstr (numbers[0], ==, "+493023125001");
  g_assert_true (calls_blocklist_contains ("0049 30 23125001"));

  calls_blocklist_remove ("030-23125001");
  g_assert_false (calls_blocklist_contains ("+493023125001"));
  g_assert_true (calls_blocklist_contains ("0155 50100123"));
  g_assert_true (calls_blocklist_contains ("sip:alice@example.org"));
  g_assert_false (calls_blocklist_contains ("sip:bob@example.org"));

  /* the last two are the ones of the dummy provider's SIM */
  for (guint i = 0; i < G_N_ELEMENTS (emergency); i++)
    g_assert_false (calls_blocklist_can_block (emergency[i]));
  g_assert_false (calls_blocklist_can_block (NULL));
  g_assert_false (calls_blocklist_can_block (""));
  g_assert_true (calls_blocklist_can_block ("030 112"));

  receive_call (fixture, "+4915550199");
}


/* Which numbers are taken for the blocked one */
static void
test_same (Fixture       *fixture,
           gconstpointer  unused)
{
  static const struct { const char *blocked, *caller, *network; gboolean same; } calls[] = {
    { "+493023125001", "+493023125001", NULL, TRUE },
    { "+493023125001", "03023125001", NULL, TRUE },
    { "+493023125001", "00493023125001", "de", TRUE },
    { "030 23125 001", "+493023125001", NULL, TRUE },
    { "22044", "22044", NULL, TRUE },
    { "sip:alice@example.org", "sip:alice@example.org", NULL, TRUE },
    /* a part of the number, or more than it */
    { "+493023125001", "23125001", NULL, FALSE },
    { "+493023125001", "3023125001", NULL, FALSE },
    { "+493023125001", "493023125001", NULL, FALSE },
    { "+493023125001", "+4930231250011", NULL, FALSE },
    { "+493023125001", "+49302312500", NULL, FALSE },
    { "23125001", "+493023125001", NULL, FALSE },
    /* another country, city or host */
    { "+493023125001", "+433023125001", NULL, FALSE },
    { "+493023125001", "04023125001", NULL, FALSE },
    { "sip:alice@example.org", "sip:alice@example.com", NULL, FALSE },
    /* abroad the same digits are somebody else */
    { "030 23125 001", "03023125001", "at", FALSE },
    { "030 23125 001", "+493023125001", "at", TRUE },
    /* nobody can block them, but the settings can be edited */
    { "112", "112", NULL, FALSE },
  };

  for (guint i = 0; i < G_N_ELEMENTS (calls); i++) {
    g_autoptr (CallsMockCall) call = calls_mock_call_new ();
    const char *blocked[] = { calls[i].blocked, NULL };
    CallsBlocklistDecision decision;

    g_test_message ("%s blocked, %s calls", calls[i].blocked, calls[i].caller);
    if (calls[i].network)
      g_setenv ("CALLS_DUMMY_NETWORK_COUNTRY", calls[i].network, TRUE);
    else
      g_unsetenv ("CALLS_DUMMY_NETWORK_COUNTRY");
    calls_settings_set_blocked_numbers (fixture->settings, blocked);
    calls_call_set_id (CALLS_CALL (call), calls[i].caller);
    decision = calls_blocklist_decide (CALLS_CALL (call), fixture->origin);
    g_assert_cmpint (decision, ==, calls[i].same ? CALLS_BLOCKLIST_REJECT : CALLS_BLOCKLIST_ACCEPT);
  }
  g_unsetenv ("CALLS_DUMMY_NETWORK_COUNTRY");

  receive_call (fixture, "+4915550199");
}


static void
test_blocked_call (Fixture       *fixture,
                   gconstpointer  unused)
{
  calls_blocklist_add ("030 23125 001");

  receive_call (fixture, "+493023125001");
  spin (500);
  assert_declined (fixture, 0);

  /* it can call again */
  calls_blocklist_remove ("030 23125 001");
  receive_call (fixture, "+493023125001");
  spin (500);
  assert_rings (fixture);
}


static void
test_other_call (Fixture       *fixture,
                 gconstpointer  unused)
{
  calls_blocklist_add ("030 23125 001");

  receive_call (fixture, "+493023125002");
  spin (500);
  assert_rings (fixture);
}


/* The call that somebody is in goes on */
static void
test_during_call (Fixture       *fixture,
                  gconstpointer  unused)
{
  g_autoptr (CallsCall) first = NULL;

  calls_blocklist_add ("030 23125 001");
  receive_call (fixture, "+493023125002");
  first = g_object_ref (fixture->call);
  calls_call_answer (first);
  spin (200);

  receive_call (fixture, "+493023125001");
  spin (500);
  assert_declined (fixture, 1);
  g_assert_cmpint (calls_call_get_state (first), ==, CALLS_CALL_STATE_ACTIVE);

  calls_call_hang_up (first);
}


/* A network that does not hang up: still nobody hears of the call */
static void
test_hang_up_fails (Fixture       *fixture,
                    gconstpointer  unused)
{
  calls_blocklist_add ("030 23125 001");

  g_setenv ("CALLS_DUMMY_HANG_UP", "error", TRUE);
  receive_call (fixture, "+493023125001");
  spin (500);
  g_unsetenv ("CALLS_DUMMY_HANG_UP");
  g_assert_cmpint (calls_call_get_state (fixture->call), ==, CALLS_CALL_STATE_INCOMING);

  /* until the caller gives up */
  calls_call_set_state (fixture->call, CALLS_CALL_STATE_DISCONNECTED);
  spin (200);
  assert_declined (fixture, 0);
}


static void
test_withheld (Fixture       *fixture,
               gconstpointer  unused)
{
  g_autoptr (GtkSwitch) block = g_object_ref_sink (GTK_SWITCH (gtk_switch_new ()));
  g_autoptr (CallsMockCall) sip = calls_mock_call_new ();

  calls_blocklist_add ("030 23125 001");
  g_assert_false (calls_settings_get_block_withheld (fixture->settings));
  calls_settings_bind_block_withheld (fixture->settings, G_OBJECT (block), "active");

  gtk_switch_set_active (block, TRUE);
  g_assert_true (calls_settings_get_block_withheld (fixture->settings));
  receive_call (fixture, NULL);
  spin (1300);
  assert_declined (fixture, 0);

  calls_call_set_id (CALLS_CALL (sip), "sip:anonymous@anonymous.invalid");
  g_assert_cmpint (calls_blocklist_decide (CALLS_CALL (sip), fixture->origin), ==, CALLS_BLOCKLIST_REJECT);

  /* it only waits for the number while something is blocked, and not forever */
  gtk_switch_set_active (block, FALSE);
  g_assert_cmpint (calls_blocklist_decide (CALLS_CALL (sip), fixture->origin), ==, CALLS_BLOCKLIST_ACCEPT);
  receive_call (fixture, NULL);
  spin (500);
  g_assert_cmpuint (fixture->n_announced, ==, 0);
  spin (900);
  assert_rings (fixture);
}


static void
test_not_waiting (Fixture       *fixture,
                  gconstpointer  unused)
{
  receive_call (fixture, NULL);
  g_assert_cmpuint (fixture->n_announced, ==, 1);
  spin (300);
  assert_rings (fixture);
}


/* The modem tells the number after the call */
static void
test_late_number (Fixture       *fixture,
                  gconstpointer  unused)
{
  g_autoptr (GtkSwitch) block = g_object_ref_sink (GTK_SWITCH (gtk_switch_new ()));

  calls_blocklist_add ("030 23125 001");
  calls_settings_bind_block_withheld (fixture->settings, G_OBJECT (block), "active");
  gtk_switch_set_active (block, TRUE);

  receive_call (fixture, NULL);
  spin (100);
  calls_call_set_id (fixture->call, "+493023125001");
  spin (100);
  assert_declined (fixture, 0);

  receive_call (fixture, NULL);
  spin (100);
  calls_call_set_id (fixture->call, "+493023125002");
  g_assert_cmpuint (fixture->n_announced, ==, 1);
  spin (300);
  assert_rings (fixture);

  gtk_switch_set_active (block, FALSE);
}


/* The caller gives up before there is a number */
static void
test_over_early (Fixture       *fixture,
                 gconstpointer  unused)
{
  calls_blocklist_add ("030 23125 001");

  receive_call (fixture, NULL);
  spin (100);
  calls_call_set_state (fixture->call, CALLS_CALL_STATE_DISCONNECTED);
  g_assert_cmpuint (fixture->n_missed, ==, 1);
  spin (1200);
  g_assert_cmpuint (fixture->n_announced, ==, 0);
  g_assert_cmpuint (fixture->n_blocked, ==, 0);
}


/* Whoever calls back after an emergency call gets through */
static void
test_emergency (Fixture       *fixture,
                gconstpointer  unused)
{
  g_autoptr (CallsMockCall) call = calls_mock_call_new ();
  gint64 now = g_get_real_time () / G_USEC_PER_SEC;

  calls_blocklist_add ("030 23125 001");
  calls_call_set_id (CALLS_CALL (call), "+493023125001");

  calls_origin_dial (fixture->origin, "030 23125 002");
  calls_manager_hang_up_all_calls (fixture->manager);
  g_assert_cmpint (calls_settings_get_last_emergency_call (fixture->settings), ==, 0);
  g_assert_cmpint (calls_blocklist_decide (CALLS_CALL (call), fixture->origin), ==, CALLS_BLOCKLIST_REJECT);

  calls_origin_dial (fixture->origin, "112");
  calls_manager_hang_up_all_calls (fixture->manager);
  g_assert_cmpint (calls_settings_get_last_emergency_call (fixture->settings), >=, now);
  g_assert_cmpint (calls_blocklist_decide (CALLS_CALL (call), fixture->origin), ==, CALLS_BLOCKLIST_ACCEPT);

  calls_settings_set_last_emergency_call (fixture->settings, now - 2 * 60 * 60 - 1);
  g_assert_cmpint (calls_blocklist_decide (CALLS_CALL (call), fixture->origin), ==, CALLS_BLOCKLIST_REJECT);
}


static void
assert_kind (GListModel   *records,
             guint         position,
             const char   *number,
             CallsCallKind kind)
{
  g_autoptr (CallsCallRecord) record = g_list_model_get_item (records, position);
  g_autofree char *target = NULL;

  g_assert_nonnull (record);
  g_object_get (record, "target", &target, NULL);
  g_assert_cmpstr (target, ==, number);
  g_assert_cmpint (calls_call_record_get_kind (record), ==, kind);
}


static void
make_old_database (GomAdapter *adapter,
                   gpointer    unused)
{
  static const char * const commands[] = {
    "CREATE TABLE _gom_version (version INTEGER)",
    "INSERT INTO _gom_version VALUES(1)",
    "INSERT INTO _gom_version VALUES(2)",
    "CREATE TABLE 'calls' ('id' INTEGER PRIMARY KEY AUTOINCREMENT,'target' TEXT,'inbound' INTEGER,"
    "'start' BLOB,'answered' BLOB,'end' BLOB, 'protocol' TEXT)",
    "INSERT INTO calls (target, inbound, start, end, protocol) VALUES "
    "('+493023125009', 1, '2026-01-02T03:04:05Z', '2026-01-02T03:04:15Z', 'tel')",
  };

  for (guint i = 0; i < G_N_ELEMENTS (commands); i++) {
    g_autoptr (GError) error = NULL;

    g_assert_true (gom_adapter_execute_sql (adapter, commands[i], &error));
    g_assert_no_error (error);
  }
}


/* The history has it as blocked, next to calls from before there was such a thing, and after a restart */
static void
test_history (Fixture       *fixture,
              gconstpointer  unused)
{
  g_autoptr (GomAdapter) adapter = gom_adapter_new ();
  g_autofree char *path = g_build_filename (g_getenv ("CALLS_RECORD_DIR"), "records.db", NULL);
  g_autofree char *uri = g_strconcat ("file:", path, NULL);
  g_autoptr (GError) error = NULL;

  g_mkdir_with_parents (g_getenv ("CALLS_RECORD_DIR"), 0700);
  g_unlink (path);
  g_assert_true (gom_adapter_open_sync (adapter, uri, &error));
  gom_adapter_queue_write (adapter, make_old_database, NULL);
  g_assert_true (gom_adapter_close_sync (adapter, &error));

  calls_blocklist_add ("030 23125 001");
  for (guint i = 0; i < 2; i++) {
    g_autoptr (CallsRecordStore) store = calls_record_store_new ();
    GListModel *records = calls_record_store_get_list_model (store);

    /* the database is not open yet */
    if (i == 0)
      receive_call (fixture, "+493023125001");
    spin (500);
    if (i == 0)
      receive_call (fixture, "+493023125001");
    spin (500);

    g_assert_cmpuint (g_list_model_get_n_items (records), ==, 3);
    assert_kind (records, 0, "+493023125001", CALLS_CALL_KIND_BLOCKED);
    assert_kind (records, 1, "+493023125001", CALLS_CALL_KIND_BLOCKED);
    assert_kind (records, 2, "+493023125009", CALLS_CALL_KIND_MISSED);
    while (calls_record_store_is_busy (store))
      spin (50);
  }
}


int
main (int   argc,
      char *argv[])
{
  g_test_init (&argc, &argv, NULL);
  gtk_init ();

#define ADD(name, function) \
  g_test_add ("/Calls/Blocklist/" name, Fixture, NULL, set_up, function, tear_down)

  g_test_add_func ("/Calls/Blocklist/normalize", test_normalize);
  ADD ("list", test_list);
  ADD ("same", test_same);
  ADD ("blocked_call", test_blocked_call);
  ADD ("other_call", test_other_call);
  ADD ("during_call", test_during_call);
  ADD ("hang_up_fails", test_hang_up_fails);
  ADD ("withheld", test_withheld);
  ADD ("not_waiting", test_not_waiting);
  ADD ("late_number", test_late_number);
  ADD ("over_early", test_over_early);
  ADD ("emergency", test_emergency);
  ADD ("history", test_history);

  return g_test_run ();
}
