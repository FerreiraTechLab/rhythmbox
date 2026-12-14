/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 *  Full-window "now playing" page: large cover art and the upcoming
 *  tracks of the playing source (GTK 4 only).
 */

#include "config.h"

#include <glib/gi18n.h>

#include "rb-now-playing.h"
#ifdef HAVE_LIBADWAITA
#include <adwaita.h>
#endif
#include "rb-album-view.h"
#include "rb-ext-db.h"
#include "rb-header.h"
#include "rb-source.h"
#include "rb-util.h"
#include "rb-debug.h"

#define COVER_ART_SIZE 900
#define THUMB_SIZE 44
#define THUMB_ART_SIZE 96
#define MAX_ROWS 100

struct _RBNowPlaying
{
	GtkBox parent;

	RhythmDB *db;
	RBShellPlayer *player;
	RBExtDB *art_store;

	RhythmDBEntry *entry;
	RBSource *source;
	gulong source_handler;
	RhythmDBQueryModel *model;
	gulong model_handlers[3];
	guint rebuild_id;
	gboolean dirty;

	GHashTable *thumbs;

	GtkWidget *picture;
	GtkWidget *placeholder;
	GtkWidget *title;
	GtkWidget *subtitle;
	GtkWidget *source_label;
	GtkWidget *list;
	GtkWidget *scroll;
	GtkWidget *content;
	GtkWidget *queue;

	/* playback controls, shown in the compact layout where the player bar is reduced */
	GtkWidget *controls;
	GtkWidget *scale;
	GtkWidget *elapsed_label;
	GtkWidget *duration_label;
	GtkWidget *play_button;
	gulong duration;

	GtkCssProvider *css;
	char *css_class;
};

G_DEFINE_FINAL_TYPE (RBNowPlaying, rb_now_playing, GTK_TYPE_BOX)

static void rebuild_list (RBNowPlaying *np);

/* artwork */

static void
update_colors (RBNowPlaying *np, const GdkRGBA *color)
{
	char *css;

	if (color != NULL) {
		int r = (int) (color->red * 255);
		int g = (int) (color->green * 255);
		int b = (int) (color->blue * 255);

		css = g_strdup_printf (".%s { background-image: linear-gradient(160deg, rgba(%d,%d,%d,0.50), rgba(%d,%d,%d,0.12) 55%%, transparent); }",
				       np->css_class, r, g, b, r, g, b);
	} else {
		css = g_strdup ("");
	}
	gtk_css_provider_load_from_string (np->css, css);
	g_free (css);
}

static void
set_cover (RBNowPlaying *np, const char *filename, GValue *data)
{
	GdkRGBA color;
	GdkTexture *texture = rb_album_art_load (filename, data, COVER_ART_SIZE, &color);

	gtk_picture_set_paintable (GTK_PICTURE (np->picture), GDK_PAINTABLE (texture));
	gtk_widget_set_visible (np->placeholder, texture == NULL);
	update_colors (np, texture != NULL ? &color : NULL);
	g_clear_object (&texture);
}

static void
cover_art_cb (RBExtDBKey *key, RBExtDBKey *store_key, const char *filename, GValue *data, RBNowPlaying *np)
{
	if (np->entry != NULL && rhythmdb_entry_matches_ext_db_key (np->db, np->entry, store_key))
		set_cover (np, filename, data);
}

typedef struct {
	RBNowPlaying *np;
	char *album;
} ThumbRequest;

static void
thumb_request_free (ThumbRequest *req)
{
	g_object_unref (req->np);
	g_free (req->album);
	g_free (req);
}

static void
apply_thumb (RBNowPlaying *np, const char *album)
{
	GdkTexture *texture = g_hash_table_lookup (np->thumbs, album);
	GtkWidget *row;

	for (row = gtk_widget_get_first_child (np->list); row != NULL; row = gtk_widget_get_next_sibling (row)) {
		if (g_strcmp0 (g_object_get_data (G_OBJECT (row), "rb-album"), album) == 0)
			rb_album_cover_set_texture (g_object_get_data (G_OBJECT (row), "rb-cover"), texture);
	}
}

