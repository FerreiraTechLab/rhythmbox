/* -*- Mode: C; tab-width: 8; indent-tabs-mode: t; c-basic-offset: 8 -*-
 *
 *  Copyright (C) 2002 Jorn Baayen <jorn@nl.linux.org>
 *  Copyright (C) 2003 Colin Walters <walters@debian.org>
 *
 *  This program is free software; you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation; either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  The Rhythmbox authors hereby grant permission for non-GPL compatible
 *  GStreamer plugins to be used and distributed together with GStreamer
 *  and Rhythmbox. This permission is above and beyond the permissions granted
 *  by the GPL license by which Rhythmbox is covered. If you modify this code
 *  you may extend this exception to your version of the code, but you are not
 *  obligated to do so. If you do not wish to do so, delete this exception
 *  statement from your version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301  USA.
 *
 */

/**
 * SECTION:rbshellpreferences
 * @short_description: preferences dialog
 *
 * The preferences dialog is built around a #GtkNotebook widget, with two built-in
 * pages and additional pages for various sources.
 *
 * The 'general' preferences page controls the set of browser views that are visible
 * (artist and album; genre and artist; or genre, artist, and album), the columns
 * that are visible, and the appearance of buttons in the main toolbar.  The browser
 * and column settings apply to all sources.
 *
 * The 'playback' preferences page controls whether the crossfading player backend is used,
 * and if enabled, the crossfade duration and network buffer size.
 *
 * Currently, the library and podcast sources add pages to the notebook, for configuring the
 * location and layout of the library and the podcast download location and update frequency.
 */

#include <config.h>

#include <string.h>

#include <glib/gi18n.h>
#include <gtk/gtk.h>
#if GTK_MAJOR_VERSION >= 4
#include <libpeas/peas.h>
#include "rb-plugin-configurable.h"
#endif

#include "rb-file-helpers.h"
#include "rb-shell-preferences.h"
#include "rb-source.h"
#include "rb-builder-helpers.h"
#include "rb-dialog.h"
#include "rb-debug.h"
#include "rb-shell.h"
#include "rb-util.h"

static void rb_shell_preferences_class_init (RBShellPreferencesClass *klass);
static void rb_shell_preferences_init (RBShellPreferences *shell_preferences);
static void impl_finalize (GObject *object);
static void impl_dispose (GObject *object);
#if GTK_MAJOR_VERSION < 4
static gboolean rb_shell_preferences_window_delete_cb (GtkWidget *window,
				                       GdkEventAny *event,
				                       RBShellPreferences *shell_preferences);
#endif
static void rb_shell_preferences_response_cb (GtkDialog *dialog,
				              int response_id,
				              RBShellPreferences *shell_preferences);

void rb_shell_preferences_column_check_changed_cb (GtkCheckButton *butt,
						   RBShellPreferences *shell_preferences);
void rb_shell_preferences_browser_views_activated_cb (GtkWidget *widget,
						      RBShellPreferences *shell_preferences);

static void column_check_toggled_cb (GtkWidget *widget, RBShellPreferences *preferences);

static void player_settings_changed_cb (GSettings *settings, const char *key, RBShellPreferences *preferences);
static void source_settings_changed_cb (GSettings *settings, const char *key, RBShellPreferences *preferences);
static void transition_time_changed_cb (GtkRange *range, RBShellPreferences *preferences);

enum
{
	PROP_0,
};

#define COLUMN_CHECK_PROP_NAME	"rb-column-prop-name"

struct {
	const char *widget;
	RhythmDBPropType prop;
} column_checks[] = {
	{ "track_check",	RHYTHMDB_PROP_TRACK_NUMBER },
	{ "artist_check",	RHYTHMDB_PROP_ARTIST },
	{ "composer_check",	RHYTHMDB_PROP_COMPOSER },
	{ "album_check",	RHYTHMDB_PROP_ALBUM },
	{ "year_check",		RHYTHMDB_PROP_DATE },
	{ "last_played_check",	RHYTHMDB_PROP_LAST_PLAYED },
	{ "genre_check",	RHYTHMDB_PROP_GENRE },
	{ "first_seen_check",	RHYTHMDB_PROP_FIRST_SEEN },
	{ "play_count_check",	RHYTHMDB_PROP_PLAY_COUNT },
	{ "comment_check",	RHYTHMDB_PROP_COMMENT },
	{ "bpm_check",		RHYTHMDB_PROP_BPM },
	{ "rating_check",	RHYTHMDB_PROP_RATING },
	{ "duration_check",	RHYTHMDB_PROP_DURATION },
	{ "location_check",	RHYTHMDB_PROP_LOCATION },
	{ "quality_check",	RHYTHMDB_PROP_BITRATE }
};


