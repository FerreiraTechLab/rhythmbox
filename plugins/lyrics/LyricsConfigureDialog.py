# -*- Mode: python; coding: utf-8; tab-width: 8; indent-tabs-mode: t; -*-
#
# Copyright (C) 2007 James Livingston
# Copyright (C) 2007 Sirio Bolaños Puchet
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation; either version 2, or (at your option)
# any later version.
#
# The Rhythmbox authors hereby grant permission for non-GPL compatible
# GStreamer plugins to be used and distributed together with GStreamer
# and Rhythmbox. This permission is above and beyond the permissions granted
# by the GPL license by which Rhythmbox is covered. If you modify this code
# you may extend this exception to your version of the code, but you are not
# obligated to do so. If you do not wish to do so, delete this exception
# statement from your version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, write to the Free Software
# Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301  USA.

from LyricsSites import lyrics_sites

from os import system, path

import rb
from gi.repository import RB, Gtk, Gio, GLib, GObject

import gettext
gettext.install('rhythmbox', RB.locale_dir())

class LyricsConfigureDialog (GObject.Object, rb.PluginConfigurable):
	__gtype_name__ = 'LyricsConfigureDialog'
	object = GObject.property(type=GObject.Object)

	def __init__(self):
		GObject.Object.__init__(self)
		self.settings = Gio.Settings.new("org.gnome.rhythmbox.plugins.lyrics")

	def do_create_configure_widget(self):
		builder = rb.load_plugin_preferences(self, "lyrics-prefs.ui")

		self.config = builder.get_object("config")

		self.choose_button = builder.get_object("choose_button")
		self.path_display = builder.get_object("path_display")

		self.choose_button.connect("clicked", self.choose_callback)

		engines, self.folder = self.get_prefs()
		if self.folder is None:
			self.folder = '~/.lyrics'
		self.path_display.set_text(self.folder)

		# build site list
		site_box = builder.get_object("sites")
		self.site_checks = {}
		for s in lyrics_sites:
			site_id = s['id']
			checkbutton = Gtk.CheckButton(label = s['name'])
			checkbutton.set_active(s['id'] in engines)
			checkbutton.connect("toggled", self.set_sites)
			self.site_checks[site_id] = checkbutton
			if Gtk.get_major_version() >= 4:
				site_box.append(checkbutton)
			else:
				site_box.pack_start(checkbutton, True, True, 0)

		if Gtk.get_major_version() < 4:
			site_box.show_all()

		return self.config

	def set_sites(self, widget):
		sites = []
		for s in lyrics_sites:
			check = self.site_checks[s['id']]
			if check is None:
				continue

			if check.get_active():
				sites.append(s['id'])

		print("setting lyrics sites: " + str(sites))
		self.settings['sites'] = sites


	def choose_callback(self, widget):
		def response_handler(chooser, response):
			if response == Gtk.ResponseType.ACCEPT:
				file = chooser.get_file()
				folder = file.get_path() if file is not None else None
				if folder is not None:
					self.path_display.set_text(folder)
					self.settings['folder'] = folder
			chooser.destroy()
			self.chooser = None

		if Gtk.get_major_version() >= 4:
			parent = self.config.get_root()
		else:
			parent = self.config.get_toplevel()
		self.chooser = Gtk.FileChooserNative.new(_("Choose lyrics folder..."),
					parent, Gtk.FileChooserAction.SELECT_FOLDER, _("_Select"), _("_Cancel"))
		self.chooser.connect("response", response_handler)
		self.chooser.set_modal(True)
		self.chooser.show()

	def get_prefs (self):
		try:
			sites = self.settings['sites']
		except GLib.GError as e:
			print(e)
			sites = []
		folder = self.settings['folder']

		print("lyric sites: " + str (sites))
		print("lyric folder: " + folder)
		return (sites, folder)