static void
thumb_art_cb (RBExtDBKey *key, RBExtDBKey *store_key, const char *filename, GValue *data, ThumbRequest *req)
{
	RBNowPlaying *np = req->np;
	GdkTexture *texture;

	if (np->thumbs == NULL)
		return;

	texture = rb_album_art_load (filename, data, THUMB_ART_SIZE, NULL);
	g_hash_table_replace (np->thumbs, g_strdup (req->album), texture);
	apply_thumb (np, req->album);
}

static void
request_thumb (RBNowPlaying *np, RhythmDBEntry *entry)
{
	const char *album = rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ALBUM);
	ThumbRequest *req;
	RBExtDBKey *key;

	if (album == NULL || g_hash_table_contains (np->thumbs, album))
		return;

	g_hash_table_insert (np->thumbs, g_strdup (album), NULL);

	req = g_new0 (ThumbRequest, 1);
	req->np = g_object_ref (np);
	req->album = g_strdup (album);
	key = rhythmdb_entry_create_ext_db_key (entry, RHYTHMDB_PROP_ALBUM);
	rb_ext_db_request (np->art_store, key,
			   (RBExtDBRequestCallback) thumb_art_cb,
			   req, (GDestroyNotify) thumb_request_free);
	rb_ext_db_key_free (key);
}

static void
art_added_cb (RBExtDB *store, RBExtDBKey *key, const char *filename, GValue *data, RBNowPlaying *np)
{
	const char *album;
	GtkWidget *row;

	cover_art_cb (key, key, filename, data, np);

	/* refresh thumbnails of the rows matching the new art */
	for (row = gtk_widget_get_first_child (np->list); row != NULL; row = gtk_widget_get_next_sibling (row)) {
		RhythmDBEntry *entry = g_object_get_data (G_OBJECT (row), "rb-entry");

		if (entry != NULL && rhythmdb_entry_matches_ext_db_key (np->db, entry, key)) {
			album = g_object_get_data (G_OBJECT (row), "rb-album");
			g_hash_table_replace (np->thumbs, g_strdup (album),
					      rb_album_art_load (filename, data, THUMB_ART_SIZE, NULL));
			apply_thumb (np, album);
			return;
		}
	}
}

/* the list of upcoming tracks */

static void
set_time_labels (RBNowPlaying *np, guint elapsed)
{
	char *str;

	str = rb_make_time_string (elapsed);
	gtk_label_set_text (GTK_LABEL (np->elapsed_label), str);
	g_free (str);

	str = np->duration > 0 ? rb_make_time_string (np->duration) : g_strdup ("");
	gtk_label_set_text (GTK_LABEL (np->duration_label), str);
	g_free (str);
}

static void
update_playing (RBNowPlaying *np)
{
	gboolean playing = FALSE;
	GtkWidget *row;

	rb_shell_player_get_playing (np->player, &playing, NULL);

	gtk_button_set_icon_name (GTK_BUTTON (np->play_button),
				  playing ? "media-playback-pause-symbolic" : "media-playback-start-symbolic");
	gtk_widget_set_tooltip_text (np->play_button, playing ? _("Pause") : _("Play"));

	for (row = gtk_widget_get_first_child (np->list); row != NULL; row = gtk_widget_get_next_sibling (row)) {
		RhythmDBEntry *entry = g_object_get_data (G_OBJECT (row), "rb-entry");
		GtkWidget *icon = g_object_get_data (G_OBJECT (row), "rb-playing-icon");

		if (entry == NULL || icon == NULL)
			continue;

		if (entry == np->entry) {
			gtk_widget_add_css_class (row, "playing");
			gtk_image_set_from_icon_name (GTK_IMAGE (icon),
						      playing ? "audio-volume-high-symbolic" : "media-playback-pause-symbolic");
			gtk_widget_set_visible (icon, TRUE);
		} else {
			gtk_widget_remove_css_class (row, "playing");
			gtk_widget_set_visible (icon, FALSE);
		}
	}
}