struct RBShellPreferencesPrivate
{
	GtkWidget *notebook;

	GHashTable *column_checks;
	GtkWidget *general_prefs_plugin_box;

	GtkWidget *xfade_backend_check;
	GtkWidget *transition_duration;
	GtkWidget *playback_prefs_plugin_box;

	GSList *browser_views_group;

	gboolean applying_settings;

	GSettings *main_settings;
	GSettings *source_settings;
	GSettings *player_settings;
};


G_DEFINE_TYPE (RBShellPreferences, rb_shell_preferences, GTK_TYPE_DIALOG)

static void
rb_shell_preferences_class_init (RBShellPreferencesClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = impl_finalize;
	object_class->dispose = impl_dispose;

	g_type_class_add_private (klass, sizeof (RBShellPreferencesPrivate));
}

#if GTK_MAJOR_VERSION >= 4
static void
help_opened_cb (GObject *window, GAsyncResult *result, gpointer data)
{
	g_autoptr(GError) error = NULL;
	if (!gtk_show_uri_full_finish (GTK_WINDOW (window), result, &error))
		rb_error_dialog (GTK_WINDOW (window), _("Couldn't display help"), "%s", error->message);
}
#endif

static void
help_cb (GtkWidget *widget,
	 RBShellPreferences *shell_preferences)
{
#if GTK_MAJOR_VERSION >= 4
	gtk_show_uri_full (GTK_WINDOW (shell_preferences), "help:rhythmbox/prefs", GDK_CURRENT_TIME,
			   NULL, help_opened_cb, NULL);
#else
	GError *error = NULL;

	gtk_show_uri (gtk_widget_get_screen (widget),
		      "help:rhythmbox/prefs",
		      gtk_get_current_event_time (),
		      &error);

	if (error != NULL) {
		rb_error_dialog (NULL,
				 _("Couldn't display help"),
				 "%s", error->message);

		g_error_free (error);
	}
#endif
}

