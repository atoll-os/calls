/*
 * Copyright (C) 2022 Purism SPC
 *
 * SPDX-License-Identifier: GPL-3.0+
 *
 * Author: Evangelos Ribeiro Tzaras <evangelos.tzaras@puri.sm>
 */

#include "calls-best-match.h"
#include "calls-contacts-provider.h"
#include "calls-contacts-row.h"

#include <gtk/gtk.h>

static void
test_contacts_null_contact (void)
{
  g_autoptr (CallsContactsProvider) contacts_provider =
    calls_contacts_provider_new ();
  g_autoptr (CallsBestMatch) best_match = NULL;

  best_match = calls_contacts_provider_lookup_id (contacts_provider, NULL);
  g_assert_nonnull (best_match);

  g_assert_cmpstr (calls_best_match_get_primary_info (best_match), ==, "Anonymous caller");
  g_assert_cmpstr (calls_best_match_get_secondary_info (best_match), ==, "");
}


static void
test_contacts_empty_contact (void)
{
  g_autoptr (CallsContactsProvider) contacts_provider =
    calls_contacts_provider_new ();
  g_autoptr (CallsBestMatch) best_match = NULL;

  best_match = calls_contacts_provider_lookup_id (contacts_provider, "");
  g_assert_nonnull (best_match);

  g_assert_cmpstr (calls_best_match_get_primary_info (best_match), ==, "Anonymous caller");
  g_assert_cmpstr (calls_best_match_get_secondary_info (best_match), ==, "");
}


static void
test_contacts_unknown_contact (void)
{
  g_autoptr (CallsContactsProvider) contacts_provider =
    calls_contacts_provider_new ();
  g_autoptr (CallsBestMatch) best_match = NULL;
  const char *id = "111222333444555666";

  best_match = calls_contacts_provider_lookup_id (contacts_provider, id);
  g_assert_nonnull (best_match);

  g_assert_cmpstr (calls_best_match_get_primary_info (best_match), ==, id);
  g_assert_cmpstr (calls_best_match_get_secondary_info (best_match), ==, "");
}

static void
test_contacts_number (void)
{
  const char *numbers[][2] = {
    { "+49 123 456789", "+49123456789" },
    { "0123/456789", "0123456789" },
    { "\u202a+49 123 456789\u202c", "+49123456789" },
    { "\u200e+49\u00a0123\u00a0456789", "+49123456789" },
  };

  for (guint i = 0; i < G_N_ELEMENTS (numbers); i++) {
    g_autoptr (FolksPhoneFieldDetails) phone = folks_phone_field_details_new (numbers[i][0], NULL);
    g_autofree char *number = calls_contacts_row_get_number (phone);

    g_assert_cmpstr (number, ==, numbers[i][1]);
  }
}

/* TODO set up folks keyfile backend to test "known" contact */

int
main (int   argc,
      char *argv[])
{
  g_test_init (&argc, &argv, NULL);

  g_test_add_func ("/Calls/contacts/null", (GTestFunc) test_contacts_null_contact);
  g_test_add_func ("/Calls/contacts/empty", (GTestFunc) test_contacts_empty_contact);
  g_test_add_func ("/Calls/contacts/unknown", (GTestFunc) test_contacts_unknown_contact);
  g_test_add_func ("/Calls/contacts/number", (GTestFunc) test_contacts_number);

  g_test_run ();
}
