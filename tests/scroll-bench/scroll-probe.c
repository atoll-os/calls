/*
 * SPDX-FileCopyrightText: 2026 The Atoll authors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Loaded into an unchanged GTK 4 app with LD_PRELOAD. It times what the app does in the "bind" and
 * "unbind" of its lists, scrolls the longest list by itself, and prints how long the frames took.
 * With SCROLL_PROBE=seed it instead fills an empty address book and an empty history with invented contacts
 * and calls, and quits.
 *
 * From atoll-os/gnome-contacts, which measures its list with it.
 *
 * It prints numbers only, never anything out of the list.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <gtk/gtk.h>

#define MAX_SAMPLES 60000

typedef struct {
  double *v;
  guint   n;
} Samples;

enum { ROW_SETUP_WORK, ROW_BIND_WORK, ROW_UNBIND_WORK, FRAME_WORK, ROW_BIND, ROW_UNBIND, HEADER_BIND, HEADER_UNBIND, FRAME_LIST, FRAME_ALL, FRAME_CPU, INTERVAL, N_SERIES };

static const char *const series_names[N_SERIES] = { "row setup, k-instr", "row bind, k-instr", "row unbind, k-instr", "until paint, k-instr",
                                                    "row bind",        "row unbind", "header bind",
                                                    "header unbind",   "frame until paint",
                                                    "frame, whole",    "frame, cpu", "frame interval" };

static Samples series[N_SERIES];
static guint   n_apps, n_pictures, n_numbers;
static double  leg_work;
static gboolean measuring;

/* How many instructions the main thread has run, which does not depend on what else the computer does or how
 * fast its clock runs. Without permission for it these lines are left out. */
static double
k_instructions (void)
{
  static int fd = -2;
  guint64    count = 0;

  if (fd == -2) {
    struct perf_event_attr attr = { .type = PERF_TYPE_HARDWARE, .size = sizeof attr,
                                    .config = PERF_COUNT_HW_INSTRUCTIONS, .exclude_kernel = 1, .exclude_hv = 1 };
    fd = syscall (SYS_perf_event_open, &attr, 0, -1, -1, 0);
  }
  if (fd < 0 || read (fd, &count, sizeof count) != sizeof count)
    return -1;
  return count / 1e3;
}

