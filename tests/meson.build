if not get_option('tests')
  subdir_done()
endif

test_env = [
  'G_DEBUG=gc-friendly,fatal-warnings',
  'GSETTINGS_BACKEND=memory',
  'LANGUAGE=C',
  'LC_ALL=C',
  'PYTHONDONTWRITEBYTECODE=yes',
  'MALLOC_CHECK_=2',
  'GTK_A11Y=none',
  'GSETTINGS_SCHEMA_DIR=@0@/data'.format(meson.project_build_root()),
  'CALLS_PLUGIN_DIR=@0@/plugins'.format(meson.project_build_root()),
  'FOLKS_BACKENDS_ALLOWED=key-file',
  'FOLKS_PRIMARY_STORE=key-file',
  'CALLS_RECORD_DIR=@0@/tests/record-db'.format(meson.project_build_root()),
  'CALLS_SIP_ACCOUNT_FILE=@0@/tests/sip-account.cfg'.format(
    meson.project_build_root(),
  ),
]

test_cflags = [
  '-DFOR_TESTING',
  '-Wno-error=deprecated-declarations',
  '-DTEST_DATABASE="@0@"'.format(
    meson.current_source_dir() / 'data' / 'serviceproviders.xml',
  ),
]

test_link_args = ['-fPIC']

dbus_service_conf = configuration_data()
dbus_service_conf.set('CALLS_BUILD_DIR', '@0@'.format(builddir))
dbus_service_conf.set('CALLS_BUILD_DIR_STR', '"@0@"'.format(builddir))
dbus_service_conf.set('CALLS_DBUS_NAME', '"org.gnome.Calls"')
dbus_service_conf.set('CALLS_DBUS_OBJECT_PATH', '"/org/gnome/Calls"')

dbus_config_h = configure_file(
  output: 'calls-dbus-config.h',
  configuration: dbus_service_conf,
)

test_includes = include_directories('.')

subdir('mock')
subdir('services')

tests = [
  ['contacts', ['test-contacts.c']],
  [
    'dbus',
    ['test-dbus.c', generated_dbus_sources],
    {'extra_test_deps': [dbus_server]},
  ],
  ['emergency-call-types', ['test-emergency-call-types.c']],
  ['in-app-notification', ['test-in-app-notification.c']],
  [
    'manager',
    ['test-manager.c'],
    {'extra_test_deps': [calls_plugins, plugins_test_depends]},
  ],
  [
    'plugins',
    ['test-plugins.c', calls_sources],
    {'extra_test_deps': [calls_plugins, plugins_test_depends]},
  ],
  [
    'ringer',
    ['mock-call.c', 'test-ringer.c'],
    {'extra_link_with': libfeedback},
  ],
  ['service-providers', ['test-service-providers.c']],
  ['settings', ['test-settings.c']],
  ['ui-call', ['test-ui-call.c', 'mock-call.c']],
  ['util', ['test-util.c']],
]

foreach t : tests
  test_name = t[0]
  test_sources = t[1]
  link_with = [calls_vala, libcalls]

  if t.length() == 3 and t[2].has_key('extra_link_with')
    link_with += t[2]['extra_link_with']
  endif

  exe = executable(
    test_name,
    test_sources,
    c_args: test_cflags,
    link_args: test_link_args,
    pie: true,
    link_with: link_with,
    dependencies: calls_deps,
    include_directories: [calls_includes, test_includes],
  )

  test_deps = [exe]
  if t.length() == 3 and t[2].has_key('extra_test_deps')
    test_deps += t[2]['extra_test_deps']
  endif

  test(t[0], exe, env: test_env, depends: test_deps)
endforeach

test(
  'history',
  executable(
    'history',
    ['test-history.c', calls_resources],
    c_args: test_cflags,
    link_args: test_link_args,
    pie: true,
    link_with: [calls_vala, libcalls],
    dependencies: calls_deps,
    include_directories: [calls_includes, test_includes],
  ),
  env: test_env,
  timeout: 90,
  depends: [calls_plugins, plugins_test_depends],
)

test(
  'blocklist',
  executable(
    'blocklist',
    ['mock-call.c', 'test-blocklist.c'],
    c_args: test_cflags,
    link_args: test_link_args,
    pie: true,
    link_with: [calls_vala, libcalls, libfeedback],
    dependencies: calls_deps,
    include_directories: [calls_includes, test_includes],
  ),
  env: test_env + ['CALLS_RECORD_DIR=@0@/tests/record-db-blocklist'.format(meson.project_build_root())],
  depends: [calls_plugins, plugins_test_depends],
  timeout: 90,
)

# Contacts without an address book. Only functions of a shared library: with -flto the compiler has
# bound the calls inside of Calls before the linker gets to wrap them
mock_individual_link_args = [
  '-Wl,--wrap=folks_individual_aggregator_get_individuals',
  '-Wl,--wrap=folks_individual_get_display_name',
  '-Wl,--wrap=folks_individual_get_id',
  '-Wl,--wrap=folks_avatar_details_get_avatar',
  '-Wl,--wrap=folks_favourite_details_get_is_favourite',
]