static GtkWidget *
track_row_new (RBNowPlaying *np, RhythmDBEntry *entry)
{
	GtkWidget *row = gtk_list_box_row_new ();
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
	GtkWidget *cover_overlay = gtk_overlay_new ();
	GtkWidget *cover = rb_album_cover_new (THUMB_SIZE);
	GtkWidget *icon = gtk_image_new_from_icon_name ("audio-volume-high-symbolic");
	GtkWidget *text = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
	GtkWidget *title;
	GtkWidget *artist;
	GtkWidget *duration;
	const char *album = rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ALBUM);
	char *str;

	gtk_widget_add_css_class (row, "now-playing-track");

	gtk_overlay_set_child (GTK_OVERLAY (cover_overlay), cover);
	gtk_widget_add_css_class (icon, "now-playing-indicator");
	gtk_widget_set_halign (icon, GTK_ALIGN_FILL);
	gtk_widget_set_valign (icon, GTK_ALIGN_FILL);
	gtk_widget_set_visible (icon, FALSE);
	gtk_overlay_add_overlay (GTK_OVERLAY (cover_overlay), icon);
	gtk_widget_set_valign (cover_overlay, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (box), cover_overlay);

	title = gtk_label_new (rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_TITLE));
	gtk_widget_add_css_class (title, "now-playing-track-title");
	gtk_label_set_xalign (GTK_LABEL (title), 0.0);
	gtk_label_set_ellipsize (GTK_LABEL (title), PANGO_ELLIPSIZE_END);
	gtk_box_append (GTK_BOX (text), title);

	artist = gtk_label_new (rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ARTIST));
	gtk_widget_add_css_class (artist, "dim-label");
	gtk_label_set_xalign (GTK_LABEL (artist), 0.0);
	gtk_label_set_ellipsize (GTK_LABEL (artist), PANGO_ELLIPSIZE_END);
	gtk_box_append (GTK_BOX (text), artist);

	gtk_widget_set_hexpand (text, TRUE);
	gtk_widget_set_valign (text, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (box), text);

	str = rb_make_duration_string (rhythmdb_entry_get_ulong (entry, RHYTHMDB_PROP_DURATION));
	duration = gtk_label_new (str);
	g_free (str);
	gtk_widget_add_css_class (duration, "dim-label");
	gtk_widget_add_css_class (duration, "numeric");
	gtk_widget_set_valign (duration, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (box), duration);

	gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (row), box);
	g_object_set_data_full (G_OBJECT (row), "rb-entry", rhythmdb_entry_ref (entry),
				(GDestroyNotify) rhythmdb_entry_unref);
	g_object_set_data_full (G_OBJECT (row), "rb-album", g_strdup (album), g_free);
	g_object_set_data (G_OBJECT (row), "rb-cover", cover);
	g_object_set_data (G_OBJECT (row), "rb-playing-icon", icon);

	if (album != NULL && g_hash_table_contains (np->thumbs, album))
		rb_album_cover_set_texture (cover, g_hash_table_lookup (np->thumbs, album));
	else
		request_thumb (np, entry);

	return row;
}

static void
rebuild_list (RBNowPlaying *np)
{
	GtkTreeIter iter;
	int count = 0;

	np->dirty = FALSE;
	gtk_list_box_remove_all (GTK_LIST_BOX (np->list));

	if (np->entry == NULL)
		return;

	if (np->model == NULL || !rhythmdb_query_model_entry_to_iter (np->model, np->entry, &iter)) {
		/* not part of the source (a queued track, for example) */
		gtk_list_box_append (GTK_LIST_BOX (np->list), track_row_new (np, np->entry));
	} else {
		do {
			RhythmDBEntry *entry = rhythmdb_query_model_iter_to_entry (np->model, &iter);
			gtk_list_box_append (GTK_LIST_BOX (np->list), track_row_new (np, entry));
			rhythmdb_entry_unref (entry);
		} while (++count < MAX_ROWS && gtk_tree_model_iter_next (GTK_TREE_MODEL (np->model), &iter));
	}

	update_playing (np);
	gtk_adjustment_set_value (gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (np->scroll)), 0);
}

