/*
 * SPDX-FileCopyrightText: 2026 The Atoll authors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* The words of libadwaita that come from the translations of the app. With 1.10 these are the name and the
 * description of the close button in a dialog, which only a screen reader says. */

#include <adwaita.h>
#include <libintl.h>
#include <locale.h>

static GtkWidget *
find_close_button (GtkWidget *widget)
{
  if (GTK_IS_BUTTON (widget) && gtk_widget_has_css_class (widget, "close"))
    return widget;

  for (GtkWidget *child = gtk_widget_get_first_child (widget); child; child = gtk_widget_get_next_sibling (child)) {
    GtkWidget *found = find_close_button (child);

    if (found)
      return found;
  }

  return NULL;
}


static void
test_close_button (void)
{
  GtkWidget *window, *view, *close;
  AdwDialog *dialog;

  if (!gtk_init_check ()) {
    g_test_skip ("No display");
    return;
  }
  if (g_strcmp0 (dgettext ("libadwaita", "Close"), "Schließen") != 0) {
    g_test_skip ("No German here");
    return;
  }

  adw_init ();
  window = adw_window_new ();
  gtk_window_set_default_size (GTK_WINDOW (window), 360, 600);
  adw_window_set_content (ADW_WINDOW (window), gtk_label_new ("Window"));
  view = adw_toolbar_view_new ();
  adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (view), adw_header_bar_new ());
  dialog = adw_dialog_new ();
  adw_dialog_set_child (dialog, view);
  gtk_window_present (GTK_WINDOW (window));
  adw_dialog_present (dialog, window);

  close = find_close_button (GTK_WIDGET (dialog));
  g_assert_nonnull (close);
  gtk_test_accessible_assert_property (close, GTK_ACCESSIBLE_PROPERTY_LABEL, "Schließen");
  gtk_test_accessible_assert_property (close, GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, "Fenster schließen");

  gtk_window_destroy (GTK_WINDOW (window));
}


int
main (int   argc,
      char *argv[])
{
  /* The C locale has no translations. GTK reads it from the environment again */
  const char *locales[] = { "de_DE.UTF-8", "en_US.UTF-8", "C.UTF-8" };

  g_setenv ("LANGUAGE", "de", TRUE);
  g_setenv ("GTK_A11Y", "test", TRUE);
  g_setenv ("ADW_DISABLE_PORTAL", "1", TRUE);
  for (gsize i = 0; i < G_N_ELEMENTS (locales); i++) {
    g_setenv ("LC_ALL", locales[i], TRUE);
    if (setlocale (LC_ALL, ""))
      break;
  }

  g_test_init (&argc, &argv, NULL);
  bindtextdomain (GETTEXT_PACKAGE, g_getenv ("LOCALEDIR"));
  bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
  textdomain (GETTEXT_PACKAGE);

  g_test_add_func ("/Calls/Words/close_button", test_close_button);

  return g_test_run ();
}