static void
rb_shell_preferences_init (RBShellPreferences *shell_preferences)
{
	GtkWidget *tmp;
	GtkWidget *content_area;
	GtkBuilder *builder;
	int i;

	shell_preferences->priv = G_TYPE_INSTANCE_GET_PRIVATE (shell_preferences,
							       RB_TYPE_SHELL_PREFERENCES,
							       RBShellPreferencesPrivate);

#if GTK_MAJOR_VERSION >= 4
	gtk_window_set_hide_on_close (GTK_WINDOW (shell_preferences), TRUE);
#else
	g_signal_connect_object (shell_preferences,
				 "delete_event",
				 G_CALLBACK (rb_shell_preferences_window_delete_cb),
				 shell_preferences, 0);
#endif
	g_signal_connect_object (shell_preferences,
				 "response",
				 G_CALLBACK (rb_shell_preferences_response_cb),
				 shell_preferences, 0);

	gtk_dialog_add_button (GTK_DIALOG (shell_preferences),
			       _("_Close"),
			       GTK_RESPONSE_CLOSE);
	tmp = gtk_dialog_add_button (GTK_DIALOG (shell_preferences),
			              _("_Help"),
			              GTK_RESPONSE_HELP);
	g_signal_connect_object (tmp, "clicked",
				 G_CALLBACK (help_cb), shell_preferences, 0);
	gtk_dialog_set_default_response (GTK_DIALOG (shell_preferences),
					 GTK_RESPONSE_CLOSE);

	gtk_window_set_title (GTK_WINDOW (shell_preferences), _("Rhythmbox Preferences"));
	gtk_window_set_resizable (GTK_WINDOW (shell_preferences), FALSE);

	shell_preferences->priv->notebook = GTK_WIDGET (gtk_notebook_new ());
	content_area = gtk_dialog_get_content_area (GTK_DIALOG (shell_preferences));
#if GTK_MAJOR_VERSION >= 4
	g_object_set (shell_preferences->priv->notebook,
		      "margin-start", 10, "margin-end", 10, "margin-top", 10, "margin-bottom", 10,
		      "vexpand", TRUE, NULL);
	gtk_box_append (GTK_BOX (content_area), shell_preferences->priv->notebook);
#else
	gtk_container_set_border_width (GTK_CONTAINER (shell_preferences->priv->notebook), 5);
	gtk_container_add (GTK_CONTAINER (content_area),
			   shell_preferences->priv->notebook);

	gtk_container_set_border_width (GTK_CONTAINER (shell_preferences), 5);
#endif
	gtk_box_set_spacing (GTK_BOX (content_area), 2);

	shell_preferences->priv->source_settings = g_settings_new ("org.gnome.rhythmbox.sources");

#if GTK_MAJOR_VERSION >= 4
	builder = rb_builder_load ("general-prefs-gtk4.ui", shell_preferences);
#else
	builder = rb_builder_load ("general-prefs.ui", shell_preferences);
#endif

	rb_builder_boldify_label (builder, "visible_columns_label");

	/* Columns */
	shell_preferences->priv->column_checks = g_hash_table_new (g_str_hash, g_str_equal);
	for (i = 0; i < G_N_ELEMENTS (column_checks); i++) {
		GtkWidget *widget;
		const char *name;

		widget = GTK_WIDGET (gtk_builder_get_object (builder, column_checks[i].widget));
		/* XXX kind of nasty, we know rhythmdb_nice_elt_name_from_propid doesn't actually use the db */
		name = (const char *)rhythmdb_nice_elt_name_from_propid (NULL, column_checks[i].prop);
		g_assert (name != NULL);

		g_signal_connect_object (widget, "toggled", G_CALLBACK (column_check_toggled_cb), shell_preferences, 0);
		g_object_set_data (G_OBJECT (widget), COLUMN_CHECK_PROP_NAME, (gpointer)name);

		g_hash_table_insert (shell_preferences->priv->column_checks, (gpointer)name, widget);
	}

	/* browser options */
	rb_builder_boldify_label (builder, "browser_views_label");

#if GTK_MAJOR_VERSION >= 4
	const char *const view_ids[] = { "library_browser_views_radio", "radio2", "radio3" };
	for (i = 0; i < G_N_ELEMENTS (view_ids); i++) {
		tmp = GTK_WIDGET (gtk_builder_get_object (builder, view_ids[i]));
		shell_preferences->priv->browser_views_group = g_slist_append (shell_preferences->priv->browser_views_group, tmp);
		g_signal_connect_object (tmp, "toggled",
					 G_CALLBACK (rb_shell_preferences_browser_views_activated_cb),
					 shell_preferences, 0);
	}
#else
	tmp = GTK_WIDGET (gtk_builder_get_object (builder, "library_browser_views_radio"));
	shell_preferences->priv->browser_views_group =
		g_slist_reverse (g_slist_copy (gtk_radio_button_get_group
					       (GTK_RADIO_BUTTON (tmp))));
#endif

	gtk_notebook_append_page (GTK_NOTEBOOK (shell_preferences->priv->notebook),
				  GTK_WIDGET (gtk_builder_get_object (builder, "general_vbox")),
				  gtk_label_new (_("General")));

	g_signal_connect_object (shell_preferences->priv->source_settings,
				 "changed",
				 G_CALLBACK (source_settings_changed_cb),
				 shell_preferences, 0);
	source_settings_changed_cb (shell_preferences->priv->source_settings,
				    "visible-columns",
				    shell_preferences);
	source_settings_changed_cb (shell_preferences->priv->source_settings,
				    "browser-views",
				    shell_preferences);

	shell_preferences->priv->main_settings = g_settings_new ("org.gnome.rhythmbox");

	/* box for stuff added by plugins */
	shell_preferences->priv->general_prefs_plugin_box =
		GTK_WIDGET (gtk_builder_get_object (builder, "plugin_box"));

	g_object_unref (builder);
#if GTK_MAJOR_VERSION >= 4
	builder = rb_builder_load ("playback-prefs-gtk4.ui", shell_preferences);
#else
	builder = rb_builder_load ("playback-prefs.ui", shell_preferences);
#endif

	/* playback preferences */
	rb_builder_boldify_label (builder, "backend_label");
	rb_builder_boldify_label (builder, "duration_label");

	shell_preferences->priv->xfade_backend_check =
		GTK_WIDGET (gtk_builder_get_object (builder, "use_xfade_backend"));
	shell_preferences->priv->transition_duration =
		GTK_WIDGET (gtk_builder_get_object (builder, "duration"));
	shell_preferences->priv->playback_prefs_plugin_box =
		GTK_WIDGET (gtk_builder_get_object (builder, "plugin_box"));


	shell_preferences->priv->player_settings = g_settings_new ("org.gnome.rhythmbox.player");
	g_signal_connect_object (shell_preferences->priv->player_settings,
				 "changed",
				 G_CALLBACK (player_settings_changed_cb),
				 shell_preferences, 0);
	player_settings_changed_cb (shell_preferences->priv->player_settings,
				    "transition-time",
				    shell_preferences);


	g_settings_bind (shell_preferences->priv->player_settings,
			 "use-xfade-backend",
			 shell_preferences->priv->xfade_backend_check,
			 "active",
			 G_SETTINGS_BIND_DEFAULT);

	/* unfortunately the GtkRange value can't be bound to a GSettings key.. */
	g_settings_bind (shell_preferences->priv->player_settings,
			 "use-xfade-backend",
			 shell_preferences->priv->transition_duration,
			 "sensitive",
			 G_SETTINGS_BIND_GET | G_SETTINGS_BIND_SET | G_SETTINGS_BIND_NO_SENSITIVITY);

	g_signal_connect_object (gtk_builder_get_object (builder, "duration"),
				 "value-changed",
				 G_CALLBACK (transition_time_changed_cb),
				 shell_preferences, 0);

	gtk_notebook_append_page (GTK_NOTEBOOK (shell_preferences->priv->notebook),
				  GTK_WIDGET (gtk_builder_get_object (builder, "playback_prefs_box")),
				  gtk_label_new (_("Playback")));
	g_object_unref (builder);
}