wrapped = {
  'number-direction': [],
  'contacts-page': ['-Wl,--wrap=gtk_window_is_active'],
}

foreach t, link_args : wrapped
  test(
    t,
    executable(
      t,
      ['test-' + t + '.c', 'mock-individual.c', calls_resources],
      c_args: test_cflags,
      link_args: test_link_args + mock_individual_link_args + link_args,
      pie: true,
      link_with: [calls_vala, libcalls],
      dependencies: calls_deps,
      include_directories: [calls_includes, test_includes],
    ),
    env: test_env,
    depends: [calls_plugins, plugins_test_depends],
    timeout: 120,
  )
endforeach

# What a row costs that scrolls by, and whose picture it shows
scroll_exe = executable(
  'scroll',
  ['test-scroll.c', 'mock-individual.c', 'mock-call.c', calls_resources],
  c_args: test_cflags,
  link_args: test_link_args + mock_individual_link_args,
  pie: true,
  # Its functions stand in for those of the libraries, to count them
  export_dynamic: true,
  link_with: [calls_vala, libcalls],
  dependencies: [calls_deps, meson.get_compiler('c').find_library('dl', required: false)],
  include_directories: [calls_includes, test_includes],
)

# One process per part, so they run side by side. How sharp a picture is depends on the screen
foreach part, scale : {
  'cost': '1',
  'whose_picture': '1',
  'menu': '1',
  'avatar': '1',
  'avatar-2x': '2',
  'call_screen': '1',
  'numbers': '1',
  'names_follow': '1',
}
  test(
    'scroll-' + part,
    scroll_exe,
    args: ['-p', '/Calls/Scroll/' + part.split('-')[0]],
    env: test_env + ['GDK_SCALE=' + scale],
    depends: [calls_plugins, plugins_test_depends],
    timeout: 120,
  )
endforeach

# In German, a process for every part of the app
large_text_exe = executable(
  'large-text',
  ['test-large-text.c', 'mock-individual.c', calls_resources],
  c_args: test_cflags,
  link_args: test_link_args + mock_individual_link_args,
  pie: true,
  link_with: [calls_vala, libcalls],
  dependencies: calls_deps,
  include_directories: [calls_includes, test_includes],
)

foreach page : [
  'history',
  'details',
  'contacts',
  'no-contacts',
  'menu',
  'dial-pad',
  'preferences',
  'ussd',
  'toasts',
  'no-accounts',
  'accounts',
  'address',
  'call-window',
]
  test(
    'large-text-' + page,
    large_text_exe,
    args: ['-p', '/Calls/LargeText/' + page],
    env: test_env + [
      'LOCALEDIR=@0@/po'.format(meson.project_build_root()),
      'CALL_UI_LOCALEDIR=@0@/subprojects/libcall-ui/po'.format(meson.project_build_root()),
    ],
    depends: [calls_plugins, plugins_test_depends],
    timeout: 120,
  )
endforeach

# Without the environment of the others: it is in German, and looks at what a screen reader says
test(
  'words',
  executable(
    'words',
    'test-words.c',
    c_args: ['-DGETTEXT_PACKAGE="@0@"'.format(calls_name)],
    dependencies: dependency('libadwaita-1'),
  ),
  env: ['LOCALEDIR=@0@/po'.format(meson.project_build_root())],
)

# One process per state of the call: they wait for frames and timeouts, so they run side by side
call_window_exe = executable(
  'call-window',
  ['test-call-window.c', calls_resources],
  c_args: test_cflags,
  link_args: test_link_args,
  pie: true,
  link_with: [calls_vala, libcalls],
  dependencies: calls_deps,
  include_directories: [calls_includes, test_includes],
)

foreach c : [
  'hang_up_visible/calling',
  'hang_up_visible/active',
  'hang_up_visible/keypad',
  'hang_up_visible/incoming',
  'hang_up_visible/second-incoming',
  'hang_up_visible/second-active',
  'hang_up_visible/failed',
  'hang_up_error',
  'close',
  'swap',
  'back_to_call',
]
  test(
    'call-window-' + c.split('/')[-1],
    call_window_exe,
    args: ['-p', '/Calls/CallWindow/' + c],
    env: test_env,
    depends: [calls_plugins, plugins_test_depends],
  )
endforeach


dbus_run_session = find_program('dbus-run-session')

if dbus_run_session.found()
  # with a lock screen of its own
  test(
    'call-window-locked',
    dbus_run_session,
    args: [call_window_exe.full_path(), '-p', '/Calls/CallWindow/locked'],
    env: test_env,
    depends: [call_window_exe, calls_plugins, plugins_test_depends],
  )

  test_sources = ['test-application.c']
  t = executable(
    'application',
    test_sources,
    calls_resources,
    c_args: test_cflags,
    link_args: test_link_args,
    pie: true,
    link_with: [calls_vala, libcalls],
    dependencies: calls_deps,
    include_directories: [calls_includes],
  )
  test(
    'application',
    dbus_run_session,
    args: t.full_path(),
    env: test_env,
    timeout: 300,
    depends: t,
  )
endif
