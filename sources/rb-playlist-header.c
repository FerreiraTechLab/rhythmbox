/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 *  Header shown above the track list of playlists: a mosaic of the album
 *  covers, the playlist name and size, and play / shuffle buttons (GTK 4 only).
 */

#include "config.h"

#include <glib/gi18n.h>

#include "rb-playlist-header.h"
#include "rb-album-view.h"
#include "rb-entry-view.h"
#include "rb-ext-db.h"
#include "rb-util.h"
#include "rb-shell.h"
#ifdef HAVE_LIBADWAITA
#include <adwaita.h>
#endif

/* the textures are loaded at twice the largest size they are shown at,
 * so they stay sharp on scaled displays; CSS sets the displayed size.
 */
#define MOSAIC_TILE_ART_SIZE 128
#define MOSAIC_SINGLE_ART_SIZE 256
#define MOSAIC_TILES 4
#define MOSAIC_SCAN_LIMIT 300

struct _RBPlaylistHeader
{
	GtkBox parent;

	RBSource *source;
	RBShellPlayer *player;
	RBEntryView *view;
	RBExtDB *art_store;

	GtkWidget *content;
	GtkWidget *mosaic;
	GtkWidget *title;
	GtkWidget *stats;
	GtkWidget *play_button;
	GtkWidget *shuffle_button;

	guint update_id;
};

G_DEFINE_TYPE (RBPlaylistHeader, rb_playlist_header, GTK_TYPE_BOX)

static RhythmDBQueryModel *
get_model (RBPlaylistHeader *header)
{
	RhythmDBQueryModel *model = NULL;

	g_object_get (header->view, "model", &model, NULL);
	return model;
}

static GtkWidget *
mosaic_tile_new (GdkTexture *texture, gboolean single)
{
	GtkWidget *image = gtk_image_new_from_paintable (GDK_PAINTABLE (texture));

	gtk_widget_add_css_class (image, single ? "playlist-mosaic-single" : "playlist-mosaic-tile");
	return image;
}

static void
clear_mosaic (RBPlaylistHeader *header)
{
	GtkWidget *child;

	while ((child = gtk_widget_get_first_child (header->mosaic)) != NULL)
		gtk_grid_remove (GTK_GRID (header->mosaic), child);
}

/* collects the covers of the first albums of the list */
static GPtrArray *
collect_covers (RBPlaylistHeader *header, RhythmDBQueryModel *model, int size)
{
	GPtrArray *textures = g_ptr_array_new_with_free_func (g_object_unref);
	GHashTable *seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	GtkTreeIter iter;
	gboolean valid;
	int scanned = 0;

	valid = gtk_tree_model_get_iter_first (GTK_TREE_MODEL (model), &iter);
	while (valid && textures->len < MOSAIC_TILES && scanned++ < MOSAIC_SCAN_LIMIT) {
		RhythmDBEntry *entry = rhythmdb_query_model_iter_to_entry (model, &iter);
		RBExtDBKey *key = rhythmdb_entry_create_ext_db_key (entry, RHYTHMDB_PROP_ALBUM);
		char *name = rb_ext_db_key_to_string (key);

		if (!g_hash_table_contains (seen, name)) {
			char *filename = rb_ext_db_lookup (header->art_store, key, NULL);
			GdkTexture *texture = NULL;

			if (filename != NULL)
				texture = rb_album_art_load (filename, NULL, size, NULL);
			if (texture != NULL)
				g_ptr_array_add (textures, texture);
			g_hash_table_add (seen, g_steal_pointer (&name));
			g_free (filename);
		}

		g_free (name);
		rb_ext_db_key_free (key);
		rhythmdb_entry_unref (entry);
		valid = gtk_tree_model_iter_next (GTK_TREE_MODEL (model), &iter);
	}

	g_hash_table_unref (seen);
	return textures;
}