static void
impl_dispose (GObject *object)
{
	RBShellPreferences *shell_preferences = RB_SHELL_PREFERENCES (object);

	if (shell_preferences->priv->main_settings != NULL) {
		g_object_unref (shell_preferences->priv->main_settings);
		shell_preferences->priv->main_settings = NULL;
	}

	if (shell_preferences->priv->source_settings != NULL) {
		g_object_unref (shell_preferences->priv->source_settings);
		shell_preferences->priv->source_settings = NULL;
	}

	if (shell_preferences->priv->player_settings != NULL) {
		rb_settings_delayed_sync (shell_preferences->priv->player_settings, NULL, NULL, NULL);
		g_object_unref (shell_preferences->priv->player_settings);
		shell_preferences->priv->player_settings = NULL;
	}

	G_OBJECT_CLASS (rb_shell_preferences_parent_class)->dispose (object);
}

static void
impl_finalize (GObject *object)
{
	RBShellPreferences *prefs = RB_SHELL_PREFERENCES (object);

	g_slist_free (prefs->priv->browser_views_group);
	g_hash_table_unref (prefs->priv->column_checks);
	G_OBJECT_CLASS (rb_shell_preferences_parent_class)->finalize (object);
}

/**
 * rb_shell_preferences_append_page:
 * @prefs: the #RBShellPreferences instance
 * @name: name of the page to append
 * @widget: the #GtkWidget to use as the contents of the page
 *
 * Appends a new page to the preferences dialog notebook.
 */
