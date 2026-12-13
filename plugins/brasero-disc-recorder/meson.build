brasero_disc_recorder_plugin_dir = plugindir + '/cd-recorder'
brasero_disc_recorder_plugin_data_dir = plugindatadir + '/cd-recorder'

brasero_disc_recorder_sources = [
  'rb-disc-recorder-plugin.c'
]

brasero_disc_recorder_deps = [rhythmbox_core_dep]
if get_option('gtk4')
  brasero_gtk3 = dependency('gtk+-3.0')
  executable('rb-brasero-writer-check', 'rb-brasero-writer-check.c',
    dependencies: [brasero_media, brasero_gtk3, glib, gobject],
    install: true,
    install_dir: brasero_disc_recorder_plugin_dir)
else
  brasero_disc_recorder_deps += brasero_media
endif

shared_module('cd-recorder',
  brasero_disc_recorder_sources,
  dependencies: brasero_disc_recorder_deps,
  install: true,
  install_dir: brasero_disc_recorder_plugin_dir)

brasero_disc_recorder_plugin_descriptor = custom_target('brasero-disc-recorder-plugin-descriptor',
  input: 'cd-recorder.plugin.desktop.in',
  output: 'cd-recorder.plugin',
  command: msgfmt_plugin_cmd,
  install: true,
  install_dir: brasero_disc_recorder_plugin_dir)