static void
update_mosaic (RBPlaylistHeader *header, RhythmDBQueryModel *model)
{
	GPtrArray *textures;
	guint i;

	clear_mosaic (header);
	textures = model != NULL ? collect_covers (header, model, MOSAIC_TILE_ART_SIZE) : NULL;

	if (textures != NULL && textures->len >= MOSAIC_TILES) {
		for (i = 0; i < MOSAIC_TILES; i++) {
			gtk_grid_attach (GTK_GRID (header->mosaic),
					 mosaic_tile_new (g_ptr_array_index (textures, i), FALSE),
					 i % 2, i / 2, 1, 1);
		}
	} else if (textures != NULL && textures->len > 0) {
		/* not enough albums for a mosaic: show the first cover, larger */
		GPtrArray *single = collect_covers (header, model, MOSAIC_SINGLE_ART_SIZE);

		if (single->len > 0) {
			gtk_grid_attach (GTK_GRID (header->mosaic),
					 mosaic_tile_new (g_ptr_array_index (single, 0), TRUE),
					 0, 0, 1, 1);
		}
		g_ptr_array_unref (single);
	} else {
		GIcon *icon = NULL;
		GtkWidget *image;

		g_object_get (header->source, "icon", &icon, NULL);
		if (icon != NULL)
			image = gtk_image_new_from_gicon (icon);
		else
			image = gtk_image_new_from_icon_name ("view-list-symbolic");
		g_clear_object (&icon);
		gtk_widget_add_css_class (image, "playlist-mosaic-placeholder");
		gtk_grid_attach (GTK_GRID (header->mosaic), image, 0, 0, 1, 1);
	}

	g_clear_pointer (&textures, g_ptr_array_unref);
}

static void
update_stats (RBPlaylistHeader *header, RhythmDBQueryModel *model)
{
	int count = 0;
	long duration = 0;
	char *text;

	if (model != NULL) {
		count = gtk_tree_model_iter_n_children (GTK_TREE_MODEL (model), NULL);
		duration = rhythmdb_query_model_get_duration (model);
	}

	/* the same wording as the status bar, without the file size */
	text = rhythmdb_compute_status_normal (count, duration, 0, "%d song", "%d songs");
	gtk_label_set_text (GTK_LABEL (header->stats), text);
	g_free (text);

	gtk_widget_set_sensitive (header->play_button, count > 0);
	gtk_widget_set_sensitive (header->shuffle_button, count > 0);
}

static void
update_title (RBPlaylistHeader *header)
{
	char *name = NULL;

	g_object_get (header->source, "name", &name, NULL);
	gtk_label_set_text (GTK_LABEL (header->title), name != NULL ? name : "");
	g_free (name);
}

static void
name_changed_cb (GObject *source, GParamSpec *pspec, RBPlaylistHeader *header)
{
	update_title (header);
}

static gboolean
update_cb (gpointer data)
{
	RBPlaylistHeader *header = RB_PLAYLIST_HEADER (data);
	RhythmDBQueryModel *model = get_model (header);

	header->update_id = 0;
	/* the source only gets its name after it is constructed */
	update_title (header);
	update_stats (header, model);
	update_mosaic (header, model);
	g_clear_object (&model);
	return G_SOURCE_REMOVE;
}

static void
queue_update (RBPlaylistHeader *header)
{
	/* query models are filled a row at a time */
	if (header->update_id == 0)
		header->update_id = g_timeout_add (150, update_cb, header);
}

static void
entries_changed_cb (RBEntryView *view, gpointer entry, RBPlaylistHeader *header)
{
	queue_update (header);
}

static void
entries_replaced_cb (RBEntryView *view, RBPlaylistHeader *header)
{
	queue_update (header);
}

static void
art_added_cb (RBExtDB *store, RBExtDBKey *key, const char *filename, GValue *data, RBPlaylistHeader *header)
{
	queue_update (header);
}

static void
play (RBPlaylistHeader *header, gboolean shuffle)
{
	RhythmDBQueryModel *model = get_model (header);
	gboolean old_shuffle = FALSE;
	gboolean repeat = FALSE;
	GtkTreeIter iter;
	int count;

	if (model == NULL)
		return;

	count = gtk_tree_model_iter_n_children (GTK_TREE_MODEL (model), NULL);
	if (count > 0 &&
	    gtk_tree_model_iter_nth_child (GTK_TREE_MODEL (model), &iter, NULL,
					   shuffle ? g_random_int_range (0, count) : 0)) {
		RhythmDBEntry *entry = rhythmdb_query_model_iter_to_entry (model, &iter);

		/* "Play" plays the list in its order, "Shuffle" in random order */
		rb_shell_player_get_playback_state (header->player, &old_shuffle, &repeat);
		if (old_shuffle != shuffle)
			rb_shell_player_set_playback_state (header->player, shuffle, repeat);
		rb_shell_player_play_entry (header->player, entry, header->source);
		rhythmdb_entry_unref (entry);
	}
	g_object_unref (model);
}