void
rb_shell_preferences_append_page (RBShellPreferences *prefs,
				  const char *name,
				  GtkWidget *widget)
{
	GtkWidget *label;

	label = gtk_label_new (name);
	gtk_notebook_append_page (GTK_NOTEBOOK (prefs->priv->notebook),
				  widget,
				  label);
}

static void
rb_shell_preferences_append_view_page (RBShellPreferences *prefs,
				       const char *name,
				       RBDisplayPage *page)
{
	GtkWidget *widget;

	g_return_if_fail (RB_IS_SHELL_PREFERENCES (prefs));
	g_return_if_fail (RB_IS_DISPLAY_PAGE (page));

	widget = rb_display_page_get_config_widget (page, prefs);
	if (!widget)
		return;

	rb_shell_preferences_append_page (prefs, name, widget);
}

#if GTK_MAJOR_VERSION >= 4
static void
sync_plugin_button (PeasEngine *engine, GParamSpec *pspec, GtkCheckButton *button)
{
	PeasPluginInfo *info = g_object_get_data (G_OBJECT (button), "rb-plugin-info");

	gtk_check_button_set_active (button, peas_plugin_info_is_loaded (info));
	gtk_widget_set_sensitive (GTK_WIDGET (button), peas_plugin_info_is_available (info, NULL));
}

static void
plugin_toggled_cb (GtkCheckButton *button, PeasEngine *engine)
{
	PeasPluginInfo *info = g_object_get_data (G_OBJECT (button), "rb-plugin-info");
	gboolean active = gtk_check_button_get_active (button);

	if (active == peas_plugin_info_is_loaded (info))
		return;

	if (active)
		peas_engine_load_plugin (engine, info);
	else
		peas_engine_unload_plugin (engine, info);

	sync_plugin_button (engine, NULL, button);
}

static void
plugin_unloaded_cb (PeasEngine *engine, PeasPluginInfo *info, GtkWindow *dialog)
{
	if (g_object_get_data (G_OBJECT (dialog), "rb-plugin-info") == info)
		gtk_window_destroy (dialog);
}

static void
configure_plugin_cb (GtkButton *button, PeasEngine *engine)
{
	PeasPluginInfo *info = g_object_get_data (G_OBJECT (button), "rb-plugin-info");
	GtkWindow *parent = GTK_WINDOW (gtk_widget_get_root (GTK_WIDGET (button)));
	g_autoptr(GObject) extension = NULL;
	GtkWidget *content;
	GtkWidget *dialog;

	extension = peas_engine_create_extension (engine, info, RB_TYPE_PLUGIN_CONFIGURABLE, NULL);
	if (extension == NULL)
		return;

	content = rb_plugin_configurable_create_configure_widget (RB_PLUGIN_CONFIGURABLE (extension));
	if (content == NULL)
		return;

	dialog = gtk_dialog_new_with_buttons (peas_plugin_info_get_name (info), parent,
					      GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
					      _("_Close"), GTK_RESPONSE_CLOSE, NULL);
	g_object_set_data_full (G_OBJECT (dialog), "rb-plugin-config", g_steal_pointer (&extension), g_object_unref);
	g_object_set_data (G_OBJECT (dialog), "rb-plugin-info", info);
	if (g_object_is_floating (content))
		g_object_ref_sink (content);
	gtk_box_append (GTK_BOX (gtk_dialog_get_content_area (GTK_DIALOG (dialog))), content);
	g_object_unref (content);
	g_signal_connect_swapped (dialog, "response", G_CALLBACK (gtk_window_destroy), dialog);
	g_signal_connect_object (engine, "unload-plugin", G_CALLBACK (plugin_unloaded_cb), dialog, 0);
	gtk_window_present (GTK_WINDOW (dialog));
}

static void
sync_configure_button (PeasEngine *engine, GParamSpec *pspec, GtkWidget *button)
{
	PeasPluginInfo *info = g_object_get_data (G_OBJECT (button), "rb-plugin-info");

	gtk_widget_set_visible (button, peas_plugin_info_is_loaded (info) &&
				peas_engine_provides_extension (engine, info, RB_TYPE_PLUGIN_CONFIGURABLE));
}