static double
now_ms (clockid_t clock)
{
  struct timespec t;

  clock_gettime (clock, &t);
  return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static void
add (int which, double value)
{
  Samples *s = &series[which];

  if (!s->v)
    s->v = malloc (MAX_SAMPLES * sizeof (double));
  if (measuring && s->n < MAX_SAMPLES)
    s->v[s->n++] = value;
}

/* ---- the handlers of the lists ---- */

static double handler_start, handler_work;

static void
before_cb (void)
{
  handler_work = k_instructions ();
  handler_start = now_ms (CLOCK_THREAD_CPUTIME_ID);
}

static void
after_cb (GtkSignalListItemFactory *factory G_GNUC_UNUSED, GObject *item, gpointer what)
{
  gboolean is_bind = GPOINTER_TO_INT (what) == 1;
  double took = now_ms (CLOCK_THREAD_CPUTIME_ID) - handler_start;
  double work = k_instructions () - handler_work;

  if (GPOINTER_TO_INT (what) == 2) {
    if (GTK_IS_LIST_ITEM (item) && handler_work >= 0)
      add (ROW_SETUP_WORK, work);
    return;
  }
  if (GTK_IS_LIST_ITEM (item) && handler_work >= 0)
    add (is_bind ? ROW_BIND_WORK : ROW_UNBIND_WORK, work);
  if (GTK_IS_LIST_ITEM (item))
    add (is_bind ? ROW_BIND : ROW_UNBIND, took);
  else
    add (is_bind ? HEADER_BIND : HEADER_UNBIND, took);
}

static gulong (*real_connect_data) (gpointer, const char *, GCallback, gpointer, GClosureNotify, GConnectFlags);
static gulong (*real_connect_object) (gpointer, const char *, GCallback, gpointer, GConnectFlags);

static gboolean
is_list_signal (gpointer instance, const char *name)
{
  return name && (!strcmp (name, "bind") || !strcmp (name, "unbind") || !strcmp (name, "setup")) && GTK_IS_SIGNAL_LIST_ITEM_FACTORY (instance);
}

static void
surround (gpointer instance, const char *name, gboolean before)
{
  if (!real_connect_data)
    real_connect_data = dlsym (RTLD_NEXT, "g_signal_connect_data");
  real_connect_data (instance, name, before ? G_CALLBACK (before_cb) : G_CALLBACK (after_cb),
                     GINT_TO_POINTER (!strcmp (name, "bind") ? 1 : !strcmp (name, "setup") ? 2 : 0), NULL, 0);
}

gulong
g_signal_connect_data (gpointer instance, const char *name, GCallback cb, gpointer data, GClosureNotify destroy,
                       GConnectFlags flags)
{
  gboolean ours = is_list_signal (instance, name);
  gulong   id;

  if (!real_connect_data)
    real_connect_data = dlsym (RTLD_NEXT, "g_signal_connect_data");
  if (ours)
    surround (instance, name, TRUE);
  id = real_connect_data (instance, name, cb, data, destroy, flags);
  if (ours)
    surround (instance, name, FALSE);
  return id;
}

gulong
g_signal_connect_object (gpointer instance, const char *name, GCallback cb, gpointer object, GConnectFlags flags)
{
  gboolean ours = is_list_signal (instance, name);
  gulong   id;

  if (!real_connect_object)
    real_connect_object = dlsym (RTLD_NEXT, "g_signal_connect_object");
  if (ours)
    surround (instance, name, TRUE);
  id = real_connect_object (instance, name, cb, object, flags);
  if (ours)
    surround (instance, name, FALSE);
  return id;
}

/* ---- calls that ask the disk or another process ---- */

GAppInfo *
g_app_info_get_default_for_uri_scheme (const char *scheme)
{
  static GAppInfo *(*real) (const char *);

  if (!real)
    real = dlsym (RTLD_NEXT, "g_app_info_get_default_for_uri_scheme");
  if (measuring)
    n_apps++;
  return real (scheme);
}

gpointer
gly_loader_new_for_stream (GInputStream *stream)
{
  static gpointer (*real) (GInputStream *);

  if (!real)
    real = dlsym (RTLD_NEXT, "gly_loader_new_for_stream");
  if (measuring)
    n_pictures++;
  return real (stream);
}

gpointer
gly_loader_new (GFile *file)
{
  static gpointer (*real) (GFile *);

  if (!real)
    real = dlsym (RTLD_NEXT, "gly_loader_new");
  if (measuring)
    n_pictures++;
  return real (file);
}

/* Reads a phone number, to compare it */
gpointer
e_phone_number_from_string (const char *number, const char *country, GError **error)
{
  static gpointer (*real) (const char *, const char *, GError **);

  if (!real)
    real = dlsym (RTLD_NEXT, "e_phone_number_from_string");
  n_numbers++;
  return real (number, country, error);
}

GdkTexture *
gdk_texture_new_from_file (GFile *file, GError **error)
{
  static GdkTexture *(*real) (GFile *, GError **);

  if (!real)
    real = dlsym (RTLD_NEXT, "gdk_texture_new_from_file");
  if (measuring)
    g_atomic_int_inc (&n_pictures);
  return real (file, error);
}

/* ---- what it must not reach ---- */

static guint n_refused;

/* The screen, and what is in the throw-away folder or on the bus of this run. Not the system bus with the modem,
 * not the session of the person, and no network */
static gboolean
may_connect (const struct sockaddr *address, socklen_t length)
{
  const struct sockaddr_un *un = (const struct sockaddr_un *) address;
  const char *dir = getenv ("SCROLL_PROBE_DIR"), *screen = getenv ("WAYLAND_DISPLAY");
  char path[sizeof un->sun_path + 1] = "";

  if (address->sa_family != AF_UNIX || length <= sizeof (sa_family_t))
    return FALSE;
  memcpy (path, un->sun_path, MIN (length - sizeof (sa_family_t), sizeof un->sun_path));
  if (path[0] == 0)
    memmove (path, path + 1, sizeof path - 1);
  if (strstr (path, "/../"))
    return FALSE;

  return (screen && !strcmp (path, screen)) ||
         (dir && *dir && g_str_has_prefix (path, dir) && path[strlen (dir)] == '/');
}

int
connect (int fd, const struct sockaddr *address, socklen_t length)
{
  static int (*real) (int, const struct sockaddr *, socklen_t);

  if (!real)
    real = dlsym (RTLD_NEXT, "connect");
  if (getenv ("SCROLL_PROBE") && !may_connect (address, length)) {
    g_atomic_int_inc (&n_refused);
    errno = EACCES;
    return -1;
  }
  return real (fd, address, length);
}

static void
stop_unless (gboolean fine, const char *what)
{
  if (fine)
    return;
  fprintf (stderr, "scroll-probe: %s, stopping\n", what);
  _exit (2);
}

static void
check_alone (const char *dir)
{
  const char *system_bus = g_getenv ("DBUS_SYSTEM_BUS_ADDRESS"), *session_bus = g_getenv ("DBUS_SESSION_BUS_ADDRESS");
  g_autofree char *nowhere = NULL;
  GSettingsSchemaSource *schemas = g_settings_schema_source_get_default ();
  g_autoptr (GSettingsSchema) schema = NULL;

  stop_unless (dir && *dir == '/', "no folder of its own");
  nowhere = g_strdup_printf ("unix:path=%s/", dir);
  stop_unless (g_str_has_prefix (g_get_user_data_dir (), dir) && g_str_has_prefix (g_get_user_config_dir (), dir) &&
               g_str_has_prefix (g_get_user_runtime_dir (), dir) && g_str_has_prefix (g_get_home_dir (), dir),
               "not in its own folder");
  stop_unless (system_bus && g_str_has_prefix (system_bus, nowhere), "the system bus could be reached");
  stop_unless (session_bus && g_str_has_prefix (session_bus, nowhere), "not on a bus of its own");
  stop_unless (!g_getenv ("CALLS_RECORD_DIR") && !g_getenv ("CALLS_SIP_ACCOUNT_FILE"), "a history from outside");

  if (schemas)
    schema = g_settings_schema_source_lookup (schemas, "org.gnome.Calls", TRUE);
  if (schema) {
    g_autoptr (GSettings) settings = g_settings_new_full (schema, NULL, NULL);
    g_auto (GStrv) plugins = g_settings_get_strv (settings, "autoload-plugins");

    stop_unless (!plugins[0], "Calls would load its modem");
  }
}

/* ---- frames ---- */

static double frame_work, frame_start, frame_cpu_start, last_start;
static gboolean frame_open;

static void
before_paint_cb (void)
{
  frame_start = now_ms (CLOCK_MONOTONIC);
  frame_cpu_start = now_ms (CLOCK_THREAD_CPUTIME_ID);
  frame_work = k_instructions ();
  frame_open = TRUE;
  if (last_start > 0)
    add (INTERVAL, frame_start - last_start);
  last_start = frame_start;
}

static void
paint_cb (void)
{
  if (frame_open && frame_work >= 0)
    add (FRAME_WORK, k_instructions () - frame_work);
  if (frame_open)
    add (FRAME_LIST, now_ms (CLOCK_THREAD_CPUTIME_ID) - frame_cpu_start);
}

static void
after_paint_cb (void)
{
  if (!frame_open)
    return;
  frame_open = FALSE;
  add (FRAME_ALL, now_ms (CLOCK_MONOTONIC) - frame_start);
  add (FRAME_CPU, now_ms (CLOCK_THREAD_CPUTIME_ID) - frame_cpu_start);
}

/* ---- the report ---- */

static int
compare (const void *a, const void *b)
{
  double x = *(const double *) a, y = *(const double *) b;

  return (x > y) - (x < y);
}

static void
report (const char *title, double refresh)
{
  printf ("\n%s\n%-22s %6s %8s %8s %8s %8s\n", title, "ms", "count", "mean", "median", "p95", "max");
  for (int i = 0; i < N_SERIES; i++) {
    Samples *s = &series[i];
    double   sum = 0;

    if (s->n == 0)
      continue;
    qsort (s->v, s->n, sizeof (double), compare);
    for (guint k = 0; k < s->n; k++)
      sum += s->v[k];
    printf ("%-22s %6u %8.3f %8.3f %8.3f %8.3f\n", series_names[i], s->n, sum / s->n, s->v[s->n / 2],
            s->v[(guint) (s->n * 0.95)], s->v[s->n - 1]);
  }

  {
    Samples *s = &series[INTERVAL];
    guint    late = 0;

    for (guint k = 0; k < s->n; k++)
      late += s->v[k] > refresh * 1.5;
    printf ("late frames: %u of %u (over %.1f ms)\n", late, s->n, refresh * 1.5);
  }
  printf ("default apps asked for: %u, pictures decoded: %u, phone numbers parsed: %u\n", n_apps, n_pictures, n_numbers);
  if (leg_work >= 0)
    printf ("main thread, everything: %.0f million instructions\n", (k_instructions () - leg_work) / 1e3);
  fflush (stdout);

  for (int i = 0; i < N_SERIES; i++)
    series[i].n = 0;
  n_apps = n_pictures = n_numbers = 0;
}

/* ---- scrolling ---- */

typedef struct {
  const char *title;
  double      speed;    /* px per second */
  double      friction; /* 0: steady */
  double      seconds;
  int         times;
} Leg;

static const Leg legs[] = {
  { "slowly down, 400 px/s", 400, 0, 6, 1 },
  { "flung down, 5 times 6000 px/s", 6000, 3, 1.4, 5 },
  { "flung back up, the same rows", -6000, 3, 1.4, 5 },
};

static GtkWidget     *list;
static guint          leg, turn;
static double         turn_start, turn_from, refresh = 1000.0 / 60;
static guint          last_n;
static int            quiet;

static void
find_list (GtkWidget *widget, guint *most)
{
  if (GTK_IS_LIST_VIEW (widget) && gtk_widget_get_mapped (widget)) {
    GtkSelectionModel *model = gtk_list_view_get_model (GTK_LIST_VIEW (widget));
    guint              n = model ? g_list_model_get_n_items (G_LIST_MODEL (model)) : 0;

    if (n > *most) {
      *most = n;
      list = widget;
    }
  }
  for (GtkWidget *c = gtk_widget_get_first_child (widget); c; c = gtk_widget_get_next_sibling (c))
    find_list (c, most);
}

static gboolean
next_leg_cb (gpointer data G_GNUC_UNUSED);

static gboolean
tick_cb (GtkWidget *widget, GdkFrameClock *clock, gpointer data G_GNUC_UNUSED)
{
  GtkAdjustment *adj = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (list));
  const Leg     *l = &legs[leg];
  double         now = gdk_frame_clock_get_frame_time (clock) / 1e6, t;

  if (turn_start == 0) {
    turn_start = now;
    turn_from = gtk_adjustment_get_value (adj);
  }
  t = MIN (now - turn_start, l->seconds);
  gtk_adjustment_set_value (adj, turn_from + (l->friction > 0 ? l->speed / l->friction * (1 - exp (-l->friction * t))
                                                              : l->speed * t));
  gtk_widget_queue_draw (widget);

  if (now - turn_start < l->seconds)
    return G_SOURCE_CONTINUE;

  turn_start = 0;
  if (++turn < (guint) l->times)
    return G_SOURCE_CONTINUE;

  measuring = FALSE;
  report (l->title, refresh);
  turn = 0;
  last_start = 0;
  leg++;
  g_timeout_add (700, next_leg_cb, NULL);
  return G_SOURCE_REMOVE;
}