static gboolean
rebuild_timeout_cb (RBNowPlaying *np)
{
	np->rebuild_id = 0;
	rebuild_list (np);
	return G_SOURCE_REMOVE;
}

static void
schedule_rebuild (RBNowPlaying *np)
{
	if (!gtk_widget_get_mapped (GTK_WIDGET (np))) {
		np->dirty = TRUE;
		return;
	}
	if (np->rebuild_id == 0)
		np->rebuild_id = g_timeout_add (150, (GSourceFunc) rebuild_timeout_cb, np);
}

static void
row_inserted_cb (GtkTreeModel *model, GtkTreePath *path, GtkTreeIter *iter, RBNowPlaying *np)
{
	schedule_rebuild (np);
}

static void
row_deleted_cb (GtkTreeModel *model, GtkTreePath *path, RBNowPlaying *np)
{
	schedule_rebuild (np);
}

static void
set_model (RBNowPlaying *np, RhythmDBQueryModel *model)
{
	guint i;

	if (np->model == model)
		return;

	if (np->model != NULL) {
		for (i = 0; i < G_N_ELEMENTS (np->model_handlers); i++)
			g_clear_signal_handler (&np->model_handlers[i], np->model);
		g_clear_object (&np->model);
	}

	if (model != NULL) {
		np->model = g_object_ref (model);
		np->model_handlers[0] = g_signal_connect (model, "row-inserted", G_CALLBACK (row_inserted_cb), np);
		np->model_handlers[1] = g_signal_connect (model, "row-deleted", G_CALLBACK (row_deleted_cb), np);
		np->model_handlers[2] = g_signal_connect (model, "rows-reordered", G_CALLBACK (row_deleted_cb), np);
	}
	schedule_rebuild (np);
}

static void
source_model_changed_cb (RBSource *source, GParamSpec *pspec, RBNowPlaying *np)
{
	RhythmDBQueryModel *model = NULL;

	g_object_get (source, "query-model", &model, NULL);
	set_model (np, model);
	g_clear_object (&model);
}

static void
set_source (RBNowPlaying *np, RBSource *source)
{
	char *name = NULL;
	char *text;

	if (np->source != source) {
		if (np->source != NULL) {
			g_clear_signal_handler (&np->source_handler, np->source);
			g_clear_object (&np->source);
		}
		if (source != NULL) {
			np->source = g_object_ref (source);
			np->source_handler = g_signal_connect (source, "notify::query-model",
							       G_CALLBACK (source_model_changed_cb), np);
		}
	}

	if (source != NULL) {
		source_model_changed_cb (source, NULL, np);
		g_object_get (source, "name", &name, NULL);
	} else {
		set_model (np, NULL);
	}

	if (name != NULL) {
		text = g_strdup_printf (_("Playing from %s"), name);
		gtk_label_set_text (GTK_LABEL (np->source_label), text);
		g_free (text);
	} else {
		gtk_label_set_text (GTK_LABEL (np->source_label), "");
	}
	g_free (name);
}

/* player state */

static void
set_entry (RBNowPlaying *np, RhythmDBEntry *entry)
{
	if (np->entry == entry)
		return;

	g_clear_pointer (&np->entry, rhythmdb_entry_unref);
	if (entry != NULL)
		np->entry = rhythmdb_entry_ref (entry);

	np->duration = entry ? rhythmdb_entry_get_ulong (entry, RHYTHMDB_PROP_DURATION) : 0;
	gtk_range_set_range (GTK_RANGE (np->scale), 0, MAX (np->duration, 1));
	gtk_widget_set_sensitive (np->scale, np->duration > 0);
	set_time_labels (np, 0);

	if (entry != NULL) {
		const char *artist = rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ARTIST);
		const char *album = rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ALBUM);
		RBExtDBKey *key;
		char *subtitle;

		gtk_label_set_text (GTK_LABEL (np->title), rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_TITLE));
		if (album != NULL && album[0] != '\0')
			subtitle = g_strdup_printf ("%s • %s", artist, album);
		else
			subtitle = g_strdup (artist);
		gtk_label_set_text (GTK_LABEL (np->subtitle), subtitle);
		g_free (subtitle);

		key = rhythmdb_entry_create_ext_db_key (entry, RHYTHMDB_PROP_ALBUM);
		rb_ext_db_request (np->art_store, key,
				   (RBExtDBRequestCallback) cover_art_cb,
				   g_object_ref (np), g_object_unref);
		rb_ext_db_key_free (key);
	} else {
		gtk_label_set_text (GTK_LABEL (np->title), _("Not Playing"));
		gtk_label_set_text (GTK_LABEL (np->subtitle), "");
		set_cover (np, NULL, NULL);
	}

	set_source (np, rb_shell_player_get_playing_source (np->player));
	schedule_rebuild (np);
}

