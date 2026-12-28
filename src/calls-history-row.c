/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-config.h"

#include "calls-avatar.h"
#include "calls-best-match.h"
#include "calls-contacts-provider.h"
#include "calls-history-row.h"
#include "calls-manager.h"
#include "calls-util.h"

#include <glib/gi18n.h>

#ifdef HAVE_PRIEL
#include <priel.h>
#endif

/*
 * CallsHistoryRow:
 *
 * A row of the history. The list view uses it again for other calls, so everything that belongs to
 * a call is set in calls_history_row_set_group ().
 *
 * What can be done with a call is in the menu of the row (long press, right click, Menu key). With
 * Priel a swipe writes a message, or deletes. No swipe calls: a short jerk of the finger is enough for
 * one, and nobody can take a call back.
 */

struct _CallsHistoryRow {
  AdwBin              parent_instance;

  GtkWidget          *content;
  AdwAvatar          *avatar;
  GtkLabel           *name;
  GtkLabel           *count;
  GtkImage           *type;
  GtkLabel           *details;
  GtkButton          *button;
  GtkWidget          *popover;

  GSimpleActionGroup *actions;

  CallsCallGroup     *group;
  CallsBestMatch     *contact;
  GBindingGroup      *contact_bindings;
  GSignalGroup       *contact_signals;

#ifdef HAVE_PRIEL
  GtkWidget          *context_bin;
  GtkWidget          *swipe_bin;
#endif
};

G_DEFINE_TYPE (CallsHistoryRow, calls_history_row, ADW_TYPE_BIN)

static void
set_action_enabled (CallsHistoryRow *self,
                    const char      *name,
                    gboolean         enabled)
{
  GAction *action = g_action_map_lookup_action (G_ACTION_MAP (self->actions), name);

  g_simple_action_set_enabled (G_SIMPLE_ACTION (action), enabled);
}


static void
update_actions (CallsHistoryRow *self)
{
  CallsContactsProvider *provider = calls_manager_get_contacts_provider (calls_manager_get_default ());
  const char *target = calls_call_group_get_target (self->group);
  gboolean has_target = !STR_IS_NULL_OR_EMPTY (target);
  gboolean is_phone = g_strcmp0 (calls_call_group_get_protocol (self->group), "tel") == 0;

  set_action_enabled (self, "copy-number", has_target);
  set_action_enabled (self, "new-sms", has_target && is_phone && calls_can_write_message ());
  set_action_enabled (self, "new-contact",
                      self->contact &&
                      !calls_best_match_has_individual (self->contact) &&
                      calls_contacts_provider_get_can_add_contacts (provider));
}


static void
delete_activated (GSimpleAction *action,
                  GVariant      *parameter,
                  gpointer       user_data)
{
  CallsHistoryRow *self = CALLS_HISTORY_ROW (user_data);

  g_autoptr (GVariant) ids = g_variant_ref_sink (calls_call_group_get_ids (self->group));

  gtk_widget_activate_action_variant (GTK_WIDGET (self), "history.delete-calls", ids);
}


static void
copy_number_activated (GSimpleAction *action,
                       GVariant      *parameter,
                       gpointer       user_data)
{
  CallsHistoryRow *self = CALLS_HISTORY_ROW (user_data);

  gtk_widget_activate_action (GTK_WIDGET (self), "app.copy-number", "s", calls_call_group_get_target (self->group));
}


static void
new_contact_activated (GSimpleAction *action,
                       GVariant      *parameter,
                       gpointer       user_data)
{
  CallsHistoryRow *self = CALLS_HISTORY_ROW (user_data);

  calls_contacts_provider_add_new_contact (calls_manager_get_contacts_provider (calls_manager_get_default ()),
                                           calls_best_match_get_phone_number (self->contact));
}


static void
new_sms_activated (GSimpleAction *action,
                   GVariant      *parameter,
                   gpointer       user_data)
{
  CallsHistoryRow *self = CALLS_HISTORY_ROW (user_data);

  gtk_widget_activate_action (GTK_WIDGET (self), "history.new-sms", "s", calls_call_group_get_target (self->group));
}


