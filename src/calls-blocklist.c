/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-blocklist.h"
#include "calls-emergency-call-types.h"
#include "calls-manager.h"
#include "calls-settings.h"
#include "calls-util.h"

#include <libebook-contacts/libebook-contacts.h>

/**
 * SECTION:calls-blocklist
 * @short_description: Which calls the user does not want
 * @Title: CallsBlocklist
 *
 * Two numbers are the same only if they are equal, or if both can be written in full, with a country
 * code, and are equal then. Whenever that is not certain the call comes through: a blocked caller who
 * rings is a nuisance, another one who is turned away without a sound is a loss.
 */

/* After an emergency call the one who calls back must get through, whoever it is. Android waits as long */
#define EMERGENCY_CALLBACK_SECONDS (2 * 60 * 60)

/* What a phone takes for an emergency number without asking the SIM: 3GPP TS 22.101, 10.1.1 */
static const char * const common_emergency_numbers[] = {
  "112", "911", "000", "08", "110", "118", "119", "999", NULL
};


static gboolean
is_withheld (const char *number)
{
  /* the latter is what SIP has for it: RFC 3323, 4.1.1.3 */
  return STR_IS_NULL_OR_EMPTY (number) || g_str_has_suffix (number, "@anonymous.invalid");
}


/* The digits of a number, or the address as it is if it is none */
static char *
get_plain (const char *number)
{
  g_autofree char *clean = NULL;
  char *digits = calls_number_get_dial_string (number);

  if (digits && *digits)
    return digits;
  g_free (digits);

  clean = calls_number_clean (number);
  return g_strdup (g_strstrip (clean));
}


/**
 * calls_blocklist_normalize:
 * @number: A phone number or an address
 * @country_code: (nullable): The ISO code of the country in which @number would be dialed
 *
 * Returns: (transfer full): @number with the code of its country, or without its separators if it is
 * not certain which country it is in
 */
char *
calls_blocklist_normalize (const char *number,
                           const char *country_code)
{
  g_autofree char *plain = NULL;
  g_autofree char *region = NULL;
  g_autofree char *full = NULL;
  g_autoptr (EPhoneNumber) parsed = NULL;
  EPhoneNumberCountrySource source;

  g_return_val_if_fail (number, NULL);

  plain = get_plain (number);
  if (!*plain || strspn (plain, "+0123456789") != strlen (plain) ||
      (*plain != '+' && STR_IS_NULL_OR_EMPTY (country_code)))
    return g_steal_pointer (&plain);

  if (!STR_IS_NULL_OR_EMPTY (country_code))
    region = g_ascii_strup (country_code, -1);
  parsed = e_phone_number_from_string (plain, region, NULL);
  if (!parsed)
    return g_steal_pointer (&plain);

  /* The library also takes "4930..." for "+4930..." and "30..." for "030...". Nobody dials that */
  e_phone_number_get_country_code (parsed, &source);
  if (source == E_PHONE_NUMBER_COUNTRY_FROM_DEFAULT) {
    g_autofree char *national = e_phone_number_to_string (parsed, E_PHONE_NUMBER_FORMAT_NATIONAL);
    g_autofree char *digits = national ? get_plain (national) : NULL;

    if (g_strcmp0 (digits, plain) != 0)
      return g_steal_pointer (&plain);
  }

  full = e_phone_number_to_string (parsed, E_PHONE_NUMBER_FORMAT_E164);

  return full ? g_steal_pointer (&full) : g_steal_pointer (&plain);
}


static gboolean
is_in (char       **numbers,
       const char  *number)
{
  return numbers && g_strv_contains ((const char * const *) numbers, number);
}


/**
 * calls_blocklist_is_emergency_number:
 * @number: A phone number
 *
 * Whether @number is one for emergencies: for every phone, for a SIM, or in the country of a SIM or of
 * the network it is in.
 */
gboolean
calls_blocklist_is_emergency_number (const char *number)
{
  g_autofree char *plain = NULL;
  GListModel *origins;

  g_return_val_if_fail (number, FALSE);

  plain = get_plain (number);
  if (g_strv_contains (common_emergency_numbers, plain))
    return TRUE;

  origins = calls_manager_get_origins (calls_manager_get_default ());
  for (guint i = 0; i < g_list_model_get_n_items (origins); i++) {
    g_autoptr (CallsOrigin) origin = g_list_model_get_item (origins, i);
    g_auto (GStrv) of_origin = calls_origin_get_emergency_numbers (origin);
    g_auto (GStrv) of_home =
      calls_emergency_call_types_get_numbers_by_country_code (calls_origin_get_country_code (origin));
    g_auto (GStrv) of_network =
      calls_emergency_call_types_get_numbers_by_country_code (calls_origin_get_network_country_code (origin));

    if (is_in (of_origin, plain) || is_in (of_home, plain) || is_in (of_network, plain))
      return TRUE;
  }

  return FALSE;
}