static GtkWidget *
create_plugins_page (void)
{
	PeasEngine *engine = peas_engine_get_default ();
	GtkWidget *scroller = gtk_scrolled_window_new ();
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
	const GList *l;

	g_object_set (box, "margin-start", 12, "margin-end", 12,
		      "margin-top", 12, "margin-bottom", 12, NULL);
	gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroller), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroller), box);

	for (l = peas_engine_get_plugin_list (engine); l != NULL; l = l->next) {
		PeasPluginInfo *info = l->data;
		GtkWidget *button;
		GtkWidget *row;
		GtkWidget *configure;

		if (peas_plugin_info_is_hidden (info))
			continue;

		button = gtk_check_button_new_with_label (peas_plugin_info_get_name (info));
		gtk_widget_set_tooltip_text (button, peas_plugin_info_get_description (info));
		g_object_set_data (G_OBJECT (button), "rb-plugin-info", info);
		sync_plugin_button (engine, NULL, GTK_CHECK_BUTTON (button));

		if (peas_plugin_info_is_builtin (info)) {
			gtk_widget_set_sensitive (button, FALSE);
		} else {
			g_signal_connect_object (button, "toggled", G_CALLBACK (plugin_toggled_cb), engine, 0);
			g_signal_connect_object (engine, "notify::loaded-plugins", G_CALLBACK (sync_plugin_button), button, 0);
		}
		row = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
		gtk_widget_set_hexpand (button, TRUE);
		gtk_box_append (GTK_BOX (row), button);

		configure = gtk_button_new_with_mnemonic (_("_Configure"));
		g_object_set_data (G_OBJECT (configure), "rb-plugin-info", info);
		g_signal_connect_object (configure, "clicked", G_CALLBACK (configure_plugin_cb), engine, 0);
		g_signal_connect_object (engine, "notify::loaded-plugins", G_CALLBACK (sync_configure_button), configure, 0);
		sync_configure_button (engine, NULL, configure);
		gtk_box_append (GTK_BOX (row), configure);

		gtk_box_append (GTK_BOX (box), row);
	}

	return scroller;
}
#endif

/**
 * rb_shell_preferences_new:
 * @views: (element-type RB.Source) (transfer none): list of sources to check for preferences pages
 *
 * Creates the #RBShellPreferences instance, populating it with the
 * preferences pages for the sources in the list.
 *
 * Return value: the #RBShellPreferences instance
 */
GtkWidget *
rb_shell_preferences_new (GList *views)
{
	RBShellPreferences *shell_preferences;
	GtkWidget *plugins_page;
#if GTK_MAJOR_VERSION < 4
	GtkBuilder *builder;
#endif

	shell_preferences = g_object_new (RB_TYPE_SHELL_PREFERENCES,
				          NULL, NULL);

	g_return_val_if_fail (shell_preferences->priv != NULL, NULL);

	for (; views; views = views->next)
	{
		char *name = NULL;
		g_object_get (views->data, "name", &name, NULL);
		if (name == NULL) {
			g_warning ("Page %p of type %s has no name",
				   views->data,
				   G_OBJECT_TYPE_NAME (views->data));
			continue;
		}
		rb_shell_preferences_append_view_page (shell_preferences,
						       name,
						       RB_DISPLAY_PAGE (views->data));
		g_free (name);
	}

	/* make sure this goes last */
#if GTK_MAJOR_VERSION >= 4
	plugins_page = create_plugins_page ();
#else
	builder = rb_builder_load ("plugin-prefs.ui", NULL);
	plugins_page = GTK_WIDGET (gtk_builder_get_object (builder, "plugins_box"));
#endif
	gtk_notebook_append_page (GTK_NOTEBOOK (shell_preferences->priv->notebook),
				  plugins_page, gtk_label_new (_("Plugins")));
#if GTK_MAJOR_VERSION < 4
	g_object_unref (builder);
#endif

	return GTK_WIDGET (shell_preferences);
}

#if GTK_MAJOR_VERSION < 4
static gboolean
rb_shell_preferences_window_delete_cb (GtkWidget *window,
				       GdkEventAny *event,
				       RBShellPreferences *shell_preferences)
{
	gtk_widget_hide (GTK_WIDGET (shell_preferences));

	return TRUE;
}
#endif

