/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-config.h"

#include "calls-contact.h"
#include "calls-contacts-provider.h"
#include "calls-contacts-row.h"
#include "calls-util.h"

#include <glib/gi18n.h>

/**
 * SECTION:calls-contact
 * @short_description: What the views need to know of a contact
 * @Title: CallsContact
 */

static const struct {
  const char *type;
  const char *label;
  int         rank;
} number_types[] = {
  { "cell", N_("Mobile"), 1 },
  { "mobile", N_("Mobile"), 1 },
  { "x-mobile", N_("Mobile"), 1 },
  { "fax", N_("Fax"), 8 },
  { "pager", N_("Pager"), 8 },
  { "car", N_("Car"), 3 },
  { "home", N_("Home"), 2 },
  { "work", N_("Work"), 2 },
};


static void
contact_number_free (CallsContactNumber *number)
{
  g_free (number->number);
  g_free (number->type);
  g_free (number);
}


static gboolean
has_type (GeeCollection *types,
          const char    *type)
{
  g_autoptr (GeeIterator) iter = types ? gee_iterable_iterator (GEE_ITERABLE (types)) : NULL;

  while (iter && gee_iterator_next (iter)) {
    g_autofree char *other = gee_iterator_get (iter);

    if (other && g_ascii_strcasecmp (other, type) == 0)
      return TRUE;
  }

  return FALSE;
}


static void
set_type (CallsContactNumber        *number,
          FolksAbstractFieldDetails *detail)
{
  g_autoptr (GeeCollection) types = folks_abstract_field_details_get_parameter_values (detail, "type");

  number->rank = 4;
  for (guint i = 0; i < G_N_ELEMENTS (number_types); i++) {
    if (has_type (types, number_types[i].type)) {
      number->type = g_strdup (_(number_types[i].label));
      number->rank = number_types[i].rank;
      break;
    }
  }

  if (has_type (types, "pref"))
    number->rank -= 10;
}


static int
compare_numbers (gconstpointer a,
                 gconstpointer b)
{
  const CallsContactNumber *one = *(CallsContactNumber **) a;
  const CallsContactNumber *two = *(CallsContactNumber **) b;

  return one->rank != two->rank ? one->rank - two->rank : g_strcmp0 (one->number, two->number);
}


/**
 * calls_contact_get_numbers:
 * @individual: A contact
 *
 * Returns: (transfer full) (element-type CallsContactNumber): The numbers of @individual, each one
 * once: first the preferred one, then mobile numbers, and a fax at the end.
 */
GPtrArray *
calls_contact_get_numbers (FolksIndividual *individual)
{
  GPtrArray *numbers = g_ptr_array_new_with_free_func ((GDestroyNotify) contact_number_free);
  g_autoptr (GeeSet) details = NULL;
  g_autoptr (GeeIterator) iter = NULL;

  g_return_val_if_fail (FOLKS_IS_INDIVIDUAL (individual), numbers);

  g_object_get (individual, "phone-numbers", &details, NULL);
  if (!details)
    return numbers;

  iter = gee_iterable_iterator (GEE_ITERABLE (details));
  while (gee_iterator_next (iter)) {
    g_autoptr (FolksAbstractFieldDetails) detail = gee_iterator_get (iter);
    CallsContactNumber *number;

    if (!FOLKS_IS_PHONE_FIELD_DETAILS (detail))
      continue;

    number = g_new0 (CallsContactNumber, 1);
    number->number = calls_contacts_row_get_number (FOLKS_PHONE_FIELD_DETAILS (detail));
    if (STR_IS_NULL_OR_EMPTY (number->number)) {
      contact_number_free (number);
      continue;
    }
    set_type (number, detail);
    g_ptr_array_add (numbers, number);
  }

  g_ptr_array_sort (numbers, compare_numbers);

  /* the same number from two address books */
  for (guint i = 0; i < numbers->len; i++) {
    CallsContactNumber *number = g_ptr_array_index (numbers, i);

    for (guint j = numbers->len - 1; j > i; j--) {
      if (g_strcmp0 (number->number, ((CallsContactNumber *) g_ptr_array_index (numbers, j))->number) == 0)
        g_ptr_array_remove_index (numbers, j);
    }
  }

  return numbers;
}