static const GActionEntry entries[] =
{
  { "delete-call", delete_activated },
  { "copy-number", copy_number_activated },
  { "new-contact", new_contact_activated },
  { "new-sms", new_sms_activated },
};


/* The same for all rows: what it does is in their actions */
static GMenuModel *
get_menu (void)
{
  static GMenuModel *menu = NULL;

  if (!menu) {
    g_autoptr (GtkBuilder) builder = gtk_builder_new_from_resource ("/org/gnome/Calls/ui/history-menu.ui");

    menu = g_object_ref (G_MENU_MODEL (gtk_builder_get_object (builder, "context_menu")));
  }

  return menu;
}


#ifdef HAVE_PRIEL
/* Never seen. Priel makes the widgets of a menu as soon as it has one, for up to 200 rows, although nobody opens
 * those of most rows. But without one a long press does nothing (atoll-os/priel#62) */
static GMenuModel *
get_placeholder (void)
{
  static GMenu *menu = NULL;

  if (!menu) {
    menu = g_menu_new ();
    g_menu_append (menu, "…", "row-history.delete-call");
  }

  return G_MENU_MODEL (menu);
}


static void
on_setup_menu (CallsHistoryRow *self)
{
  update_actions (self);
  priel_context_bin_set_menu_model (PRIEL_CONTEXT_BIN (self->context_bin), get_menu ());
}


static PrielSwipeAction *
new_swipe_action (const char    *title,
                  const char    *icon_name,
                  PrielSwipeRole role,
                  const char    *action_name,
                  GVariant      *target)
{
  PrielSwipeAction *action = priel_swipe_action_new ();

  priel_swipe_action_set_title (action, title);
  priel_swipe_action_set_icon_name (action, icon_name);
  priel_swipe_action_set_role (action, role);
  priel_swipe_action_set_action_target_value (action, target);
  priel_swipe_action_set_action_name (action, action_name);

  return action;
}


/* A swipe acts when its animation is over, and the list may have given the row to another call by
 * then. So the action holds what was swiped, and every call gets new ones: with another target in the
 * old one the swipe would write to somebody else */
static void
update_swipe_actions (CallsHistoryRow *self)
{
  g_autoptr (PrielSwipeAction) message = NULL;
  g_autoptr (PrielSwipeAction) delete = NULL;

  /* as in the menu, see update_actions () */
  if (self->group && g_action_group_get_action_enabled (G_ACTION_GROUP (self->actions), "new-sms")) {
    g_autoptr (GVariant) number = g_variant_ref_sink (g_variant_new_string (calls_call_group_get_target (self->group)));

    message = new_swipe_action (_("Message"), "chat-message-new-symbolic", PRIEL_SWIPE_ROLE_ACCENT,
                                "history.new-sms", number);
  }

  if (self->group) {
    g_autoptr (GVariant) ids = g_variant_ref_sink (calls_call_group_get_ids (self->group));

    delete = new_swipe_action (_("Delete"), "user-trash-symbolic", PRIEL_SWIPE_ROLE_DESTRUCTIVE,
                               "history.delete-calls", ids);
    priel_swipe_action_set_dismisses (delete, TRUE);
  }

  priel_swipe_bin_set_start_action (PRIEL_SWIPE_BIN (self->swipe_bin), message);
  priel_swipe_bin_set_end_action (PRIEL_SWIPE_BIN (self->swipe_bin), delete);
}


static void
close_menu (CallsHistoryRow *self)
{
  priel_context_bin_popdown (PRIEL_CONTEXT_BIN (self->context_bin));
}


static void
add_touch (CallsHistoryRow *self)
{
  self->context_bin = priel_context_bin_new ();
  self->swipe_bin = priel_swipe_bin_new ();

  g_object_ref (self->content);
  adw_bin_set_child (ADW_BIN (self), NULL);
  priel_swipe_bin_set_child (PRIEL_SWIPE_BIN (self->swipe_bin), self->content);
  g_object_unref (self->content);

  priel_context_bin_set_child (PRIEL_CONTEXT_BIN (self->context_bin), self->swipe_bin);
  priel_context_bin_set_menu_model (PRIEL_CONTEXT_BIN (self->context_bin), get_placeholder ());
  g_signal_connect_object (self->context_bin, "setup-menu",
                           G_CALLBACK (on_setup_menu), self, G_CONNECT_SWAPPED);

  adw_bin_set_child (ADW_BIN (self), self->context_bin);
}
#else
static void
close_menu (CallsHistoryRow *self)
{
  if (self->popover)
    gtk_popover_popdown (GTK_POPOVER (self->popover));
}