static void
elapsed_changed_cb (RBShellPlayer *player, guint elapsed, RBNowPlaying *np)
{
	gtk_range_set_value (GTK_RANGE (np->scale), elapsed);
	set_time_labels (np, elapsed);
}

static gboolean
seek_cb (GtkRange *range, GtkScrollType scroll, double value, RBNowPlaying *np)
{
	if (np->duration > 0)
		rb_shell_player_set_playing_time (np->player, (guint) CLAMP (value, 0, np->duration), NULL);
	return FALSE;
}

static void
playing_song_changed_cb (RBShellPlayer *player, RhythmDBEntry *entry, RBNowPlaying *np)
{
	set_entry (np, entry);
}

static void
playing_changed_cb (RBShellPlayer *player, gboolean playing, RBNowPlaying *np)
{
	update_playing (np);
}

static void
row_activated_cb (GtkListBox *box, GtkListBoxRow *row, RBNowPlaying *np)
{
	RhythmDBEntry *entry = g_object_get_data (G_OBJECT (row), "rb-entry");

	if (entry == NULL)
		return;

	if (entry == np->entry)
		rb_shell_player_playpause (np->player, NULL);
	else if (np->source != NULL)
		rb_shell_player_play_entry (np->player, entry, np->source);
}

static void
map_cb (GtkWidget *widget, RBNowPlaying *np)
{
	if (np->dirty)
		rebuild_list (np);
}

/* construction */

static void
rb_now_playing_dispose (GObject *object)
{
	RBNowPlaying *np = RB_NOW_PLAYING (object);

	g_clear_handle_id (&np->rebuild_id, g_source_remove);
	set_model (np, NULL);
	if (np->source != NULL) {
		g_clear_signal_handler (&np->source_handler, np->source);
		g_clear_object (&np->source);
	}
	g_clear_pointer (&np->entry, rhythmdb_entry_unref);

	if (np->css != NULL) {
		gtk_style_context_remove_provider_for_display (gdk_display_get_default (),
							       GTK_STYLE_PROVIDER (np->css));
		g_clear_object (&np->css);
	}

	g_clear_pointer (&np->thumbs, g_hash_table_unref);
	g_clear_object (&np->art_store);
	g_clear_object (&np->player);
	g_clear_object (&np->db);

	G_OBJECT_CLASS (rb_now_playing_parent_class)->dispose (object);
}

static void
rb_now_playing_finalize (GObject *object)
{
	RBNowPlaying *np = RB_NOW_PLAYING (object);

	g_free (np->css_class);

	G_OBJECT_CLASS (rb_now_playing_parent_class)->finalize (object);
}

static void
rb_now_playing_class_init (RBNowPlayingClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = rb_now_playing_dispose;
	object_class->finalize = rb_now_playing_finalize;
}

static GtkWidget *
action_button_new (const char *icon, const char *action, const char *tooltip, gboolean toggle)
{
	GtkWidget *button = toggle ? gtk_toggle_button_new () : gtk_button_new ();

	gtk_button_set_icon_name (GTK_BUTTON (button), icon);
	gtk_actionable_set_action_name (GTK_ACTIONABLE (button), action);
	if (toggle) {
		/* same as the player bar: the action toggles, its state checks the button */
		gtk_actionable_set_action_target_value (GTK_ACTIONABLE (button), g_variant_new_boolean (TRUE));
	}
	gtk_widget_set_tooltip_text (button, tooltip);
	gtk_widget_add_css_class (button, "flat");
	gtk_widget_add_css_class (button, "circular");
	gtk_widget_set_valign (button, GTK_ALIGN_CENTER);
	return button;
}

