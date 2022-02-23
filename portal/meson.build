# Copyright © 2022 Collabora Ltd.
# SPDX-License-Identifier: MIT

portal1 = gnome.gdbus_codegen(
  'portal1',
  sources : 'com.valvesoftware.Steam.Portal1.xml',
  interface_prefix : 'com.valvesoftware.Steam.',
  namespace : 'Steam',
)

portal_codegen = static_library(
  'portal-codegen',
  sources : portal1,
  dependencies : [
    gio_unix,
  ],
  c_args : silence_gdbus_codegen_warnings,
  include_directories : project_include_dirs,
  install: false,
)
portal_codegen_dep = declare_dependency(
  link_with : portal_codegen,
  sources : portal1[1],
)

executable(
  'steam-portal',
  'steam-portal.c',
  c_args : srt_c_args,
  dependencies : [
    gio_unix,
    libglnx_dep,
    libsteamrt_static_dep,
    portal_codegen_dep,
  ],
  install : true,
  build_rpath : bin_rpath,
  install_rpath : bin_rpath,
)