static void
show_menu (CallsHistoryRow *self,
           double           x,
           double           y)
{
  update_actions (self);

  if (!self->popover) {
    self->popover = gtk_popover_menu_new_from_model (get_menu ());
    gtk_widget_set_parent (self->popover, GTK_WIDGET (self));
  }
  gtk_popover_set_pointing_to (GTK_POPOVER (self->popover), &(GdkRectangle) { x, y, 1, 1 });
  gtk_popover_popup (GTK_POPOVER (self->popover));
}


static void
on_long_pressed (GtkGestureLongPress *gesture,
                 double               x,
                 double               y,
                 CallsHistoryRow     *self)
{
  gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
  show_menu (self, x, y);
}


static void
on_right_clicked (GtkGestureClick *gesture,
                  int              n_press,
                  double           x,
                  double           y,
                  CallsHistoryRow *self)
{
  show_menu (self, x, y);
}


static void
menu_popup_activated (GtkWidget  *widget,
                      const char *name,
                      GVariant   *parameter)
{
  show_menu (CALLS_HISTORY_ROW (widget), gtk_widget_get_width (widget) / 2.0, gtk_widget_get_height (widget) / 2.0);
}


static void
add_touch (CallsHistoryRow *self)
{
  GtkGesture *gesture;

  gesture = gtk_gesture_click_new ();
  gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (gesture), GDK_BUTTON_SECONDARY);
  g_signal_connect (gesture, "pressed", G_CALLBACK (on_right_clicked), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (gesture));

  gesture = gtk_gesture_long_press_new ();
  gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (gesture), TRUE);
  g_signal_connect (gesture, "pressed", G_CALLBACK (on_long_pressed), self);
  gtk_widget_add_controller (GTK_WIDGET (self), GTK_EVENT_CONTROLLER (gesture));
}
#endif


static void
update_avatar (CallsHistoryRow *self)
{
  calls_avatar_set_icon (self->avatar, self->contact ? calls_best_match_get_avatar_icon (self->contact) : NULL);
}


static void
calls_history_row_dispose (GObject *object)
{
  CallsHistoryRow *self = CALLS_HISTORY_ROW (object);

  g_clear_pointer (&self->popover, gtk_widget_unparent);
  g_clear_object (&self->contact_bindings);
  g_clear_object (&self->contact_signals);
  g_clear_object (&self->contact);
  g_clear_object (&self->group);
  g_clear_object (&self->actions);

  G_OBJECT_CLASS (calls_history_row_parent_class)->dispose (object);
}


static void
calls_history_row_class_init (CallsHistoryRowClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->dispose = calls_history_row_dispose;

  gtk_widget_class_set_template_from_resource (widget_class, "/org/gnome/Calls/ui/history-row.ui");
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryRow, content);
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryRow, avatar);
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryRow, name);
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryRow, count);
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryRow, type);
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryRow, details);
  gtk_widget_class_bind_template_child (widget_class, CallsHistoryRow, button);

#ifndef HAVE_PRIEL
  gtk_widget_class_install_action (widget_class, "menu.popup", NULL, menu_popup_activated);
  gtk_widget_class_add_binding_action (widget_class, GDK_KEY_Menu, 0, "menu.popup", NULL);
  gtk_widget_class_add_binding_action (widget_class, GDK_KEY_F10, GDK_SHIFT_MASK, "menu.popup", NULL);
#endif
}