gboolean
calls_blocklist_can_block (const char *number)
{
  return !is_withheld (number) && !calls_blocklist_is_emergency_number (number);
}


/* The position of @number in @blocked, or -1. @country_code is where @number was seen */
static int
find_number (char       **blocked,
             const char  *number,
             const char  *country_code)
{
  g_autofree char *home = calls_settings_get_country_code (calls_settings_get_default ());
  g_autofree char *wanted = calls_blocklist_normalize (number, country_code ? country_code : home);

  for (int i = 0; blocked[i]; i++) {
    g_autofree char *entry = calls_blocklist_normalize (blocked[i], home);

    if (g_str_equal (entry, wanted))
      return i;
  }

  return -1;
}


gboolean
calls_blocklist_contains (const char *number)
{
  g_auto (GStrv) blocked = calls_settings_get_blocked_numbers (calls_settings_get_default ());

  return !is_withheld (number) && find_number (blocked, number, NULL) >= 0;
}


void
calls_blocklist_add (const char *number)
{
  CallsSettings *settings = calls_settings_get_default ();
  g_autofree char *home = calls_settings_get_country_code (settings);
  g_auto (GStrv) blocked = calls_settings_get_blocked_numbers (settings);
  g_autoptr (GStrvBuilder) builder = g_strv_builder_new ();
  g_auto (GStrv) numbers = NULL;

  g_return_if_fail (calls_blocklist_can_block (number));

  if (find_number (blocked, number, NULL) >= 0)
    return;

  g_strv_builder_addv (builder, (const char **) blocked);
  g_strv_builder_take (builder, calls_blocklist_normalize (number, home));
  numbers = g_strv_builder_end (builder);
  calls_settings_set_blocked_numbers (settings, (const char * const *) numbers);
}


void
calls_blocklist_remove (const char *number)
{
  CallsSettings *settings = calls_settings_get_default ();
  g_auto (GStrv) blocked = calls_settings_get_blocked_numbers (settings);
  g_autoptr (GStrvBuilder) builder = g_strv_builder_new ();
  g_auto (GStrv) numbers = NULL;
  int position;

  g_return_if_fail (number);

  position = find_number (blocked, number, NULL);
  if (position < 0)
    return;

  for (int i = 0; blocked[i]; i++)
    if (i != position)
      g_strv_builder_add (builder, blocked[i]);
  numbers = g_strv_builder_end (builder);
  calls_settings_set_blocked_numbers (settings, (const char * const *) numbers);
}


/**
 * calls_blocklist_decide:
 * @call: A call that is not announced yet
 * @origin: Where it comes from
 *
 * Whether the user wants to know of @call.
 */
CallsBlocklistDecision
calls_blocklist_decide (CallsCall   *call,
                        CallsOrigin *origin)
{
  CallsSettings *settings = calls_settings_get_default ();
  g_auto (GStrv) blocked = NULL;
  const char *number;
  gboolean block_withheld;
  gint64 since_emergency;

  g_return_val_if_fail (CALLS_IS_CALL (call), CALLS_BLOCKLIST_ACCEPT);
  g_return_val_if_fail (CALLS_IS_ORIGIN (origin), CALLS_BLOCKLIST_ACCEPT);

  if (!calls_call_get_inbound (call))
    return CALLS_BLOCKLIST_ACCEPT;

  blocked = calls_settings_get_blocked_numbers (settings);
  block_withheld = calls_settings_get_block_withheld (settings);
  if (!*blocked && !block_withheld)
    return CALLS_BLOCKLIST_ACCEPT;

  since_emergency = g_get_real_time () / G_USEC_PER_SEC - calls_settings_get_last_emergency_call (settings);
  if (since_emergency >= 0 && since_emergency < EMERGENCY_CALLBACK_SECONDS)
    return CALLS_BLOCKLIST_ACCEPT;

  number = calls_call_get_id (call);
  if (STR_IS_NULL_OR_EMPTY (number))
    return CALLS_BLOCKLIST_WAIT;
  if (is_withheld (number))
    return block_withheld ? CALLS_BLOCKLIST_REJECT : CALLS_BLOCKLIST_ACCEPT;

  /* the settings can be changed without Calls */
  if (calls_blocklist_is_emergency_number (number))
    return CALLS_BLOCKLIST_ACCEPT;

  /* abroad a number without a country code is one of that country */
  return find_number (blocked, number, calls_origin_get_network_country_code (origin)) >= 0
         ? CALLS_BLOCKLIST_REJECT
         : CALLS_BLOCKLIST_ACCEPT;
}


/* To be told of every call that the user makes */
void
calls_blocklist_note_outgoing (const char *number)
{
  if (!STR_IS_NULL_OR_EMPTY (number) && calls_blocklist_is_emergency_number (number))
    calls_settings_set_last_emergency_call (calls_settings_get_default (), g_get_real_time () / G_USEC_PER_SEC);
}
