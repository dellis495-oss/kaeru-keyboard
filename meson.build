# SPDX-FileCopyrightText: 2026 ReapinOnline <reaper@reapingonline.org>
# SPDX-License-Identifier: GPL-3.0-only
project('kaeru-keyboard', 'c', version: '0.1.0', license: 'GPL-3.0-only',
  default_options: ['c_std=gnu11', 'warning_level=2', 'buildtype=debugoptimized'])
add_project_arguments('-Wno-unused-parameter', '-Wno-missing-field-initializers', '-D_GNU_SOURCE', language: 'c')

gnome = import('gnome')
wayland = import('wayland')
glib = dependency('glib-2.0', version: '>= 2.80')
xkbcommon = dependency('xkbcommon')
feedback_dep = dependency('libfeedback-0.0', required: false)
deps = [
  glib, xkbcommon, dependency('gio-unix-2.0'), dependency('gtk+-3.0', version: '>= 3.24'), dependency('gdk-wayland-3.0'),
  dependency('gtk-layer-shell-0'), dependency('wayland-client'),
  meson.get_compiler('c').find_library('m'),
]
if feedback_dep.found()
  deps += feedback_dep
endif

prefix = get_option('prefix')
bindir = prefix / get_option('bindir')
pkgdatadir = prefix / get_option('datadir') / 'kaeru-keyboard'
conf = configuration_data({'bindir': bindir, 'pkgdatadir': pkgdatadir})
conf.set_quoted('KK_VERSION', meson.project_version())
conf.set_quoted('KK_WORDS_PATH', pkgdatadir / 'words.tsv')
if feedback_dep.found()
  conf.set('HAVE_LIBFEEDBACK', 1)
endif
configure_file(output: 'kk-config.h', configuration: conf)

protocols = wayland.scan_xml(files(
  'protocols/input-method-unstable-v1.xml', 'protocols/input-method-unstable-v2.xml',
  'protocols/virtual-keyboard-unstable-v1.xml', 'protocols/plasma-window-management.xml',
  'protocols/wlr-foreign-toplevel-management-unstable-v1.xml', 'protocols/ext-data-control-v1.xml',
))
core = files('src/kk-clips.c', 'src/kk-snips.c', 'src/kk-term.c', 'src/kk-tools.c', 'src/kk-words.c')
resources = gnome.compile_resources('kk-resources', 'src/kaeru-keyboard.gresource.xml', source_dir: 'src')
kk_exe = executable('kaeru-keyboard', core, 'src/main.c', 'src/kk-panels.c', 'src/kk-view.c', 'src/kk-wl.c', protocols, resources,
  dependencies: deps, install: true)
configure_file(input: 'src/kaeru-keyboard-session.in', output: 'kaeru-keyboard-session', configuration: conf,
  install: true, install_dir: bindir, install_mode: 'rwxr-xr-x')

install_data('data/words.tsv', 'data/kaeru-keyboard.svg', install_dir: pkgdatadir)
foreach f : ['org.froggerpro.kaerukeyboard.desktop', 'org.froggerpro.kaerukeyboard.service']
  configure_file(input: 'data' / f + '.in', output: f, configuration: conf, install: true, install_dir: pkgdatadir)
endforeach
kwin_desktop = configure_file(input: 'data/org.froggerpro.kaerukeyboard-kwin.desktop.in',
  output: 'org.froggerpro.kaerukeyboard-kwin.desktop', configuration: conf,
  install: true, install_dir: get_option('datadir') / 'applications')
install_data(kwin_desktop, install_dir: pkgdatadir)

test('core', executable('test-core', core, 'tests/test-core.c', include_directories: 'src', dependencies: [glib, xkbcommon]),
  env: {'G_TEST_SRCDIR': meson.current_source_dir() / 'tests'}, protocol: 'tap')
test('session', find_program('tests/test-session.sh'), args: [meson.current_build_dir() / 'kaeru-keyboard-session'])
finger_exe = executable('finger', 'tests/finger.c', wayland.scan_xml(files('protocols/wlr-virtual-pointer-unstable-v1.xml')),
  dependencies: dependency('wayland-client'))
test('phosh', find_program('tests/screen.sh'), args: ['python3', 'tests/e2e.py'], workdir: meson.current_source_dir(),
  depends: [kk_exe, finger_exe], timeout: 90)
