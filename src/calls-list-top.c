/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-list-top.h"

/**
 * SECTION:calls-list-top
 * @short_description: Keeps a list at its top
 * @Title: CallsListTop
 */

typedef struct {
  GtkAdjustment *adjustment;
  guint          frames;
} ToTop;


static void
to_top_free (ToTop *to_top)
{
  g_object_unref (to_top->adjustment);
  g_free (to_top);
}


static void
on_layout (GtkAdjustment *adjustment)
{
  gtk_adjustment_set_value (adjustment, 0);
}


static gboolean
scroll_to_top (GtkWidget     *widget,
               GdkFrameClock *clock,
               gpointer       user_data)
{
  ToTop *to_top = user_data;

  /* The list moves in the layout of the first frame. Back again before that is drawn: with a cold shader
   * cache the next frame can be more than a second away */
  if (to_top->frames == 0)
    g_signal_connect_object (clock, "layout", G_CALLBACK (on_layout), to_top->adjustment,
                             G_CONNECT_SWAPPED | G_CONNECT_AFTER);

  gtk_adjustment_set_value (to_top->adjustment, 0);
  if (++to_top->frames < 3)
    return G_SOURCE_CONTINUE;

  g_signal_handlers_disconnect_by_func (clock, on_layout, to_top->adjustment);
  g_object_set_data (G_OBJECT (widget), "calls-to-top", NULL);
  return G_SOURCE_REMOVE;
}


/**
 * calls_list_stay_at_top:
 * @list: A list view
 * @scrolled_window: What scrolls @list
 *
 * To be called when items of @list have changed. The list view stays with the row that is at its top
 * edge, and so hides what is put in before that: a new call, and the title of the first section. Whoever
 * is at the top wants to see the top; whoever is not stays where they are.
 */
void
calls_list_stay_at_top (GtkListView       *list,
                        GtkScrolledWindow *scrolled_window)
{
  GtkAdjustment *adjustment = gtk_scrolled_window_get_vadjustment (scrolled_window);
  ToTop *to_top;

  if (g_object_get_data (G_OBJECT (list), "calls-to-top") || gtk_adjustment_get_value (adjustment) > 0)
    return;

  to_top = g_new0 (ToTop, 1);
  to_top->adjustment = g_object_ref (adjustment);
  g_object_set_data (G_OBJECT (list), "calls-to-top", GINT_TO_POINTER (TRUE));
  gtk_widget_add_tick_callback (GTK_WIDGET (list), scroll_to_top, to_top, (GDestroyNotify) to_top_free);
}