static void
play_clicked_cb (GtkButton *button, RBPlaylistHeader *header)
{
	play (header, FALSE);
}

static void
shuffle_clicked_cb (GtkButton *button, RBPlaylistHeader *header)
{
	play (header, TRUE);
}

static GtkWidget *
pill_button_new (const char *icon, const char *label, GtkWidget **label_widget)
{
	GtkWidget *button = gtk_button_new ();
	GtkWidget *content = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);

	*label_widget = gtk_label_new (label);
	gtk_widget_set_halign (content, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (content), gtk_image_new_from_icon_name (icon));
	gtk_box_append (GTK_BOX (content), *label_widget);
	gtk_button_set_child (GTK_BUTTON (button), content);
	gtk_widget_set_tooltip_text (button, label);
	gtk_widget_add_css_class (button, "pill");
	return button;
}

#ifdef HAVE_LIBADWAITA
/* on phone sized windows the buttons only keep their icons */
static void
setup_compact_layout (RBPlaylistHeader *header, GtkWidget *play_label, GtkWidget *shuffle_label)
{
	GtkWidget *bin = adw_breakpoint_bin_new ();
	AdwBreakpoint *breakpoint = adw_breakpoint_new (adw_breakpoint_condition_parse ("max-width: 480px"));
	GValue value = G_VALUE_INIT;

	g_value_init (&value, G_TYPE_BOOLEAN);
	g_value_set_boolean (&value, FALSE);
	adw_breakpoint_add_setter (breakpoint, G_OBJECT (play_label), "visible", &value);
	adw_breakpoint_add_setter (breakpoint, G_OBJECT (shuffle_label), "visible", &value);
	g_value_unset (&value);

	gtk_widget_set_size_request (bin, 160, 72);
	gtk_widget_set_hexpand (bin, TRUE);
	adw_breakpoint_bin_set_child (ADW_BREAKPOINT_BIN (bin), header->content);
	adw_breakpoint_bin_add_breakpoint (ADW_BREAKPOINT_BIN (bin), breakpoint);
	gtk_box_append (GTK_BOX (header), bin);
}
#endif

static void
rb_playlist_header_dispose (GObject *object)
{
	RBPlaylistHeader *header = RB_PLAYLIST_HEADER (object);

	g_clear_handle_id (&header->update_id, g_source_remove);
	if (header->art_store != NULL)
		g_signal_handlers_disconnect_by_data (header->art_store, header);
	g_clear_object (&header->art_store);
	g_clear_object (&header->player);
	header->source = NULL;
	header->view = NULL;

	G_OBJECT_CLASS (rb_playlist_header_parent_class)->dispose (object);
}

static void
rb_playlist_header_class_init (RBPlaylistHeaderClass *klass)
{
	G_OBJECT_CLASS (klass)->dispose = rb_playlist_header_dispose;
}

