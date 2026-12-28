/*
 * Copyright (C) 2026 The Atoll authors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "calls-avatar.h"

#include <glib/gstdio.h>
#include <math.h>

/*
 * The pictures of contacts, for an avatar that may be for somebody else a moment later.
 *
 * A photo is as big as the camera made it, and to read one takes longer than a frame. So it is read in a
 * thread and shrunk to the pixels it is shown at, and the last ones are kept. How it is done comes from the
 * list of our Contacts (contacts-avatar-cache.vala in atoll-os/gnome-contacts).
 *
 * The call window does not use this: it needs its only picture large and at once.
 */

#define MAX_READING 3

typedef struct {
  GdkTexture *texture;
  gsize       bytes;
  char       *stamp;
  GList      *link;      /* in "used", its data is the key */
} Entry;

typedef struct {
  AdwAvatar    *avatar;  /* weak */
  GCancellable *cancellable;
  GFile        *file;
  int           pixels;
  char         *key;
  char         *stamp;
} Request;

/* What an avatar shows or waits for */
typedef struct {
  GLoadableIcon *icon;
  GCancellable  *loading;
} State;

static GHashTable *entries;
static GQueue used = G_QUEUE_INIT;          /* the last one first */
static GQueue waiting = G_QUEUE_INIT;
static gsize cached;
static gsize max_cached = CALLS_AVATAR_CACHE_SIZE;
static guint n_reading;
static guint n_read;


static void
entry_free (gpointer data)
{
  Entry *entry = data;

  cached -= entry->bytes;
  g_free (entry->link->data);
  g_queue_delete_link (&used, entry->link);
  g_object_unref (entry->texture);
  g_free (entry->stamp);
  g_free (entry);
}


static void
request_free (Request *request)
{
  g_clear_weak_pointer (&request->avatar);
  g_object_unref (request->cancellable);
  g_object_unref (request->file);
  g_free (request->key);
  g_free (request->stamp);
  g_free (request);
}


/* An address book may write a new picture under the name of the old one */
static char *
get_stamp (GFile *file)
{
  const char *path = g_file_peek_path (file);
  GStatBuf info;

  if (!path || g_stat (path, &info) != 0)
    return NULL;

  return g_strdup_printf ("%" G_GINT64_FORMAT ".%ld %" G_GINT64_FORMAT " %" G_GUINT64_FORMAT,
                          (gint64) info.st_mtim.tv_sec, (long) info.st_mtim.tv_nsec,
                          (gint64) info.st_size, (guint64) info.st_ino);
}


static GdkTexture *
look_up (const char *key,
         const char *stamp)
{
  Entry *entry = entries ? g_hash_table_lookup (entries, key) : NULL;

  if (!entry)
    return NULL;

  if (g_strcmp0 (entry->stamp, stamp) != 0) {
    g_hash_table_remove (entries, key);
    return NULL;
  }

  g_queue_unlink (&used, entry->link);
  g_queue_push_head_link (&used, entry->link);

  return entry->texture;
}


static void
keep (const char *key,
      const char *stamp,
      GdkTexture *texture)
{
  gsize bytes = (gsize) gdk_texture_get_width (texture) * gdk_texture_get_height (texture) * 4;
  Entry *entry;

  if (!entries)
    entries = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, entry_free);
  g_hash_table_remove (entries, key);
  if (!stamp || bytes > max_cached)
    return;

  while (cached + bytes > max_cached)
    g_hash_table_remove (entries, g_queue_peek_tail (&used));

  entry = g_new0 (Entry, 1);
  entry->texture = g_object_ref (texture);
  entry->bytes = bytes;
  entry->stamp = g_strdup (stamp);
  g_queue_push_head (&used, g_strdup (key));
  entry->link = g_queue_peek_head_link (&used);
  cached += bytes;
  g_hash_table_insert (entries, g_strdup (key), entry);
}


/* In a thread. The shorter side gets as many pixels as asked for: the avatar is round and shows the middle */
static void
read_picture (GTask        *task,
              gpointer      source,
              gpointer      data,
              GCancellable *cancellable)
{
  Request *request = data;
  g_autoptr (GdkTexture) texture = NULL;
  g_autoptr (GdkTextureDownloader) downloader = NULL;
  g_autoptr (GBytes) bytes = NULL;
  g_autoptr (GError) error = NULL;
  cairo_surface_t *big, *small;
  cairo_t *cr;
  gsize stride;
  double scale;
  int width, height;

  texture = gdk_texture_new_from_file (request->file, &error);
  if (!texture) {
    g_task_return_error (task, g_steal_pointer (&error));
    return;
  }

  scale = (double) request->pixels / MIN (gdk_texture_get_width (texture), gdk_texture_get_height (texture));
  if (scale >= 1) {
    g_task_return_pointer (task, g_steal_pointer (&texture), g_object_unref);
    return;
  }

  downloader = gdk_texture_downloader_new (texture);
  gdk_texture_downloader_set_format (downloader, GDK_MEMORY_DEFAULT);
  bytes = gdk_texture_downloader_download_bytes (downloader, &stride);
  big = cairo_image_surface_create_for_data ((guchar *) g_bytes_get_data (bytes, NULL), CAIRO_FORMAT_ARGB32,
                                             gdk_texture_get_width (texture), gdk_texture_get_height (texture),
                                             stride);

  width = ceil (gdk_texture_get_width (texture) * scale);
  height = ceil (gdk_texture_get_height (texture) * scale);
  small = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, width, height);
  cr = cairo_create (small);
  cairo_scale (cr, scale, scale);
  cairo_set_source_surface (cr, big, 0, 0);
  cairo_pattern_set_filter (cairo_get_source (cr), CAIRO_FILTER_GOOD);
  cairo_pattern_set_extend (cairo_get_source (cr), CAIRO_EXTEND_PAD);
  cairo_paint (cr);
  cairo_destroy (cr);
  cairo_surface_flush (small);
  cairo_surface_destroy (big);

  g_clear_pointer (&bytes, g_bytes_unref);
  bytes = g_bytes_new_with_free_func (cairo_image_surface_get_data (small),
                                      height * cairo_image_surface_get_stride (small),
                                      (GDestroyNotify) cairo_surface_destroy, small);
  g_task_return_pointer (task,
                         gdk_memory_texture_new (width, height, GDK_MEMORY_DEFAULT, bytes,
                                                 cairo_image_surface_get_stride (small)),
                         g_object_unref);
}


