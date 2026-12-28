/*
 * Copyright (C) 2018, 2019 Purism SPC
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
 * Author: Bob Ham <bob.ham@puri.sm>
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 */

#include "calls-util.h"

#include <sys/socket.h>
#include <netdb.h>


gboolean
calls_date_time_is_same_day (GDateTime *a,
                             GDateTime *b)
{
#define eq(member)                              \
  (g_date_time_get_##member (a) ==              \
   g_date_time_get_##member (b))

  return
    eq (year)
    &&
    eq (month)
    &&
    eq (day_of_month);

#undef eq
}


gboolean
calls_date_time_is_yesterday (GDateTime *now,
                              GDateTime *t)
{
  GDateTime *yesterday;
  gboolean same_day;

  yesterday = g_date_time_add_days (now, -1);

  same_day = calls_date_time_is_same_day (yesterday, t);

  g_date_time_unref (yesterday);

  return same_day;
}


gboolean
calls_date_time_is_same_year (GDateTime *a,
                              GDateTime *b)
{
  return
    g_date_time_get_year (a) ==
    g_date_time_get_year (b);
}


gboolean
calls_number_is_ussd (const char *number)
{
  /* USSD numbers start with *, #, **, ## or *# and are finished by # */
  if (!number ||
      (*number != '*' && *number != '#'))
    return FALSE;

  number++;

  if (*number == '#')
    number++;

  while (g_ascii_isdigit (*number) || *number == '*')
    number++;

  if (g_str_equal (number, "#"))
    return TRUE;

  return FALSE;
}

/**
 * calls_number_clean:
 * @number: A phone number as somebody wrote it
 *
 * Numbers that were copied from a web page or a messenger can carry characters
 * nobody sees: marks for the direction of the text around them, joiners, or
 * spaces and hyphens that do not break a line. Such a mark in front of the "+"
 * hides it from everything that looks at the first character.
 *
 * Returns: (transfer full): @number without invisible characters, and with
 * plain spaces and hyphens.
 */
char *
calls_number_clean (const char *number)
{
  g_autofree char *valid = NULL;
  GString *clean;

  g_return_val_if_fail (number != NULL, NULL);

  valid = g_utf8_make_valid (number, -1);
  clean = g_string_new (NULL);

  for (const char *p = valid; *p; p = g_utf8_next_char (p)) {
    gunichar c = g_utf8_get_char (p);

    switch (g_unichar_type (c)) {
    case G_UNICODE_FORMAT:
    case G_UNICODE_CONTROL:
      break;

    case G_UNICODE_SPACE_SEPARATOR:
      g_string_append_c (clean, ' ');
      break;

    case G_UNICODE_DASH_PUNCTUATION:
      g_string_append_c (clean, '-');
      break;

    default:
      g_string_append_unichar (clean, c);
    }
  }

  return g_string_free (clean, FALSE);
}


#define DIALLING    "0-9*#+ABCD"
#define SIGNALLING  ",TP!W@X"
#define VISUAL      "[:space:]\\-.()t/"
#define REJECT_RE   "[^" DIALLING SIGNALLING VISUAL "]"
#define VISUAL_RE   "[" VISUAL "]"

/**
 * calls_number_get_dial_string:
 * @number: A phone number as somebody wrote it
 *
 * Returns: (transfer full) (nullable): What to dial for @number, without
 * separators that are only there for reading, or %NULL if @number contains
 * something that cannot be dialed.
 */
char *
calls_number_get_dial_string (const char *number)
{
  g_autofree char *clean = NULL;
  g_autoptr (GRegex) reject = NULL;
  g_autoptr (GRegex) visual = NULL;
  g_autoptr (GError) error = NULL;
  char *dial_string;

  g_return_val_if_fail (number != NULL, NULL);

  clean = calls_number_clean (number);

  reject = g_regex_new (REJECT_RE, 0, 0, NULL);
  visual = g_regex_new (VISUAL_RE, 0, 0, NULL);
  g_return_val_if_fail (reject && visual, NULL);

  if (g_regex_match (reject, clean, 0, NULL))
    return NULL;

  dial_string = g_regex_replace_literal (visual, clean, -1, 0, "", 0, &error);
  if (!dial_string)
    g_warning ("Error replacing visual separators in dial number: %s",
               error->message);

  return dial_string;
}


/**
 * calls_number_isolate:
 * @number: (nullable): A phone number
 *
 * A phone number has no letters, so right-to-left text around it puts the "+" at its end and turns the
 * order of its groups around. This wraps @number in invisible marks that keep it from left to right.
 *
 * Only for text that is shown and that cannot be selected: a number with these marks must not be
 * dialed, copied or stored.
 *
 * Returns: (transfer full) (nullable): @number to be shown
 */
char *
calls_number_isolate (const char *number)
{
  if (STR_IS_NULL_OR_EMPTY (number))
    return g_strdup (number);

  /* LEFT-TO-RIGHT ISOLATE, POP DIRECTIONAL ISOLATE */
  return g_strconcat ("\u2066", number, "\u2069", NULL);
}

/**
 * calls_number_isolate_binding:
 * @binding: The binding
 * @from: The string to show, a name or a number
 * @to: The string for the label
 * @unused: Nothing
 *
 * A #GBindingTransformFunc for a label that shows a name or a number. A text with letters has a
 * direction of its own and stays as it is.
 *
 * Returns: %TRUE
 */
gboolean
calls_number_isolate_binding (GBinding     *binding,
                              const GValue *from,
                              GValue       *to,
                              gpointer      unused)
{
  const char *text = g_value_get_string (from);

  for (const char *p = text; p && *p; p = g_utf8_next_char (p)) {
    if (g_unichar_isalpha (g_utf8_get_char (p))) {
      g_value_set_string (to, text);
      return TRUE;
    }
  }

  g_value_take_string (to, calls_number_isolate (text));
  return TRUE;
}

/* How far a finger may move and still tap. The lists around a button notice at half of that that they are
 * scrolled or swiped */
#define TAP_DISTANCE 16


static void
on_finger_moved (GtkGesture *gesture,
                 double      x,
                 double      y)
{
  if (x * x + y * y > TAP_DISTANCE * TAP_DISTANCE)
    gtk_gesture_set_state (gesture, GTK_EVENT_SEQUENCE_CLAIMED);
}


/**
 * calls_widget_only_tap:
 * @widget: A button or row that calls
 *
 * For GTK a finger taps as long as it leaves the glass above the widget where it came down, however far
 * it moved in between. That must not call: with this only a finger that rests does.
 */
void
calls_widget_only_tap (GtkWidget *widget)
{
  GtkGesture *gesture = gtk_gesture_drag_new ();

  gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (gesture), TRUE);
  gtk_event_controller_set_propagation_phase (GTK_EVENT_CONTROLLER (gesture), GTK_PHASE_CAPTURE);
  g_signal_connect (gesture, "drag-update", G_CALLBACK (on_finger_moved), NULL);
  gtk_widget_add_controller (widget, GTK_EVENT_CONTROLLER (gesture));
}