static void
calls_history_row_init (CallsHistoryRow *self)
{
  gtk_widget_init_template (GTK_WIDGET (self));

  self->actions = g_simple_action_group_new ();
  g_action_map_add_action_entries (G_ACTION_MAP (self->actions), entries, G_N_ELEMENTS (entries), self);
  gtk_widget_insert_action_group (GTK_WIDGET (self), "row-history", G_ACTION_GROUP (self->actions));

  self->contact_bindings = g_binding_group_new ();
  g_binding_group_bind_full (self->contact_bindings, "primary-info", self->name, "label", G_BINDING_SYNC_CREATE,
                             calls_number_isolate_binding, NULL, NULL, NULL);
  g_binding_group_bind (self->contact_bindings, "primary-info", self->avatar, "text", G_BINDING_SYNC_CREATE);
  g_binding_group_bind (self->contact_bindings, "has-individual", self->avatar, "show-initials", G_BINDING_SYNC_CREATE);
  self->contact_signals = g_signal_group_new (CALLS_TYPE_BEST_MATCH);
  g_signal_group_connect_swapped (self->contact_signals, "notify::avatar", G_CALLBACK (update_avatar), self);

  add_touch (self);
  calls_widget_only_tap (GTK_WIDGET (self->button));
}


GtkWidget *
calls_history_row_new (void)
{
  return g_object_new (CALLS_TYPE_HISTORY_ROW, NULL);
}


/* The button that calls is the application's action, which knows if there is a modem */
static void
update_call_action (CallsHistoryRow *self)
{
  const char *target = calls_call_group_get_target (self->group);
  const char *protocol = calls_call_group_get_protocol (self->group);
  g_autofree char *name = NULL;
  /* TODO add origin ID to action target */
  g_autoptr (GVariant) value = g_variant_ref_sink (g_variant_new ("(ss)", target ? target : "", ""));

  /* Fall back to "app.dial-tel" action if no protocol was given */
  if (!STR_IS_NULL_OR_EMPTY (target))
    name = g_strdup_printf ("app.dial-%s", protocol ? protocol : "tel");

  gtk_actionable_set_action_name (GTK_ACTIONABLE (self->button), NULL);
  gtk_actionable_set_action_target_value (GTK_ACTIONABLE (self->button), value);
  gtk_actionable_set_action_name (GTK_ACTIONABLE (self->button), name);
}


/* @group: (nullable): NULL when the list view has no use for the row */
void
calls_history_row_set_group (CallsHistoryRow *self,
                             CallsCallGroup  *group)
{
  g_autofree char *time = NULL;
  g_autofree char *details = NULL;
  g_autofree char *count = NULL;
  CallsCallKind kind;
  guint n;

  g_return_if_fail (CALLS_IS_HISTORY_ROW (self));

  /* the menu is about the call that it was opened for */
  if (g_set_object (&self->group, group))
    close_menu (self);
  g_clear_object (&self->contact);
  g_binding_group_set_source (self->contact_bindings, NULL);
  g_signal_group_set_target (self->contact_signals, NULL);

  if (!group) {
    update_avatar (self);
#ifdef HAVE_PRIEL
    update_swipe_actions (self);
#endif
    return;
  }

  self->contact =
    calls_contacts_provider_lookup_id (calls_manager_get_contacts_provider (calls_manager_get_default ()),
                                       calls_call_group_get_target (group));
  if (self->contact)
    g_binding_group_set_source (self->contact_bindings, self->contact);
  else
    gtk_label_set_label (self->name, calls_best_match_get_primary_info (NULL));

  g_signal_group_set_target (self->contact_signals, self->contact);
  update_avatar (self);

  n = calls_call_group_get_n_records (group);
  count = g_strdup_printf ("(%u)", n);
  gtk_label_set_label (self->count, count);
  gtk_widget_set_visible (GTK_WIDGET (self->count), n > 1);

  kind = calls_call_record_get_kind (calls_call_group_get_record (group, 0));
  time = g_date_time_format (calls_call_group_get_time (group), "%R");
  /* Translators: what a call in the history was, and when: "Missed · 11:58" */
  details = g_strdup_printf (_("%s · %s"), calls_call_kind_to_string (kind), time);
  gtk_label_set_label (self->details, details);
  gtk_image_set_from_icon_name (self->type, calls_call_kind_get_icon_name (kind));

  if (kind == CALLS_CALL_KIND_MISSED)
    gtk_widget_add_css_class (GTK_WIDGET (self), "missed");
  else
    gtk_widget_remove_css_class (GTK_WIDGET (self), "missed");

  update_actions (self);
  update_call_action (self);
#ifdef HAVE_PRIEL
  update_swipe_actions (self);
#endif
}
