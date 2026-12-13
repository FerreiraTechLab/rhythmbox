# -*- Mode: python; coding: utf-8; tab-width: 8; indent-tabs-mode: t; -*-
#
# Copyright (C) 2009 John Iacona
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

from functools import partial
from html import escape
import os

import gi
from gi.repository import Gdk, Gio, GLib, Gtk, RB

import AlbumTab as abt
import ArtistTab as at
import LinksTab as lit
import LyricsTab as lt
import rb

GTK4 = Gtk.get_major_version() >= 4
if GTK4:
    gi.require_version('WebKit', '6.0')
    from gi.repository import WebKit
else:
    gi.require_version('WebKit2', '4.1')
    from gi.repository import WebKit2 as WebKit

import gettext
gettext.install('rhythmbox', RB.locale_dir())


class ContextView:

    def __init__(self, shell, plugin):
        self.shell = shell
        self.sp = shell.props.shell_player
        self.db = shell.props.db
        self.plugin = plugin
        self.visible = True
        self.current = 'artist'

        # Preserve cached information and rankings for offline use.
        self.info_cache = rb.URLCache(name='info',
                                      path=os.path.join('context-pane', 'info'),
                                      refresh=30, discard=180)
        self.ranking_cache = rb.URLCache(name='ranking',
                                         path=os.path.join('context-pane', 'ranking'),
                                         refresh=7, lifetime=30)
        self.info_cache.clean()
        self.ranking_cache.clean()

        self.init_gui()
        self.init_tabs()
        self.show_empty()
        self.tab[self.current].activate()
        self.player_handlers = [
            self.sp.connect('playing-changed', self.playing_changed_cb),
            self.sp.connect('playing-song-changed', self.playing_changed_cb),
        ]

        action = Gio.SimpleAction.new_stateful('view-context-pane', None, GLib.Variant.new_boolean(True))
        action.connect('activate', self.toggle_visibility)
        shell.props.window.add_action(action)
        item = Gio.MenuItem.new(label=_('Context Pane'), detailed_action='win.view-context-pane')
        shell.props.application.add_plugin_menu_item('view', 'view-context-pane', item)

    def deactivate(self, shell):
        for handler in self.player_handlers:
            self.sp.disconnect(handler)
        for key, handler in self.tab_handlers.items():
            self.tab[key].disconnect(handler)
        self.ds['lyrics'].disconnect_metadata()
        self.webview.disconnect(self.policy_handler)
        self.webview.stop_loading()
        if self.visible:
            shell.remove_widget(self.vbox, RB.ShellUILocation.RIGHT_SIDEBAR)
        self.visible = False

        shell.props.window.remove_action('view-context-pane')
        shell.props.application.remove_plugin_menu_item('view', 'view-context-pane')

        self.shell = self.sp = self.db = self.plugin = None
        self.webview = self.web_context = self.buttons = self.vbox = None
        self.tab.clear()
        self.ds.clear()
        self.view.clear()

    def toggle_visibility(self, action, parameter):
        if self.visible:
            self.shell.remove_widget(self.vbox, RB.ShellUILocation.RIGHT_SIDEBAR)
            self.visible = False
        else:
            self.shell.add_widget(self.vbox, RB.ShellUILocation.RIGHT_SIDEBAR, True, True)
            self.visible = True
            self.playing_changed_idle_cb()
        action.set_state(GLib.Variant.new_boolean(self.visible))

    def change_tab(self, tab, newtab):
        if self.current == newtab:
            tab.button.set_active(True)
            return
        self.tab[self.current].deactivate()
        self.current = newtab
        self.show_empty()
        tab.activate()

    def init_tabs(self):
        self.ds = {
            'artist': at.ArtistDataSource(self.info_cache, self.ranking_cache),
            'album': abt.AlbumDataSource(self.info_cache, self.ranking_cache),
            'lyrics': lt.LyricsDataSource(self.db),
            'links': lit.LinksDataSource(self.db),
        }
        self.view = {
            'artist': at.ArtistView(self.shell, self.plugin, partial(self.render, 'artist'), self.ds['artist']),
            'album': abt.AlbumView(self.shell, self.plugin, partial(self.render, 'album'), self.ds['album']),
            'lyrics': lt.LyricsView(self.shell, self.plugin, partial(self.render, 'lyrics'), self.ds['lyrics']),
            'links': lit.LinksView(self.shell, self.plugin, partial(self.render, 'links')),
        }
        classes = {'artist': at.ArtistTab, 'album': abt.AlbumTab, 'lyrics': lt.LyricsTab, 'links': lit.LinksTab}
        self.tab = {}
        self.tab_handlers = {}
        for key, tab_class in classes.items():
            tab = tab_class(self.shell, self.ds[key], self.view[key])
            self.tab[key] = tab
            self.tab_handlers[key] = tab.connect('switch-tab', self.change_tab)
            tab.button.set_focus_on_click(False)
            if GTK4:
                tab.button.add_css_class('flat')
                self.buttons.append(tab.button)
            else:
                tab.button.set_relief(Gtk.ReliefStyle.NONE)
                self.buttons.pack_start(tab.button, True, True, 0)
                tab.button.show()

    def playing_changed_cb(self, player, value):
        # The player can emit this signal from a streaming thread.
        GLib.idle_add(self.playing_changed_idle_cb)

    def playing_changed_idle_cb(self):
        if self.sp is None or not self.visible:
            return
        if self.sp.get_playing_entry() is None:
            self.show_empty()
        else:
            self.tab[self.current].reload()

    def show_empty(self):
        self.webview.load_html('<p>' + escape(_('Nothing playing')) + '</p>', None)

    def render(self, tab, html, base_uri):
        if self.visible and self.current == tab and self.sp.get_playing_entry() is not None:
            self.webview.load_html(html, base_uri)

    def decide_policy_cb(self, view, decision, decision_type):
        if decision_type not in (WebKit.PolicyDecisionType.NAVIGATION_ACTION,
                                 WebKit.PolicyDecisionType.NEW_WINDOW_ACTION):
            return False
        action = decision.get_navigation_action()
        uri = action.get_request().get_uri()
        scheme = GLib.uri_parse_scheme(uri)
        if action.get_navigation_type() == WebKit.NavigationType.LINK_CLICKED:
            if scheme in ('http', 'https'):
                window = self.shell.props.window
                parent = window if GTK4 else window.get_screen()
                Gtk.show_uri(parent, uri, Gdk.CURRENT_TIME)
        elif scheme in ('about', 'file'):
            return False
        decision.ignore()
        return True

    def init_gui(self):
        self.vbox = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        self.buttons = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=3, homogeneous=True)
        self.buttons.set_margin_start(6)
        self.buttons.set_margin_end(6)
        self.buttons.set_margin_top(6)
        self.buttons.set_margin_bottom(6)

        self.web_context = WebKit.WebContext.new()
        self.web_context.add_path_to_sandbox(self.plugin.plugin_info.get_data_dir(), True)
        self.webview = WebKit.WebView(web_context=self.web_context)
        self.webview.get_settings().set_enable_javascript(False)
        self.policy_handler = self.webview.connect('decide-policy', self.decide_policy_cb)

        if GTK4:
            self.webview.set_vexpand(True)
            self.vbox.append(self.buttons)
            self.vbox.append(self.webview)
        else:
            self.vbox.pack_start(self.buttons, False, False, 0)
            self.vbox.pack_start(self.webview, True, True, 0)
            self.vbox.show_all()
        self.vbox.set_size_request(200, -1)
        self.shell.add_widget(self.vbox, RB.ShellUILocation.RIGHT_SIDEBAR, True, True)