static void
on_apps_changed (GAppInfoMonitor *monitor,
                 gboolean        *is_known)
{
  *is_known = FALSE;
}


/* Whether there is an app for messages. Every row of the history asks, and to find out reads files: so the
 * answer is kept until an app comes or goes */
gboolean
calls_can_write_message (void)
{
  static GAppInfoMonitor *monitor = NULL;
  static gboolean is_known = FALSE;
  static gboolean can_write = FALSE;

  if (!monitor) {
    monitor = g_app_info_monitor_get ();
    g_signal_connect (monitor, "changed", G_CALLBACK (on_apps_changed), &is_known);
  }

  if (!is_known) {
    g_autoptr (GAppInfo) app = g_app_info_get_default_for_uri_scheme ("sms");

    can_write = !!app;
    is_known = TRUE;
  }

  return can_write;
}


/**
 * calls_write_message:
 * @widget: Where the user asked for it
 * @number: A phone number
 *
 * Opens a message to @number in the app for messages.
 */
void
calls_write_message (GtkWidget  *widget,
                     const char *number)
{
  g_autoptr (GError) error = NULL;
  g_autoptr (GdkAppLaunchContext) context = gdk_display_get_app_launch_context (gtk_widget_get_display (widget));
  g_autofree char *uri = g_strdup_printf ("sms:%s", number);

  if (!g_app_info_launch_default_for_uri (uri, G_APP_LAUNCH_CONTEXT (context), &error))
    g_warning ("Could not launch sms URI handler: %s", error->message);
}