static void
build_controls (RBNowPlaying *np)
{
	GtkWidget *timeline = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 8);
	GtkWidget *buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 14);
	GtkWidget *repeat = gtk_button_new ();

	np->controls = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
	gtk_widget_add_css_class (np->controls, "now-playing-controls");
	gtk_widget_set_visible (np->controls, FALSE);

	np->elapsed_label = gtk_label_new ("0:00");
	gtk_widget_add_css_class (np->elapsed_label, "dim-label");
	gtk_widget_add_css_class (np->elapsed_label, "numeric");
	gtk_box_append (GTK_BOX (timeline), np->elapsed_label);

	np->scale = gtk_scale_new_with_range (GTK_ORIENTATION_HORIZONTAL, 0, 1, 1);
	gtk_scale_set_draw_value (GTK_SCALE (np->scale), FALSE);
	gtk_widget_set_hexpand (np->scale, TRUE);
	gtk_widget_add_css_class (np->scale, "now-playing-progress");
	g_signal_connect (np->scale, "change-value", G_CALLBACK (seek_cb), np);
	gtk_box_append (GTK_BOX (timeline), np->scale);

	np->duration_label = gtk_label_new (NULL);
	gtk_widget_add_css_class (np->duration_label, "dim-label");
	gtk_widget_add_css_class (np->duration_label, "numeric");
	gtk_box_append (GTK_BOX (timeline), np->duration_label);
	gtk_box_append (GTK_BOX (np->controls), timeline);

	gtk_widget_set_halign (buttons, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (buttons), action_button_new ("media-playlist-shuffle-symbolic", "app.play-shuffle", _("Shuffle"), TRUE));
	gtk_box_append (GTK_BOX (buttons), action_button_new ("media-skip-backward-symbolic", "app.play-previous", _("Previous"), FALSE));
	np->play_button = action_button_new ("media-playback-start-symbolic", "app.play", _("Play"), FALSE);
	gtk_widget_remove_css_class (np->play_button, "flat");
	gtk_widget_add_css_class (np->play_button, "now-playing-play");
	gtk_box_append (GTK_BOX (buttons), np->play_button);
	gtk_box_append (GTK_BOX (buttons), action_button_new ("media-skip-forward-symbolic", "app.play-next", _("Next"), FALSE));
	rb_header_setup_repeat_button (GTK_BUTTON (repeat));
	gtk_widget_add_css_class (repeat, "circular");
	gtk_widget_set_valign (repeat, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (buttons), repeat);
	gtk_box_append (GTK_BOX (np->controls), buttons);
}

#ifdef HAVE_LIBADWAITA
static void
compact_applied_cb (AdwBreakpoint *breakpoint, RBNowPlaying *np)
{
	gtk_widget_add_css_class (GTK_WIDGET (np), "compact");
}

static void
compact_unapplied_cb (AdwBreakpoint *breakpoint, RBNowPlaying *np)
{
	gtk_widget_remove_css_class (GTK_WIDGET (np), "compact");
}