static void
rb_shell_preferences_response_cb (GtkDialog *dialog,
				  int response_id,
				  RBShellPreferences *shell_preferences)
{
	if (response_id == GTK_RESPONSE_CLOSE)
		gtk_widget_hide (GTK_WIDGET (shell_preferences));
}

static void
column_check_toggled_cb (GtkWidget *widget, RBShellPreferences *preferences)
{
	const char *prop_name;
	const char *column;
	GVariantBuilder *b;
	GVariantIter *iter;
	GVariant *v;

	if (preferences->priv->applying_settings)
		return;

	prop_name = (const char *)g_object_get_data (G_OBJECT (widget), COLUMN_CHECK_PROP_NAME);
	g_assert (prop_name);

	v = g_settings_get_value (preferences->priv->source_settings, "visible-columns");

	/* remove from current column list */
	b = g_variant_builder_new (G_VARIANT_TYPE ("as"));
	iter = g_variant_iter_new (v);
	while (g_variant_iter_loop (iter, "s", &column)) {
		if (g_strcmp0 (column, prop_name) != 0) {
			g_variant_builder_add (b, "s", column);
		}
	}
	g_variant_iter_free (iter);
	g_variant_unref (v);

	/* if enabled, add it */
#if GTK_MAJOR_VERSION >= 4
	if (gtk_check_button_get_active (GTK_CHECK_BUTTON (widget))) {
#else
	if (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (widget))) {
#endif
		g_variant_builder_add (b, "s", prop_name);
	}

	v = g_variant_builder_end (b);

	g_settings_set_value (preferences->priv->source_settings, "visible-columns", v);

	g_variant_builder_unref (b);
}

/**
 * rb_shell_preferences_browser_views_activated_cb:
 * @widget: the radio button that was selected
 * @shell_preferences: the #RBShellPreferences instance
 *
 * Signal handler used for the radio buttons used to configure the
 * visible browser views.
 */
void
rb_shell_preferences_browser_views_activated_cb (GtkWidget *widget,
						 RBShellPreferences *shell_preferences)
{
	int index;

	if (shell_preferences->priv->applying_settings)
		return;
#if GTK_MAJOR_VERSION >= 4
	if (!gtk_check_button_get_active (GTK_CHECK_BUTTON (widget)))
#else
	if (!gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (widget)))
#endif
		return;

	index = g_slist_index (shell_preferences->priv->browser_views_group, widget);

	g_settings_set_enum (shell_preferences->priv->source_settings, "browser-views", index);
}

static void
source_settings_changed_cb (GSettings *settings, const char *key, RBShellPreferences *preferences)
{
	if (g_strcmp0 (key, "browser-views") == 0) {
		int view;
		GtkWidget *widget;

		view = g_settings_get_enum (preferences->priv->source_settings, "browser-views");
		widget = GTK_WIDGET (g_slist_nth_data (preferences->priv->browser_views_group, view));
		if (widget == NULL)
			return;
		preferences->priv->applying_settings = TRUE;
#if GTK_MAJOR_VERSION >= 4
		gtk_check_button_set_active (GTK_CHECK_BUTTON (widget), TRUE);
#else
		gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (widget), TRUE);
#endif
		preferences->priv->applying_settings = FALSE;

	} else if (g_strcmp0 (key, "visible-columns") == 0) {
		char **columns;
		GHashTableIter iter;
		gpointer name_ptr;
		gpointer widget_ptr;

		columns = g_settings_get_strv (preferences->priv->source_settings, "visible-columns");

		preferences->priv->applying_settings = TRUE;
		g_hash_table_iter_init (&iter, preferences->priv->column_checks);
		while (g_hash_table_iter_next (&iter, &name_ptr, &widget_ptr)) {
			gboolean enabled;

			enabled = rb_str_in_strv (name_ptr, (const char **)columns);
#if GTK_MAJOR_VERSION >= 4
			gtk_check_button_set_active (GTK_CHECK_BUTTON (widget_ptr), enabled);
#else
			gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (widget_ptr), enabled);
#endif
		}
		preferences->priv->applying_settings = FALSE;

		g_strfreev (columns);
	}
}