/**
 * calls_number_matches_digits:
 * @number: a phone number
 * @typed: what was typed on a dial pad
 *
 * Whether @typed is a part of @number, as it is or without the zeros at its
 * start: "0171" is a part of "+49171". What was typed with a country code also fits a number that was
 * saved without one.
 */
gboolean
calls_number_matches_digits (const char *number,
                             const char *typed)
{
  g_autoptr (GString) digits = NULL;
  g_autoptr (GString) wanted = NULL;
  const char *significant;

  g_return_val_if_fail (number && typed, FALSE);

  digits = g_string_new (NULL);
  wanted = g_string_new (NULL);

  for (const char *c = number; *c; c++)
    if (g_ascii_isdigit (*c))
      g_string_append_c (digits, *c);

  for (const char *c = typed; *c; c++) {
    /* a code such as *100# is nobody's number */
    if (*c == '*' || *c == '#')
      return FALSE;
    if (g_ascii_isdigit (*c))
      g_string_append_c (wanted, *c);
  }

  significant = wanted->str + strspn (wanted->str, "0");
  if (!*significant || wanted->len < 2)
    return FALSE;

  if (strstr (digits->str, wanted->str) ||
      (strlen (significant) >= 2 && strstr (digits->str, significant)))
    return TRUE;

  /* typed with a country code, and saved without one: nobody knows how long the code is */
  if (digits->str[0] != '0' || digits->str[1] == '0' ||
      !(strchr (typed, '+') || g_str_has_prefix (wanted->str, "00")))
    return FALSE;
  for (gsize code = 1; code <= 3 && strlen (significant) >= code + 3; code++) {
    if (g_str_has_prefix (digits->str + 1, significant + code))
      return TRUE;
  }

  return FALSE;
}


/**
 * calls_name_matches_digits:
 * @name: the name of a contact
 * @typed: what was typed on a dial pad
 *
 * Whether @typed spells the start of a word in @name, with the letters that
 * are on the keys: "428" is "Hau".
 */
gboolean
calls_name_matches_digits (const char *name,
                           const char *typed)
{
  static const char keys[] = "22233344455566677778889999"; /* a to z */
  g_autofree char *plain = NULL;
  gboolean word_start = TRUE;

  g_return_val_if_fail (name && typed, FALSE);

  if (!*typed || strspn (typed, "23456789") != strlen (typed))
    return FALSE;

  /* an accent becomes a character of its own, which is skipped */
  plain = g_utf8_normalize (name, -1, G_NORMALIZE_ALL);
  if (!plain)
    return FALSE;

  for (const char *start = plain; *start; start = g_utf8_next_char (start)) {
    gunichar first = g_utf8_get_char (start);
    const char *next = typed;

    if (g_unichar_ismark (first))
      continue;
    if (!g_unichar_isalnum (first)) {
      word_start = TRUE;
      continue;
    }
    if (!word_start)
      continue;
    word_start = FALSE;

    for (const char *c = start; *c && *next; c = g_utf8_next_char (c)) {
      gunichar letter = g_unichar_tolower (g_utf8_get_char (c));

      if (letter == 0xdf) /* ß */
        letter = 's';
      if (letter >= 'a' && letter <= 'z') {
        if (keys[letter - 'a'] != *next)
          break;
        next++;
      } else if (g_unichar_isalnum (letter)) {
        break;
      }
    }

    if (!*next)
      return TRUE;
  }

  return FALSE;
}


/**
 * calls_find_in_model:
 * @list: A #GListModel
 * @item: The #gpointer to find
 * @position: (out) (optional): The first position of @item, if it was found.
 *
 * Returns: %TRUE if @list contains @item, %FALSE otherwise.
 */