static void
setup_compact_layout (RBNowPlaying *np)
{
	GtkWidget *bin = adw_breakpoint_bin_new ();
	AdwBreakpoint *breakpoint;
	GValue value = G_VALUE_INIT;

	gtk_widget_set_size_request (bin, 280, 300);
	gtk_widget_set_vexpand (bin, TRUE);
	adw_breakpoint_bin_set_child (ADW_BREAKPOINT_BIN (bin), np->content);
	gtk_box_append (GTK_BOX (np), bin);

	breakpoint = adw_breakpoint_new (adw_breakpoint_condition_parse ("max-width: 640px"));

	g_value_init (&value, GTK_TYPE_ORIENTATION);
	g_value_set_enum (&value, GTK_ORIENTATION_VERTICAL);
	adw_breakpoint_add_setter (breakpoint, G_OBJECT (np->content), "orientation", &value);
	g_value_unset (&value);

	g_value_init (&value, G_TYPE_INT);
	g_value_set_int (&value, 16);
	adw_breakpoint_add_setter (breakpoint, G_OBJECT (np->content), "spacing", &value);
	g_value_set_int (&value, -1);
	adw_breakpoint_add_setter (breakpoint, G_OBJECT (np->queue), "width-request", &value);
	g_value_unset (&value);

	g_value_init (&value, G_TYPE_BOOLEAN);
	g_value_set_boolean (&value, TRUE);
	adw_breakpoint_add_setter (breakpoint, G_OBJECT (np->controls), "visible", &value);
	g_value_unset (&value);

	g_signal_connect_object (breakpoint, "apply", G_CALLBACK (compact_applied_cb), np, 0);
	g_signal_connect_object (breakpoint, "unapply", G_CALLBACK (compact_unapplied_cb), np, 0);
	adw_breakpoint_bin_add_breakpoint (ADW_BREAKPOINT_BIN (bin), breakpoint);
}
#endif

static void
free_texture (gpointer texture)
{
	if (texture != NULL)
		g_object_unref (texture);
}

static void
rb_now_playing_init (RBNowPlaying *np)
{
	static guint serial = 0;
	GtkWidget *art;
	GtkWidget *frame;
	GtkWidget *overlay;
	GtkWidget *queue;
	GtkWidget *heading;

	np->thumbs = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, free_texture);
	np->css_class = g_strdup_printf ("rb-now-playing-%u", ++serial);

	gtk_orientable_set_orientation (GTK_ORIENTABLE (np), GTK_ORIENTATION_VERTICAL);
	gtk_widget_add_css_class (GTK_WIDGET (np), "now-playing");
	gtk_widget_add_css_class (GTK_WIDGET (np), np->css_class);
	gtk_widget_set_hexpand (GTK_WIDGET (np), TRUE);
	gtk_widget_set_vexpand (GTK_WIDGET (np), TRUE);

	/* artwork and queue side by side; stacked in the compact layout */
	np->content = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 40);
	gtk_widget_set_hexpand (np->content, TRUE);
	gtk_widget_set_vexpand (np->content, TRUE);

	/* artwork column */
	art = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);
	gtk_widget_add_css_class (art, "now-playing-art");
	gtk_widget_set_hexpand (art, TRUE);
	gtk_widget_set_vexpand (art, TRUE);
	gtk_box_append (GTK_BOX (np->content), art);

	frame = gtk_aspect_frame_new (0.5, 0.5, 1.0, FALSE);
	gtk_widget_set_hexpand (frame, TRUE);
	gtk_widget_set_vexpand (frame, TRUE);
	gtk_widget_set_margin_bottom (frame, 18);
	gtk_box_append (GTK_BOX (art), frame);

	overlay = gtk_overlay_new ();
	gtk_widget_add_css_class (overlay, "now-playing-cover");
	gtk_widget_set_overflow (overlay, GTK_OVERFLOW_HIDDEN);
	gtk_widget_set_size_request (overlay, 160, 160);
	gtk_aspect_frame_set_child (GTK_ASPECT_FRAME (frame), overlay);

	np->picture = gtk_picture_new ();
	gtk_picture_set_content_fit (GTK_PICTURE (np->picture), GTK_CONTENT_FIT_COVER);
	gtk_picture_set_can_shrink (GTK_PICTURE (np->picture), TRUE);
	gtk_overlay_set_child (GTK_OVERLAY (overlay), np->picture);

	np->placeholder = gtk_image_new_from_icon_name ("media-optical-cd-audio-symbolic");
	gtk_image_set_pixel_size (GTK_IMAGE (np->placeholder), 96);
	gtk_widget_add_css_class (np->placeholder, "album-cover-placeholder");
	gtk_overlay_add_overlay (GTK_OVERLAY (overlay), np->placeholder);

	np->title = gtk_label_new (_("Not Playing"));
	gtk_widget_add_css_class (np->title, "now-playing-title");
	gtk_label_set_ellipsize (GTK_LABEL (np->title), PANGO_ELLIPSIZE_END);
	gtk_box_append (GTK_BOX (art), np->title);

	np->subtitle = gtk_label_new (NULL);
	gtk_widget_add_css_class (np->subtitle, "now-playing-subtitle");
	gtk_widget_add_css_class (np->subtitle, "dim-label");
	gtk_label_set_ellipsize (GTK_LABEL (np->subtitle), PANGO_ELLIPSIZE_END);
	gtk_box_append (GTK_BOX (art), np->subtitle);

	build_controls (np);
	gtk_box_append (GTK_BOX (art), np->controls);

	/* upcoming tracks column */
	queue = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
	gtk_widget_add_css_class (queue, "now-playing-queue");
	gtk_widget_set_size_request (queue, 340, -1);
	gtk_box_append (GTK_BOX (np->content), queue);
	np->queue = queue;

	heading = gtk_label_new (_("Up Next"));
	gtk_widget_add_css_class (heading, "now-playing-heading");
	gtk_label_set_xalign (GTK_LABEL (heading), 0.0);
	gtk_box_append (GTK_BOX (queue), heading);

	np->source_label = gtk_label_new (NULL);
	gtk_widget_add_css_class (np->source_label, "dim-label");
	gtk_label_set_xalign (GTK_LABEL (np->source_label), 0.0);
	gtk_label_set_ellipsize (GTK_LABEL (np->source_label), PANGO_ELLIPSIZE_END);
	gtk_widget_set_margin_bottom (np->source_label, 10);
	gtk_box_append (GTK_BOX (queue), np->source_label);

	np->list = gtk_list_box_new ();
	gtk_widget_add_css_class (np->list, "now-playing-tracks");
	gtk_list_box_set_selection_mode (GTK_LIST_BOX (np->list), GTK_SELECTION_NONE);
	gtk_list_box_set_activate_on_single_click (GTK_LIST_BOX (np->list), TRUE);
	g_signal_connect (np->list, "row-activated", G_CALLBACK (row_activated_cb), np);

	np->scroll = gtk_scrolled_window_new ();
	gtk_widget_add_css_class (np->scroll, "now-playing-scroll");
	gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (np->scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (np->scroll), np->list);
	gtk_widget_set_vexpand (np->scroll, TRUE);
	gtk_box_append (GTK_BOX (queue), np->scroll);