static gboolean
next_leg_cb (gpointer data G_GNUC_UNUSED)
{
  if (leg == G_N_ELEMENTS (legs)) {
    printf ("\nconnections refused: %u\nDONE\n", n_refused);
    fflush (stdout);
    _exit (0);
  }
  last_start = 0;
  leg_work = k_instructions ();
  measuring = TRUE;
  gtk_widget_add_tick_callback (list, tick_cb, NULL, NULL);
  return G_SOURCE_REMOVE;
}

static gboolean
wait_cb (gpointer data G_GNUC_UNUSED)
{
  GListModel      *tops = gtk_window_get_toplevels ();
  guint            most = 39;
  GdkFrameClock   *clock;
  GdkMonitor      *monitor;
  GdkSurface      *surface;

  list = NULL;
  for (guint i = 0; i < g_list_model_get_n_items (tops); i++) {
    g_autoptr (GtkWidget) top = g_list_model_get_item (tops, i);
    find_list (top, &most);
  }
  if (!list)
    return G_SOURCE_CONTINUE;
  /* As on a phone, whatever size the app would have */
  gtk_window_fullscreen (GTK_WINDOW (gtk_widget_get_root (list)));
  /* The contacts trickle in: wait for two quiet seconds */
  if (most != last_n) {
    last_n = most;
    quiet = 0;
    return G_SOURCE_CONTINUE;
  }
  if (++quiet < 8)
    return G_SOURCE_CONTINUE;

  clock = gtk_widget_get_frame_clock (list);
  g_signal_connect (clock, "before-paint", G_CALLBACK (before_paint_cb), NULL);
  g_signal_connect (clock, "paint", G_CALLBACK (paint_cb), NULL);
  g_signal_connect (clock, "after-paint", G_CALLBACK (after_paint_cb), NULL);
  surface = gtk_native_get_surface (gtk_widget_get_native (list));
  monitor = gdk_display_get_monitor_at_surface (gdk_surface_get_display (surface), surface);
  if (monitor && gdk_monitor_get_refresh_rate (monitor) > 0)
    refresh = 1e6 / gdk_monitor_get_refresh_rate (monitor);

  printf ("GTK %u.%u.%u, %s, %s, %dx%d at %g, %.1f Hz, %u entries\n", gtk_get_major_version (),
          gtk_get_minor_version (), gtk_get_micro_version (), G_OBJECT_TYPE_NAME (gdk_surface_get_display (surface)),
          G_OBJECT_TYPE_NAME (gtk_native_get_renderer (gtk_widget_get_native (list))),
          gtk_widget_get_width (GTK_WIDGET (gtk_widget_get_root (list))),
          gtk_widget_get_height (GTK_WIDGET (gtk_widget_get_root (list))), gdk_surface_get_scale (surface),
          1000 / refresh, most);
  if (leg_work >= 0)
    printf ("until the list is still: %.0f million instructions, phone numbers parsed: %u\n",
            (k_instructions () - leg_work) / 1e3, n_numbers);
  n_apps = n_pictures = n_numbers = 0;
  next_leg_cb (NULL);
  return G_SOURCE_REMOVE;
}