gboolean
calls_find_in_model (GListModel *list,
                     gpointer    item,
                     guint      *position)
{
  GListStore *store = (GListStore *) list;
  guint count;

  g_return_val_if_fail (G_IS_LIST_MODEL (list), FALSE);

  if (G_IS_LIST_STORE (store))
    return g_list_store_find (store,
                              item,
                              position);

  count = g_list_model_get_n_items (list);

  for (guint i = 0; i < count; i++) {
    g_autoptr (GObject) object = NULL;

    object = g_list_model_get_item (list, i);

    if (object == item) {
      if (position)
        *position = i;
      return TRUE;
    }
  }
  return FALSE;
}

/**
 * get_protocol_from_address:
 * @target: The target address
 *
 * simply checks for the the scheme of an address without doing any validation
 *
 * Returns: The protocol used for address, or NULL if could not determine
 */
const char *
get_protocol_from_address (const char *target)
{
  g_autofree char *lower = NULL;

  g_return_val_if_fail (target, NULL);

  lower = g_ascii_strdown (target, -1);

  if (g_str_has_prefix (lower, "sips:"))
    return "sips";

  if (g_str_has_prefix (lower, "sip:"))
    return "sip";

  if (g_str_has_prefix (lower, "tel:"))
    return "tel";

  /* could not determine the protocol (which most probably means it's a telephone number) */
  return NULL;
}

/**
 * get_protocol_from_address_with_fallback:
 * @target: The address to check
 *
 * simply checks for the the scheme of an address without doing any validation
 *
 * Returns: The protocol used for address, or "tel" as a fallback
 */
const char *
get_protocol_from_address_with_fallback (const char *target)
{
  const char *protocol = get_protocol_from_address (target);

  if (!protocol)
    protocol = "tel";

  return protocol;
}

/**
 * dtmf_tone_is_valid:
 * @key:
 *
 * Checks if @key is a valid DTMF keytone
 *
 * Returns: %TRUE if @key is 0-9, A-D, * or #, %FALSE otherwise
 */
gboolean
dtmf_tone_key_is_valid (gchar key)
{
  return
    (key >= '0' && key <= '9')
    || (key >= 'A' && key <= 'D')
    ||  key == '*'
    ||  key == '#';
}


static const char * const type_icon_name[] = {
  "call-arrow-outgoing-symbolic",
  "call-arrow-outgoing-missed-symbolic",
  "call-arrow-incoming-symbolic",
  "call-arrow-incoming-missed-symbolic",
};

/**
 * get_call_icon_type_name:
 * @inbound: Whether the call was inbound
 * @missed: Whether the call was missed
 *
 * Returns: (transfer null): The icon symbolic name to use in the history, etc
 */
const char *
get_call_icon_symbolic_name (gboolean inbound,
                             gboolean missed)
{
  guint index = 0;

  index = ((inbound) << 1) + missed;

  return type_icon_name[index];
}

/**
 * get_address_family_for_ip:
 * @ip: The IP address to check
 * @only_configured_interfaces: Only consider address families of configured
 * network interfaces
 *
 * Returns: #AF_INET for IPv4, #AF_INET6 for IPv6 and #AF_UNSPEC otherwise.
 * If @only_configured_interfaces is #TRUE and the resulting address family of @ip
 * is not configured on any network interface, it will also return #AF_UNSPEC
 */
int
get_address_family_for_ip (const char *ip,
                           gboolean    only_configured_interfaces)
{
  struct addrinfo hints = { 0 };
  struct addrinfo *result;
  int family = AF_UNSPEC;
  int res_gai;

  g_return_val_if_fail (!STR_IS_NULL_OR_EMPTY (ip), AF_UNSPEC);

  hints.ai_flags = AI_V4MAPPED | AI_NUMERICHOST;
  if (only_configured_interfaces)
    hints.ai_flags |= AI_ADDRCONFIG;
  hints.ai_family = AF_UNSPEC;


  res_gai = getaddrinfo (ip, NULL, &hints, &result);
  if (res_gai != 0) {
    g_info ("Cannot get address information for host %s: %s",
            ip,
            gai_strerror (res_gai));

    return AF_UNSPEC;
  }

  family = result->ai_family;

  freeaddrinfo (result);

  if (family != AF_INET && family != AF_INET6) {
    g_warning ("Address information for host %s indicates non internet host", ip);

    return AF_UNSPEC;
  }

  return family;
}