static void read_next (void);


static void
show_picture (Request    *request,
              GdkTexture *texture)
{
  /* it is cancelled when the avatar is for somebody else by now */
  if (request->avatar && !g_cancellable_is_cancelled (request->cancellable))
    adw_avatar_set_custom_image (request->avatar, GDK_PAINTABLE (texture));
}


static void
on_picture_read (GObject      *source,
                 GAsyncResult *result,
                 gpointer      unused)
{
  Request *request = g_task_get_task_data (G_TASK (result));
  g_autoptr (GError) error = NULL;
  g_autoptr (GdkTexture) texture = g_task_propagate_pointer (G_TASK (result), &error);

  n_reading--;
  if (texture) {
    keep (request->key, request->stamp, texture);
    show_picture (request, texture);
  } else {
    g_debug ("Failed to load avatar icon: %s", error->message);
  }
  read_next ();
}


/* Only a few at a time. A list that is flung asks for many that are out of sight a moment later: those are
 * cancelled before their turn. One that is being read is read to the end, or a slow phone would start it
 * again and again. */
static void
read_next (void)
{
  while (n_reading < MAX_READING && !g_queue_is_empty (&waiting)) {
    Request *request = g_queue_pop_head (&waiting);
    g_autoptr (GTask) task = NULL;
    GdkTexture *texture;

    if (g_cancellable_is_cancelled (request->cancellable)) {
      request_free (request);
      continue;
    }

    /* from before reading: if the file changes meanwhile, it is read again */
    g_free (request->stamp);
    request->stamp = get_stamp (request->file);
    texture = look_up (request->key, request->stamp);
    if (texture) {
      show_picture (request, texture);
      request_free (request);
      continue;
    }

    n_reading++;
    n_read++;
    task = g_task_new (NULL, NULL, on_picture_read, NULL);
    g_task_set_task_data (task, request, (GDestroyNotify) request_free);
    g_task_run_in_thread (task, read_picture);
  }
}


static void
state_free (gpointer data)
{
  State *state = data;

  g_cancellable_cancel (state->loading);
  g_clear_object (&state->loading);
  g_clear_object (&state->icon);
  g_free (state);
}


static void
update (AdwAvatar *avatar)
{
  State *state = g_object_get_data (G_OBJECT (avatar), "calls-avatar");
  g_autofree char *key = NULL;
  g_autofree char *stamp = NULL;
  GdkTexture *texture;
  Request *request;
  GFile *file;
  int pixels;

  /* an older picture must not arrive after this one */
  g_cancellable_cancel (state->loading);
  g_clear_object (&state->loading);

  if (!G_IS_FILE_ICON (state->icon)) {
    adw_avatar_set_custom_image (avatar, NULL);
    return;
  }

  file = g_file_icon_get_file (G_FILE_ICON (state->icon));
  pixels = adw_avatar_get_size (avatar) * gtk_widget_get_scale_factor (GTK_WIDGET (avatar));
  key = g_strdup_printf ("%d %s", pixels, g_file_peek_path (file));
  stamp = get_stamp (file);
  texture = look_up (key, stamp);
  /* until it is there the initials, and not the picture of the one before */
  adw_avatar_set_custom_image (avatar, GDK_PAINTABLE (texture));
  if (texture)
    return;

  state->loading = g_cancellable_new ();
  request = g_new0 (Request, 1);
  g_set_weak_pointer (&request->avatar, avatar);
  request->cancellable = g_object_ref (state->loading);
  request->file = g_object_ref (file);
  request->pixels = pixels;
  request->key = g_steal_pointer (&key);
  g_queue_push_tail (&waiting, request);
  read_next ();
}


/**
 * calls_avatar_set_icon:
 * @avatar: An avatar
 * @icon: (nullable): The picture of a contact
 *
 * Shows @icon as soon as it is read, and nothing until then. Whatever @avatar still waits for is
 * forgotten.
 */
void
calls_avatar_set_icon (AdwAvatar     *avatar,
                       GLoadableIcon *icon)
{
  State *state;

  g_return_if_fail (ADW_IS_AVATAR (avatar));
  g_return_if_fail (!icon || G_IS_LOADABLE_ICON (icon));

  state = g_object_get_data (G_OBJECT (avatar), "calls-avatar");
  if (!state) {
    if (!icon)
      return;
    state = g_new0 (State, 1);
    g_object_set_data_full (G_OBJECT (avatar), "calls-avatar", state, state_free);
    /* as sharp as the screen, also on another one */
    g_signal_connect (avatar, "notify::scale-factor", G_CALLBACK (update), NULL);
  }

  g_set_object (&state->icon, icon);
  update (avatar);
}


void
calls_avatar_set_cache_size (gsize max_bytes)
{
  max_cached = max_bytes;
  while (cached > max_cached)
    g_hash_table_remove (entries, g_queue_peek_tail (&used));
}


gsize
calls_avatar_get_cached (void)
{
  return cached;
}


/* How many files were read since the start */
guint
calls_avatar_get_n_read (void)
{
  return n_read;
}