static void
player_settings_changed_cb (GSettings *settings, const char *key, RBShellPreferences *preferences)
{
	if (g_strcmp0 (key, "transition-time") == 0) {
		gtk_range_set_value (GTK_RANGE (preferences->priv->transition_duration),
				     g_settings_get_double (settings, key));
	}
}

static void
sync_transition_time (GSettings *settings, GtkRange *range)
{
	g_settings_set_double (settings,
			       "transition-time",
			       gtk_range_get_value (range));
}

static void
transition_time_changed_cb (GtkRange *range, RBShellPreferences *preferences)
{
	rb_settings_delayed_sync (preferences->priv->player_settings,
				  (RBDelayedSyncFunc) sync_transition_time,
				  g_object_ref (range),
				  g_object_unref);
}

static GtkWidget *
get_box_for_location (RBShellPreferences *prefs, RBShellPrefsUILocation location)
{
	switch (location) {
	case RB_SHELL_PREFS_UI_LOCATION_GENERAL:
		return prefs->priv->general_prefs_plugin_box;
	case RB_SHELL_PREFS_UI_LOCATION_PLAYBACK:
		return prefs->priv->playback_prefs_plugin_box;
	default:
		g_assert_not_reached();
	}
}

/**
 * rb_shell_preferences_add_widget:
 * @prefs: the #RBShellPreferences
 * @widget: the #GtkWidget to insert into the preferences window
 * @location: the location at which to insert the widget
 * @expand: whether the widget should be given extra space
 * @fill: whether the widget should fill all space allocated to it
 *
 * Adds a widget to the preferences window.  See #gtk_box_pack_start for
 * details on how the expand and fill parameters work.  This function can be
 * used to add widgets to the 'general' and 'playback' pages.
 */
void
rb_shell_preferences_add_widget (RBShellPreferences *prefs,
				 GtkWidget *widget,
				 RBShellPrefsUILocation location,
				 gboolean expand,
				 gboolean fill)
{
	GtkWidget *box;

	box = get_box_for_location (prefs, location);
#if GTK_MAJOR_VERSION >= 4
	gtk_widget_set_vexpand (widget, expand);
	if (expand && !fill)
		gtk_widget_set_valign (widget, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (box), widget);
#else
	gtk_box_pack_start (GTK_BOX (box), widget, expand, fill, 0);
#endif
}

/**
 * rb_shell_preferences_remove_widget:
 * @prefs: the #RBShellPreferences
 * @widget: the #GtkWidget to remove from the preferences window
 * @location: the UI location to which the widget was originally added
 *
 * Removes a widget added with #rb_shell_preferences_add_widget from the preferences window.
 */
void
rb_shell_preferences_remove_widget (RBShellPreferences *prefs,
				    GtkWidget *widget,
				    RBShellPrefsUILocation location)
{
	GtkWidget *box;

	box = get_box_for_location (prefs, location);
#if GTK_MAJOR_VERSION >= 4
	gtk_box_remove (GTK_BOX (box), widget);
#else
	gtk_container_remove (GTK_CONTAINER (box), widget);
#endif
}

#define ENUM_ENTRY(NAME, DESC) { NAME, "" #NAME "", DESC }

/**
 * RBShellPrefsUILocation:
 * @RB_SHELL_PREFS_UI_LOCATION_GENERAL: The "general" preferences page
 * @RB_SHELL_PREFS_UI_LOCATION_PLAYBACK: THe "playback" preferences page
 *
 * Locations available for adding new widgets to the preferences dialog.
 */
GType
rb_shell_prefs_ui_location_get_type (void)
{
	static GType etype = 0;

	if (etype == 0)	{
		static const GEnumValue values[] = {
			ENUM_ENTRY (RB_SHELL_PREFS_UI_LOCATION_GENERAL, "general"),
			ENUM_ENTRY (RB_SHELL_PREFS_UI_LOCATION_PLAYBACK, "playback"),
			{ 0, 0, 0 }
		};

		etype = g_enum_register_static ("RBShellPrefsUILocation", values);
	}

	return etype;
}