#ifdef HAVE_LIBADWAITA
	setup_compact_layout (np);
#else
	gtk_box_append (GTK_BOX (np), np->content);
#endif

	np->css = gtk_css_provider_new ();
	gtk_style_context_add_provider_for_display (gdk_display_get_default (),
						    GTK_STYLE_PROVIDER (np->css),
						    GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);

	g_signal_connect (np, "map", G_CALLBACK (map_cb), np);
}

/**
 * rb_now_playing_new:
 * @db: the #RhythmDB instance
 * @player: the #RBShellPlayer instance
 *
 * Creates the "now playing" page.
 *
 * Return value: the new #RBNowPlaying
 */
RBNowPlaying *
rb_now_playing_new (RhythmDB *db, RBShellPlayer *player)
{
	RBNowPlaying *np = g_object_new (RB_TYPE_NOW_PLAYING, NULL);
	RhythmDBEntry *entry;

	np->db = g_object_ref (db);
	np->player = g_object_ref (player);
	np->art_store = rb_ext_db_new ("album-art");
	g_signal_connect_object (np->art_store, "added", G_CALLBACK (art_added_cb), np, 0);
	g_signal_connect_object (player, "playing-song-changed", G_CALLBACK (playing_song_changed_cb), np, 0);
	g_signal_connect_object (player, "playing-changed", G_CALLBACK (playing_changed_cb), np, 0);
	g_signal_connect_object (player, "elapsed-changed", G_CALLBACK (elapsed_changed_cb), np, 0);

	entry = rb_shell_player_get_playing_entry (player);
	set_entry (np, entry);
	if (entry != NULL)
		rhythmdb_entry_unref (entry);

	return np;
}