/* ---- an address book of invented people ---- */

#define SYM(type, name, args) type (*name) args = (type (*) args) dlsym (RTLD_DEFAULT, #name); g_assert (name)

static char *
make_picture (guint seed)
{
  const int        size = 400;
  g_autofree guchar *pixels = g_malloc (size * size * 3);
  g_autoptr (GBytes) bytes = NULL;
  g_autoptr (GdkTexture) texture = NULL;
  g_autoptr (GBytes) png = NULL;

  for (int y = 0; y < size; y++)
    for (int x = 0; x < size; x++) {
      guchar *p = pixels + (y * size + x) * 3;
      p[0] = (x * (seed % 5 + 1) / 4 + seed * 37) & 0xff;
      p[1] = (y * (seed % 3 + 1) / 3 + seed * 91) & 0xff;
      p[2] = ((x ^ y) + seed * 13) & 0xff;
    }
  bytes = g_bytes_new (pixels, size * size * 3);
  texture = gdk_memory_texture_new (size, size, GDK_MEMORY_R8G8B8, bytes, size * 3);
  png = gdk_texture_save_to_png_bytes (texture);
  return g_base64_encode (g_bytes_get_data (png, NULL), g_bytes_get_size (png));
}

static void
seed (void)
{
  static const char *const given[] = { "Ada", "Bruno", "Clara", "Dario", "Edda", "Falk", "Greta", "Hanno", "Ida",
                                       "Jonte", "Kira", "Lars", "Mona", "Nils", "Olga", "Piet", "Quinn", "Rosa",
                                       "Sven", "Tilda", "Udo", "Vera", "Wim", "Xenia", "Yara" };
  static const char *const family[] = { "Adler", "Birke", "Conrad", "Dorn", "Eiche", "Farn", "Ginster", "Hasel",
                                        "Iltis", "Jasmin", "Kiefer", "Linde", "Moos", "Nessel", "Otter", "Pappel",
                                        "Quitte", "Reiher", "Salbei", "Tanne" };
  g_autoptr (GError) error = NULL;
  g_autoptr (GPtrArray) contacts = g_ptr_array_new ();
  gpointer registry, source, client;
  GSList  *list_ = NULL;

  SYM (gpointer, e_source_registry_new_sync, (GCancellable *, GError **));
  SYM (gpointer, e_source_registry_ref_builtin_address_book, (gpointer));
  SYM (gpointer, e_book_client_connect_sync, (gpointer, guint32, GCancellable *, GError **));
  SYM (gpointer, e_contact_new_from_vcard, (const char *));
  SYM (gboolean, e_book_client_add_contacts_sync, (gpointer, GSList *, guint32, GSList **, GCancellable *, GError **));

  registry = e_source_registry_new_sync (NULL, &error);
  if (!registry)
    g_error ("No registry: %s", error->message);
  source = e_source_registry_ref_builtin_address_book (registry);
  client = e_book_client_connect_sync (source, 10, NULL, &error);
  if (!client)
    g_error ("No address book: %s", error->message);

  for (int i = 0; i < 500; i++) {
    g_autoptr (GString) card = g_string_new ("BEGIN:VCARD\r\nVERSION:3.0\r\n");
    const char *a = given[i % 25], *b = family[i / 25];

    g_string_append_printf (card, "UID:scroll-%d\r\nFN:%s %s\r\nN:%s;%s;;;\r\n", i, a, b, b, a);
    /* 555-01xx is kept free for made-up numbers */
    for (int k = 0; k < i % 4; k++)
      g_string_append_printf (card, "TEL;TYPE=%s:+1 %d 555 01%02d\r\n", k == 0 ? "CELL" : k == 1 ? "HOME" : "WORK",
                              201 + i, k);
    if (i % 3 == 0)
      g_string_append_printf (card, "EMAIL:scroll%d@example.org\r\n", i);
    if (i % 3 == 1) {
      /* Files of their own in the end, but a phone needs its time to make each */
      static char *pictures[12];
      int          which = i / 3 % 12;

      if (!pictures[which])
        pictures[which] = make_picture (which);
      g_string_append_printf (card, "PHOTO;ENCODING=b;TYPE=PNG:%s\r\n", pictures[which]);
    }
    g_string_append (card, "END:VCARD\r\n");
    list_ = g_slist_prepend (list_, e_contact_new_from_vcard (card->str));
  }
  if (!e_book_client_add_contacts_sync (client, list_, 0, NULL, NULL, &error))
    g_error ("Not added: %s", error->message);
  printf ("500 invented contacts\n");
}