/**
 * calls_contact_get_letter:
 * @name: (nullable): A name
 *
 * Letters with an accent are listed with their base letter, except in languages that sort them
 * separately. The rules are the ones of Atoll's Contacts.
 *
 * Returns: (transfer full): The letter to list @name under
 */
char *
calls_contact_get_letter (const char *name)
{
  g_autofree char *upper = NULL;
  g_autofree char *decomposed = NULL;
  g_autofree char *base = NULL;
  g_autofree char *twice = NULL;
  gunichar first;
  char letter[7] = { 0 };

  while (name && g_unichar_isspace (g_utf8_get_char (name)))
    name = g_utf8_next_char (name);

  first = name ? g_utf8_get_char (name) : 0;
  /* there are too many Han characters to have a section for each */
  if (!g_unichar_isalpha (first) || g_unichar_get_script (first) == G_UNICODE_SCRIPT_HAN)
    return g_strdup (CALLS_CONTACT_NO_LETTER);

  g_unichar_to_utf8 (g_unichar_toupper (first), letter);
  upper = g_strdup (letter);
  decomposed = g_utf8_normalize (upper, -1, G_NORMALIZE_NFD);
  base = g_utf8_substring (decomposed, 0, 1);
  if (g_str_equal (base, upper) || g_unichar_get_script (first) == G_UNICODE_SCRIPT_HANGUL)
    return g_steal_pointer (&base);

  /* the C locale compares bytes and knows no alphabet */
  if (g_utf8_collate ("a", "B") > 0)
    return g_steal_pointer (&base);

  /* "Å" comes after "AA" only if it is a letter of its own */
  twice = g_strconcat (base, base, NULL);
  return g_utf8_collate (upper, twice) > 0 ? g_steal_pointer (&upper) : g_steal_pointer (&base);
}


/* In the order of the alphabet, and what has no letter at the end */
int
calls_contact_compare_letters (const char *a,
                               const char *b)
{
  int order;

  if (g_str_equal (a, b))
    return 0;
  if (g_str_equal (a, CALLS_CONTACT_NO_LETTER))
    return 1;
  if (g_str_equal (b, CALLS_CONTACT_NO_LETTER))
    return -1;

  order = g_utf8_collate (a, b);
  return order ? order : strcmp (a, b);
}


/**
 * calls_contact_matches:
 * @individual: A contact
 * @search: What was typed
 *
 * Returns: whether the words of @search start words in a name of @individual, or its digits are a part
 * of one of the numbers
 */
gboolean
calls_contact_matches (FolksIndividual *individual,
                       const char      *search)
{
  const char *name = folks_individual_get_display_name (individual);
  g_autofree char *clean = NULL;
  g_autofree char *nickname = NULL;
  g_autoptr (GPtrArray) numbers = NULL;

  g_return_val_if_fail (search, FALSE);

  clean = g_strstrip (calls_number_clean (search));
  if (!*clean)
    return TRUE;

  g_object_get (individual, "nickname", &nickname, NULL);
  if ((name && g_str_match_string (clean, name, TRUE)) ||
      (nickname && g_str_match_string (clean, nickname, TRUE)))
    return TRUE;

  /* digits as anybody writes them, but not a name with a digit in it */
  if (strspn (clean, "+0123456789 -/.()") != strlen (clean))
    return FALSE;

  numbers = calls_contact_get_numbers (individual);
  for (guint i = 0; i < numbers->len; i++) {
    if (calls_number_matches_digits (((CallsContactNumber *) g_ptr_array_index (numbers, i))->number, clean))
      return TRUE;
  }

  return FALSE;
}