static void
rb_playlist_header_init (RBPlaylistHeader *header)
{
	GtkWidget *info;
	GtkWidget *buttons;
	GtkWidget *play_label;
	GtkWidget *shuffle_label;

	gtk_orientable_set_orientation (GTK_ORIENTABLE (header), GTK_ORIENTATION_HORIZONTAL);
	gtk_widget_add_css_class (GTK_WIDGET (header), "playlist-header");
	header->content = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 18);
	gtk_widget_set_hexpand (header->content, TRUE);

	header->mosaic = gtk_grid_new ();
	gtk_widget_add_css_class (header->mosaic, "playlist-mosaic");
	gtk_widget_set_overflow (header->mosaic, GTK_OVERFLOW_HIDDEN);
	gtk_widget_set_valign (header->mosaic, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (header->content), header->mosaic);

	info = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_valign (info, GTK_ALIGN_CENTER);
	gtk_widget_set_hexpand (info, TRUE);
	gtk_box_append (GTK_BOX (header->content), info);

	header->title = gtk_label_new (NULL);
	gtk_widget_add_css_class (header->title, "playlist-header-title");
	gtk_label_set_xalign (GTK_LABEL (header->title), 0.0);
	gtk_label_set_ellipsize (GTK_LABEL (header->title), PANGO_ELLIPSIZE_END);
	gtk_box_append (GTK_BOX (info), header->title);

	header->stats = gtk_label_new (NULL);
	gtk_widget_add_css_class (header->stats, "playlist-header-stats");
	gtk_widget_add_css_class (header->stats, "dim-label");
	gtk_label_set_xalign (GTK_LABEL (header->stats), 0.0);
	gtk_label_set_ellipsize (GTK_LABEL (header->stats), PANGO_ELLIPSIZE_END);
	gtk_box_append (GTK_BOX (info), header->stats);

	buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_add_css_class (buttons, "playlist-header-buttons");
	gtk_box_append (GTK_BOX (info), buttons);

	header->play_button = pill_button_new ("media-playback-start-symbolic", _("Play"), &play_label);
	gtk_widget_add_css_class (header->play_button, "suggested-action");
	g_signal_connect (header->play_button, "clicked", G_CALLBACK (play_clicked_cb), header);
	gtk_box_append (GTK_BOX (buttons), header->play_button);

	header->shuffle_button = pill_button_new ("media-playlist-shuffle-symbolic", _("Shuffle"), &shuffle_label);
	g_signal_connect (header->shuffle_button, "clicked", G_CALLBACK (shuffle_clicked_cb), header);
	gtk_box_append (GTK_BOX (buttons), header->shuffle_button);

#ifdef HAVE_LIBADWAITA
	setup_compact_layout (header, play_label, shuffle_label);
#else
	gtk_box_append (GTK_BOX (header), header->content);
#endif
}

/**
 * rb_playlist_header_new:
 * @source: the playlist source
 * @player: the #RBShellPlayer
 * @kind: what the playlist is, shown above its name
 *
 * Creates the header for the track list of @source.  It follows the source's
 * entry view, so it also reflects search and filters.
 *
 * Return value: the header widget
 */
GtkWidget *
rb_playlist_header_new (RBSource *source, RBShellPlayer *player, const char *kind)
{
	RBPlaylistHeader *header = g_object_new (RB_TYPE_PLAYLIST_HEADER, NULL);
	GtkWidget *kind_label = gtk_label_new (kind);
	GtkWidget *info = gtk_widget_get_next_sibling (header->mosaic);

	header->source = source;
	header->player = g_object_ref (player);
	header->view = rb_source_get_entry_view (source);
	header->art_store = rb_ext_db_new ("album-art");

	gtk_widget_add_css_class (kind_label, "playlist-header-kind");
	gtk_widget_add_css_class (kind_label, "dim-label");
	gtk_label_set_xalign (GTK_LABEL (kind_label), 0.0);
	gtk_box_prepend (GTK_BOX (info), kind_label);

	g_signal_connect_object (source, "notify::name", G_CALLBACK (name_changed_cb), header, 0);
	g_signal_connect_object (header->view, "entry-added", G_CALLBACK (entries_changed_cb), header, 0);
	g_signal_connect_object (header->view, "entry-deleted", G_CALLBACK (entries_changed_cb), header, 0);
	g_signal_connect_object (header->view, "entries-replaced", G_CALLBACK (entries_replaced_cb), header, 0);
	g_signal_connect_object (header->art_store, "added", G_CALLBACK (art_added_cb), header, 0);

	update_mosaic (header, NULL);
	queue_update (header);
	return GTK_WIDGET (header);
}

/**
 * rb_playlist_header_attach:
 * @source: the playlist source
 * @grid: the grid holding the source's toolbar and track list
 * @kind: what the playlist is, shown above its name
 *
 * Creates the header for @source and puts it above everything else in @grid.
 *
 * Return value: (transfer none): the header widget
 */
GtkWidget *
rb_playlist_header_attach (RBSource *source, GtkGrid *grid, const char *kind)
{
	RBShell *shell = NULL;
	RBShellPlayer *player = NULL;
	GtkWidget *header;

	g_object_get (source, "shell", &shell, NULL);
	g_object_get (shell, "shell-player", &player, NULL);

	header = rb_playlist_header_new (source, player, kind);
	gtk_grid_insert_row (grid, 0);
	gtk_grid_attach (grid, header, 0, 0, 1, 1);

	g_object_unref (player);
	g_object_unref (shell);
	return header;
}