/* A database as Calls makes it. Four of five calls are with the invented contacts */
static void
seed_calls (void)
{
  g_autofree char *dir = g_build_filename (g_get_user_data_dir (), "calls", NULL);
  g_autofree char *path = g_build_filename (dir, "records.db", NULL);
  g_autoptr (GString) sql = g_string_new ("BEGIN; CREATE TABLE _gom_version (version INTEGER);"
                                          "INSERT INTO _gom_version VALUES (1); INSERT INTO _gom_version VALUES (2);"
                                          "INSERT INTO _gom_version VALUES (3);"
                                          "CREATE TABLE 'calls' ('id' INTEGER PRIMARY KEY AUTOINCREMENT,"
                                          "'target' TEXT,'inbound' INTEGER,'start' BLOB,'answered' BLOB,'end' BLOB,"
                                          "'protocol' TEXT,'blocked' INTEGER);");
  g_autoptr (GDateTime) now = g_date_time_new_now_utc ();
  gpointer db = NULL;
  char *message = NULL;

  SYM (int, sqlite3_open, (const char *, gpointer *));
  SYM (int, sqlite3_exec, (gpointer, const char *, gpointer, gpointer, char **));
  SYM (int, sqlite3_close, (gpointer));

  for (int i = 0; i < 500; i++) {
    /* the oldest first; five a day, each with somebody else */
    g_autoptr (GDateTime) start = g_date_time_add_minutes (now, -(500 - i) * 288);
    g_autoptr (GDateTime) end = g_date_time_add_seconds (start, 60 + i);
    g_autofree char *start_text = g_date_time_format (start, "%FT%TZ");
    g_autofree char *end_text = g_date_time_format (end, "%FT%TZ");
    int who = i * 7 % 500;
    g_autofree char *answered = i % 4 ? g_strdup_printf ("'%s'", start_text) : g_strdup ("NULL");
    g_autofree char *number = who % 4 ? g_strdup_printf ("+1%d5550100", 201 + who)
                                      : g_strdup_printf ("+1%d5550199", 201 + who);

    g_string_append_printf (sql, "INSERT INTO calls (target,inbound,start,answered,end,protocol,blocked) "
                            "VALUES ('%s',%d,'%s',%s,'%s','tel',0);",
                            number, i % 3 > 0, start_text, answered, end_text);
  }
  g_string_append (sql, "COMMIT;");

  g_mkdir_with_parents (dir, 0700);
  if (sqlite3_open (path, &db) != 0 || sqlite3_exec (db, sql->str, NULL, NULL, &message) != 0)
    g_error ("No history: %s", message ? message : "not opened");
  sqlite3_close (db);
  printf ("500 invented calls\n");
}


int
g_application_run (GApplication *app, int argc, char **argv)
{
  static int (*real) (GApplication *, int, char **);
  const char *mode = g_getenv ("SCROLL_PROBE"), *dir = g_getenv ("SCROLL_PROBE_DIR");

  if (!real)
    real = dlsym (RTLD_NEXT, "g_application_run");

  /* Only ever in the throw-away folder: nobody's own contacts or calls, and no modem */
  if (mode)
    check_alone (dir);
  if (g_strcmp0 (mode, "seed") == 0) {
    /* Calls itself reads contacts through Folks only */
    if (!dlopen ("libebook-1.2.so.21", RTLD_NOW | RTLD_GLOBAL))
      dlopen ("libebook-1.2.so.22", RTLD_NOW | RTLD_GLOBAL);
    seed ();
    seed_calls ();
    fflush (stdout);
    _exit (0);
  }
  leg_work = k_instructions ();
  if (g_strcmp0 (mode, "scroll") == 0)
    g_timeout_add (250, wait_cb, NULL);
  return real (app, argc, argv);
}
