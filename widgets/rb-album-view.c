/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 *  Album grid and album detail page for browser sources (GTK 4 only).
 *
 *  The grid groups the entries of a query model by title and album artist.  Activating an album shows a page with its
 *  cover, details and track list.  Playback and browser filtering are left
 *  to the owning source through signals.
 */

#include "config.h"

#include <string.h>
#include <glib/gi18n.h>

#include "rb-album-view.h"
#include "rb-alphabet-grid.h"
#ifdef HAVE_LIBADWAITA
#include <adwaita.h>
#endif
#include "rb-ext-db.h"
#include "rb-util.h"
#include "rb-debug.h"

#define DETAIL_SIZE 240
#define ART_SIZE 400

/* album item */

#define RB_TYPE_ALBUM_ITEM (rb_album_item_get_type ())
G_DECLARE_FINAL_TYPE (RBAlbumItem, rb_album_item, RB, ALBUM_ITEM, GObject)

struct _RBAlbumItem
{
	GObject parent;

	char *key;
	char *album;
	char *artist;
	char *sort_key;
	int year;
	guint n_tracks;
	gulong duration;
	guint rank;
	guint signature;
	RhythmDBEntry *entry;

	GdkTexture *texture;
	GdkRGBA color;
	gboolean has_color;
	gboolean art_requested;
};

enum {
	ITEM_PROP_0,
	ITEM_PROP_TEXTURE,
	ITEM_N_PROPS
};

static GParamSpec *item_props[ITEM_N_PROPS];

G_DEFINE_FINAL_TYPE (RBAlbumItem, rb_album_item, G_TYPE_OBJECT)

static void
rb_album_item_finalize (GObject *object)
{
	RBAlbumItem *item = RB_ALBUM_ITEM (object);

	g_free (item->key);
	g_free (item->album);
	g_free (item->artist);
	g_free (item->sort_key);
	g_clear_pointer (&item->entry, rhythmdb_entry_unref);
	g_clear_object (&item->texture);

	G_OBJECT_CLASS (rb_album_item_parent_class)->finalize (object);
}

static void
rb_album_item_get_property (GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
	RBAlbumItem *item = RB_ALBUM_ITEM (object);

	switch (prop_id) {
	case ITEM_PROP_TEXTURE:
		g_value_set_object (value, item->texture);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
rb_album_item_class_init (RBAlbumItemClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = rb_album_item_finalize;
	object_class->get_property = rb_album_item_get_property;

	item_props[ITEM_PROP_TEXTURE] =
		g_param_spec_object ("texture", NULL, NULL, GDK_TYPE_TEXTURE,
				     G_PARAM_READABLE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
	g_object_class_install_properties (object_class, ITEM_N_PROPS, item_props);
}

static void
rb_album_item_init (RBAlbumItem *item)
{
}

static const char *
album_artist (RhythmDBEntry *entry)
{
	const char *artist = rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ALBUM_ARTIST);

	if (artist == NULL || artist[0] == '\0' || g_strcmp0 (artist, _("Unknown")) == 0)
		artist = rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ARTIST);
	return artist ? artist : "";
}

static guint
album_item_signature (RBAlbumItem *item)
{
	return (item->n_tracks * 31) ^ (guint) (item->duration * 17) ^ (item->year * 7);
}

static GdkTexture *
texture_from_pixbuf (GdkPixbuf *pixbuf)
{
	GBytes *bytes;
	GdkTexture *texture;

	bytes = gdk_pixbuf_read_pixel_bytes (pixbuf);
	texture = gdk_memory_texture_new (gdk_pixbuf_get_width (pixbuf),
					  gdk_pixbuf_get_height (pixbuf),
					  gdk_pixbuf_get_has_alpha (pixbuf) ? GDK_MEMORY_R8G8B8A8 : GDK_MEMORY_R8G8B8,
					  bytes,
					  gdk_pixbuf_get_rowstride (pixbuf));
	g_bytes_unref (bytes);
	return texture;
}

/* crops the art to a centered square and scales it to exactly size x size,
 * so covers always fill their frame whatever the source dimensions.
 */
static GdkPixbuf *
scale_art (GdkPixbuf *pixbuf, int size)
{
	int width = gdk_pixbuf_get_width (pixbuf);
	int height = gdk_pixbuf_get_height (pixbuf);
	int side = MIN (width, height);
	GdkPixbuf *square;
	GdkPixbuf *scaled;

	if (side <= 0)
		return NULL;

	square = gdk_pixbuf_new_subpixbuf (pixbuf, (width - side) / 2, (height - side) / 2, side, side);
	if (side == size)
		return square;

	scaled = gdk_pixbuf_scale_simple (square, size, size, GDK_INTERP_BILINEAR);
	g_object_unref (square);
	return scaled;
}

static void
compute_color (GdkPixbuf *pixbuf, GdkRGBA *color)
{
	const guint8 *pixels = gdk_pixbuf_read_pixels (pixbuf);
	int width = gdk_pixbuf_get_width (pixbuf);
	int height = gdk_pixbuf_get_height (pixbuf);
	int rowstride = gdk_pixbuf_get_rowstride (pixbuf);
	int channels = gdk_pixbuf_get_n_channels (pixbuf);
	int step = MAX (1, MIN (width, height) / 32);
	guint64 r = 0, g = 0, b = 0, n = 0;
	int x, y;

	for (y = 0; y < height; y += step) {
		const guint8 *row = pixels + y * rowstride;
		for (x = 0; x < width; x += step) {
			const guint8 *p = row + x * channels;
			r += p[0];
			g += p[1];
			b += p[2];
			n++;
		}
	}

	if (n == 0)
		n = 1;
	color->red = r / (double) n / 255.0;
	color->green = g / (double) n / 255.0;
	color->blue = b / (double) n / 255.0;
	color->alpha = 1.0;
}

/**
 * rb_album_art_load:
 * @filename: (nullable): the art file, as returned by #RBExtDB
 * @data: (nullable): the art data, as returned by #RBExtDB
 * @size: the largest width or height to load
 * @color: (out) (optional): the average color of the art
 *
 * Loads album art as a texture no larger than @size.
 *
 * Return value: (transfer full) (nullable): the texture, or %NULL
 */
GdkTexture *
rb_album_art_load (const char *filename, GValue *data, int size, GdkRGBA *color)
{
	GdkPixbuf *scaled = NULL;
	GdkTexture *texture;

	if (data != NULL && G_VALUE_HOLDS (data, GDK_TYPE_PIXBUF) && g_value_get_object (data) != NULL) {
		scaled = scale_art (GDK_PIXBUF (g_value_get_object (data)), size);
	} else if (filename != NULL) {
		GdkPixbuf *loaded = gdk_pixbuf_new_from_file (filename, NULL);

		if (loaded != NULL) {
			scaled = scale_art (loaded, size);
			g_object_unref (loaded);
		}
	}

	if (scaled == NULL)
		return NULL;

	texture = texture_from_pixbuf (scaled);
	if (color != NULL)
		compute_color (scaled, color);
	g_object_unref (scaled);
	return texture;
}

static void
album_item_set_art (RBAlbumItem *item, const char *filename, GValue *data)
{
	GdkTexture *texture = rb_album_art_load (filename, data, ART_SIZE, &item->color);

	if (texture == NULL && item->texture == NULL)
		return;

	g_clear_object (&item->texture);
	item->texture = texture;
	item->has_color = (texture != NULL);

	g_object_notify_by_pspec (G_OBJECT (item), item_props[ITEM_PROP_TEXTURE]);
}

static void
art_request_cb (RBExtDBKey *key, RBExtDBKey *store_key, const char *filename, GValue *data, RBAlbumItem *item)
{
	album_item_set_art (item, filename, data);
}

/* cover widget: an image clipped to rounded corners, with a placeholder icon */

/**
 * rb_album_cover_new:
 * @size: the width and height of the cover
 *
 * Creates a square, rounded album cover with a placeholder icon.
 *
 * Return value: (transfer floating): the cover widget
 */
GtkWidget *
rb_album_cover_new (int size)
{
	GtkWidget *frame = gtk_overlay_new ();
	GtkWidget *image = gtk_image_new ();
	GtkWidget *icon = gtk_image_new_from_icon_name ("media-optical-cd-audio-symbolic");

	gtk_widget_add_css_class (frame, "album-cover");
	gtk_widget_set_overflow (frame, GTK_OVERFLOW_HIDDEN);
	gtk_widget_set_halign (frame, GTK_ALIGN_CENTER);
	gtk_widget_set_valign (frame, GTK_ALIGN_START);

	/* a size of 0 leaves the size to CSS (min-width/min-height and -gtk-icon-size) */
	if (size > 0) {
		gtk_widget_set_size_request (frame, size, size);
		gtk_image_set_pixel_size (GTK_IMAGE (image), size);
		gtk_image_set_pixel_size (GTK_IMAGE (icon), size / 3);
	}
	gtk_widget_add_css_class (image, "album-cover-art");
	gtk_overlay_set_child (GTK_OVERLAY (frame), image);

	gtk_widget_add_css_class (icon, "album-cover-placeholder");
	gtk_widget_set_halign (icon, GTK_ALIGN_CENTER);
	gtk_widget_set_valign (icon, GTK_ALIGN_CENTER);
	gtk_overlay_add_overlay (GTK_OVERLAY (frame), icon);

	g_object_set_data (G_OBJECT (frame), "rb-cover-image", image);
	g_object_set_data (G_OBJECT (frame), "rb-cover-icon", icon);
	return frame;
}

/**
 * rb_album_cover_set_texture:
 * @cover: a cover from rb_album_cover_new()
 * @texture: (nullable): the art to show, or %NULL for the placeholder
 */
void
rb_album_cover_set_texture (GtkWidget *cover, GdkTexture *texture)
{
	GtkWidget *image = g_object_get_data (G_OBJECT (cover), "rb-cover-image");
	GtkWidget *icon = g_object_get_data (G_OBJECT (cover), "rb-cover-icon");

	if (texture != NULL)
		gtk_image_set_from_paintable (GTK_IMAGE (image), GDK_PAINTABLE (texture));
	else
		gtk_image_clear (GTK_IMAGE (image));
	gtk_widget_set_visible (icon, texture == NULL);
}

/* album view */

struct _RBAlbumView
{
	GtkBox parent;

	RhythmDB *db;
	RBShellPlayer *player;
	RBExtDB *art_store;

	RhythmDBQueryModel *model;
	gulong model_handlers[3];
	RhythmDBQueryModel *base_model;
	gulong base_model_handlers[3];
	GtkDropDown *facet_values;
	GtkToggleButton *artist_tab;
	GtkToggleButton *genre_tab;
	RhythmDBPropType facet;
	char *facet_value;
	gboolean updating_facet;
	guint rebuild_id;
	gboolean dirty;

	GListStore *albums;
	GHashTable *items;

	GtkWidget *stack;
	GtkWidget *grid;
	GtkWidget *empty;

	GtkWidget *detail;
	GtkWidget *detail_cover;
	GtkWidget *detail_title;
	GtkWidget *detail_artist;
	GtkWidget *detail_meta;
	GtkWidget *detail_count;
	GtkWidget *play_button;
	GtkWidget *add_button;
	GMenuModel *track_menu;
	RhythmDBEntry *menu_entry;
	GtkWidget *tracks;
	GtkWidget *tracks_scroll;
	GtkWidget *body;
	GtkWidget *info_scroll;
	GtkWidget *page_scroll;

	GtkCssProvider *css;
	char *css_class;

	char *album;
	RBAlbumItem *current;
	gulong current_handler;
};

enum {
	ALBUM_ACTIVATED,
	BACK,
	ENTRY_ACTIVATED,
	LAST_SIGNAL
};

static guint signals[LAST_SIGNAL];

G_DEFINE_FINAL_TYPE (RBAlbumView, rb_album_view, GTK_TYPE_BOX)

static void rebuild_albums (RBAlbumView *view, gboolean update_facets);
static void update_detail (RBAlbumView *view);

static void
request_art (RBAlbumView *view, RBAlbumItem *item)
{
	RBExtDBKey *key;

	if (item->art_requested || item->entry == NULL)
		return;

	item->art_requested = TRUE;
	key = rhythmdb_entry_create_ext_db_key (item->entry, RHYTHMDB_PROP_ALBUM);
	rb_ext_db_request (view->art_store,
			   key,
			   (RBExtDBRequestCallback) art_request_cb,
			   g_object_ref (item),
			   g_object_unref);
	rb_ext_db_key_free (key);
}

static void
art_added_cb (RBExtDB *store, RBExtDBKey *key, const char *filename, GValue *data, RBAlbumView *view)
{
	GHashTableIter iter;
	RBAlbumItem *item;

	g_hash_table_iter_init (&iter, view->items);
	while (g_hash_table_iter_next (&iter, NULL, (gpointer *) &item)) {
		if (item->art_requested &&
		    item->entry != NULL &&
		    rhythmdb_entry_matches_ext_db_key (view->db, item->entry, key)) {
			album_item_set_art (item, filename, data);
		}
	}
}

/* grid tiles */

static void
tile_texture_cb (RBAlbumItem *item, GParamSpec *pspec, GtkWidget *cover)
{
	rb_album_cover_set_texture (cover, item->texture);
}

GtkWidget *
rb_album_tile_new (const char *icon_name)
{
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
	/* sized by CSS, so the compact layout can use smaller tiles */
	GtkWidget *cover = rb_album_cover_new (0);
	GtkWidget *title = gtk_label_new (NULL);
	GtkWidget *subtitle = gtk_label_new (NULL);

	gtk_widget_add_css_class (box, "album-tile");
	gtk_widget_add_css_class (cover, "album-tile-cover");
	if (icon_name != NULL)
		rb_album_cover_set_icon (cover, icon_name);
	gtk_widget_set_halign (box, GTK_ALIGN_CENTER);
	gtk_widget_set_valign (box, GTK_ALIGN_START);
	gtk_widget_set_margin_bottom (cover, 6);
	gtk_box_append (GTK_BOX (box), cover);

	gtk_widget_add_css_class (title, "album-tile-title");
	gtk_label_set_xalign (GTK_LABEL (title), 0.0);
	gtk_label_set_ellipsize (GTK_LABEL (title), PANGO_ELLIPSIZE_END);
	gtk_label_set_max_width_chars (GTK_LABEL (title), 1);
	gtk_box_append (GTK_BOX (box), title);

	gtk_widget_add_css_class (subtitle, "album-tile-subtitle");
	gtk_widget_add_css_class (subtitle, "dim-label");
	gtk_label_set_xalign (GTK_LABEL (subtitle), 0.0);
	gtk_label_set_ellipsize (GTK_LABEL (subtitle), PANGO_ELLIPSIZE_END);
	gtk_label_set_max_width_chars (GTK_LABEL (subtitle), 1);
	gtk_box_append (GTK_BOX (box), subtitle);

	g_object_set_data (G_OBJECT (box), "rb-tile-cover", cover);
	g_object_set_data (G_OBJECT (box), "rb-tile-title", title);
	g_object_set_data (G_OBJECT (box), "rb-tile-subtitle", subtitle);
	return box;
}

void
rb_album_cover_set_icon (GtkWidget *cover, const char *icon_name)
{
	GtkImage *image = g_object_get_data (G_OBJECT (cover), "rb-cover-icon");

	gtk_image_set_from_icon_name (image, icon_name);
}

GtkWidget *
rb_album_tile_get_cover (GtkWidget *tile)
{
	return g_object_get_data (G_OBJECT (tile), "rb-tile-cover");
}

void
rb_album_tile_set_info (GtkWidget *tile, const char *title, const char *subtitle)
{
	GtkLabel *title_label = g_object_get_data (G_OBJECT (tile), "rb-tile-title");
	GtkLabel *subtitle_label = g_object_get_data (G_OBJECT (tile), "rb-tile-subtitle");
	char *tooltip = g_strdup_printf ("%s\n%s", title, subtitle);

	gtk_label_set_text (title_label, title);
	gtk_label_set_text (subtitle_label, subtitle);
	gtk_widget_set_tooltip_text (tile, tooltip);
	g_free (tooltip);
}

static const char *
album_tile_title (GObject *item)
{
	return RB_ALBUM_ITEM (item)->album;
}

static GtkWidget *
create_album_tile (GObject *object, gpointer data)
{
	RBAlbumView *view = data;
	RBAlbumItem *item = RB_ALBUM_ITEM (object);
	GtkWidget *tile = rb_album_tile_new (NULL);
	GtkWidget *cover = rb_album_tile_get_cover (tile);
	char *subtitle;

	if (item->year > 0)
		subtitle = g_strdup_printf ("%s • %d", item->artist, item->year);
	else
		subtitle = g_strdup (item->artist);
	rb_album_tile_set_info (tile, item->album, subtitle);
	g_free (subtitle);

	rb_album_cover_set_texture (cover, item->texture);
	g_signal_connect_object (item, "notify::texture", G_CALLBACK (tile_texture_cb), cover, 0);
	request_art (view, item);
	return tile;
}

static void
grid_activate_cb (RBAlphabetGrid *grid, GObject *object, RBAlbumView *view)
{
	RBAlbumItem *item = RB_ALBUM_ITEM (object);

	g_signal_emit (view, signals[ALBUM_ACTIVATED], 0, item->key);
}

/* building the album list */

static void
add_entry (RBAlbumView *view, GHashTable *found, GPtrArray *list, RhythmDBEntry *entry)
{
	const char *album = rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ALBUM);
	const char *artist = album_artist (entry);
	RBAlbumItem *item;
	char *key;
	gulong date;
	guint rank;

	if (album == NULL)
		return;

	key = g_strdup_printf ("%" G_GSIZE_FORMAT ":%s%s", strlen (album), album, artist);
	item = g_hash_table_lookup (found, key);
	if (item == NULL) {
		item = g_hash_table_lookup (view->items, key);
		if (item == NULL) {
			item = g_object_new (RB_TYPE_ALBUM_ITEM, NULL);
			item->key = g_steal_pointer (&key);
			item->album = g_strdup (album);
			item->artist = g_strdup (artist);
			g_hash_table_insert (view->items, item->key, item);
		}

		item->signature = album_item_signature (item);
		item->year = 0;
		item->n_tracks = 0;
		item->duration = 0;
		item->rank = G_MAXUINT;

		g_hash_table_insert (found, item->key, item);
		g_ptr_array_add (list, item);
	}
	g_free (key);

	item->n_tracks++;
	item->duration += rhythmdb_entry_get_ulong (entry, RHYTHMDB_PROP_DURATION);

	date = rhythmdb_entry_get_ulong (entry, RHYTHMDB_PROP_DATE);
	if (date > 0 && g_date_valid_julian (date)) {
		GDate d;
		g_date_clear (&d, 1);
		g_date_set_julian (&d, date);
		item->year = MAX (item->year, g_date_get_year (&d));
	}

	rank = rhythmdb_entry_get_ulong (entry, RHYTHMDB_PROP_DISC_NUMBER) * 1000 +
	       MIN (rhythmdb_entry_get_ulong (entry, RHYTHMDB_PROP_TRACK_NUMBER), 999);
	if (rank < item->rank || item->entry == NULL) {
		item->rank = rank;
		if (item->entry != entry) {
			g_clear_pointer (&item->entry, rhythmdb_entry_unref);
			item->entry = rhythmdb_entry_ref (entry);
		}
	}
}

static int
compare_items (gconstpointer a, gconstpointer b)
{
	const RBAlbumItem *ia = *(RBAlbumItem * const *) a;
	const RBAlbumItem *ib = *(RBAlbumItem * const *) b;

	return strcmp (ia->sort_key, ib->sort_key);
}

static gint
compare_facet_values (gconstpointer a, gconstpointer b)
{
	return g_utf8_collate (a, b);
}

static void
update_facet_values (RBAlbumView *view, GHashTable *values)
{
	GtkStringList *model;
	GList *labels, *l;
	guint index = 1;
	guint selected = 0;

	model = gtk_string_list_new (NULL);
	gtk_string_list_append (model, _("All"));
	labels = g_list_sort (g_hash_table_get_keys (values), compare_facet_values);
	for (l = labels; l != NULL; l = l->next) {
		gtk_string_list_append (model, l->data);
		if (g_strcmp0 (view->facet_value, l->data) == 0)
			selected = index;
		index++;
	}
	g_list_free (labels);

	if (selected == 0)
		g_clear_pointer (&view->facet_value, g_free);
	view->updating_facet = TRUE;
	gtk_drop_down_set_model (view->facet_values, G_LIST_MODEL (model));
	gtk_drop_down_set_selected (view->facet_values, selected);
	view->updating_facet = FALSE;
	g_object_unref (model);
}

static void
rebuild_albums (RBAlbumView *view, gboolean update_facets)
{
	GHashTable *found;
	GHashTable *values = NULL;
	GPtrArray *list;
	GtkTreeIter iter;
	guint n_items;
	guint i;
	gboolean same;
	gboolean changed = FALSE;

	view->dirty = FALSE;
	found = g_hash_table_new (g_str_hash, g_str_equal);
	list = g_ptr_array_new ();

	if (view->facet != 0 && update_facets) {
		values = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
		if (view->model != NULL &&
		    gtk_tree_model_get_iter_first (GTK_TREE_MODEL (view->model), &iter)) {
			do {
				RhythmDBEntry *entry = rhythmdb_query_model_iter_to_entry (view->model, &iter);
				const char *value = rhythmdb_entry_get_string (entry, view->facet);

				if (value != NULL && value[0] != '\0' && !g_hash_table_contains (values, value))
					g_hash_table_add (values, g_strdup (value));
				rhythmdb_entry_unref (entry);
			} while (gtk_tree_model_iter_next (GTK_TREE_MODEL (view->model), &iter));
		}
		update_facet_values (view, values);
		g_hash_table_unref (values);
	}

	if (view->model != NULL &&
	    gtk_tree_model_get_iter_first (GTK_TREE_MODEL (view->model), &iter)) {
		do {
			RhythmDBEntry *entry = rhythmdb_query_model_iter_to_entry (view->model, &iter);
			if (view->facet_value == NULL ||
			    g_strcmp0 (view->facet_value, rhythmdb_entry_get_string (entry, view->facet)) == 0)
				add_entry (view, found, list, entry);
			rhythmdb_entry_unref (entry);
		} while (gtk_tree_model_iter_next (GTK_TREE_MODEL (view->model), &iter));
	}

	for (i = 0; i < list->len; i++) {
		RBAlbumItem *item = g_ptr_array_index (list, i);
		char *key;

		key = g_strdup_printf ("%s\001%s", item->artist, item->album);
		g_free (item->sort_key);
		item->sort_key = g_utf8_collate_key (key, -1);
		g_free (key);

		if (item->signature != album_item_signature (item))
			changed = TRUE;
	}
	g_ptr_array_sort (list, compare_items);

	n_items = g_list_model_get_n_items (G_LIST_MODEL (view->albums));
	same = (n_items == list->len);
	for (i = 0; same && i < n_items; i++) {
		RBAlbumItem *item = g_list_model_get_item (G_LIST_MODEL (view->albums), i);
		same = (item == g_ptr_array_index (list, i));
		g_object_unref (item);
	}

	if (!same) {
		g_list_store_splice (view->albums, 0, n_items, list->pdata, list->len);
	} else if (changed) {
		g_list_model_items_changed (G_LIST_MODEL (view->albums), 0, n_items, n_items);
	}

	gtk_widget_set_visible (view->empty, list->len == 0);

	g_ptr_array_unref (list);
	g_hash_table_unref (found);

	if (view->album != NULL)
		update_detail (view);
}

static gboolean
rebuild_timeout_cb (RBAlbumView *view)
{
	view->rebuild_id = 0;
	rebuild_albums (view, TRUE);
	return G_SOURCE_REMOVE;
}

static void
schedule_rebuild (RBAlbumView *view)
{
	if (!gtk_widget_get_mapped (GTK_WIDGET (view))) {
		view->dirty = TRUE;
		return;
	}

	if (view->rebuild_id == 0)
		view->rebuild_id = g_timeout_add (200, (GSourceFunc) rebuild_timeout_cb, view);
}

static void
row_inserted_cb (GtkTreeModel *model, GtkTreePath *path, GtkTreeIter *iter, RBAlbumView *view)
{
	schedule_rebuild (view);
}

static void
row_deleted_cb (GtkTreeModel *model, GtkTreePath *path, RBAlbumView *view)
{
	schedule_rebuild (view);
}

static void
view_map_cb (GtkWidget *widget, RBAlbumView *view)
{
	if (view->dirty)
		rebuild_albums (view, TRUE);
}

/* album page */

static gboolean
entry_is_in_album (RBAlbumView *view, RhythmDBEntry *entry)
{
	return entry != NULL && view->current != NULL &&
		g_strcmp0 (rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ALBUM), view->current->album) == 0 &&
		g_strcmp0 (album_artist (entry), view->current->artist) == 0;
}

static void
update_playing (RBAlbumView *view)
{
	RhythmDBEntry *playing_entry;
	gboolean playing = FALSE;
	GtkWidget *row;

	playing_entry = rb_shell_player_get_playing_entry (view->player);
	rb_shell_player_get_playing (view->player, &playing, NULL);

	for (row = gtk_widget_get_first_child (view->tracks); row != NULL; row = gtk_widget_get_next_sibling (row)) {
		RhythmDBEntry *entry = g_object_get_data (G_OBJECT (row), "rb-entry");
		GtkWidget *stack = g_object_get_data (G_OBJECT (row), "rb-number-stack");
		GtkWidget *icon = g_object_get_data (G_OBJECT (row), "rb-playing-icon");

		if (entry == NULL || stack == NULL)
			continue;

		if (entry == playing_entry) {
			gtk_widget_add_css_class (row, "playing");
			gtk_image_set_from_icon_name (GTK_IMAGE (icon),
						      playing ? "audio-volume-high-symbolic" : "media-playback-pause-symbolic");
			gtk_stack_set_visible_child_name (GTK_STACK (stack), "playing");
		} else {
			gtk_widget_remove_css_class (row, "playing");
			gtk_stack_set_visible_child_name (GTK_STACK (stack), "number");
		}
	}

	if (playing && entry_is_in_album (view, playing_entry)) {
		gtk_button_set_icon_name (GTK_BUTTON (view->play_button), "media-playback-pause-symbolic");
		gtk_widget_set_tooltip_text (view->play_button, _("Pause"));
	} else {
		gtk_button_set_icon_name (GTK_BUTTON (view->play_button), "media-playback-start-symbolic");
		gtk_widget_set_tooltip_text (view->play_button, _("Play"));
	}

	if (playing_entry != NULL)
		rhythmdb_entry_unref (playing_entry);
}

static void
playing_song_changed_cb (RBShellPlayer *player, RhythmDBEntry *entry, RBAlbumView *view)
{
	if (view->album != NULL)
		update_playing (view);
}

static void
playing_changed_cb (RBShellPlayer *player, gboolean playing, RBAlbumView *view)
{
	if (view->album != NULL)
		update_playing (view);
}

static void
track_menu_toggled_cb (GtkMenuButton *button, GParamSpec *pspec, RBAlbumView *view)
{
	RhythmDBEntry *entry = g_object_get_data (G_OBJECT (button), "rb-entry");

	/* the menu acts on the track it was opened from */
	if (gtk_menu_button_get_active (button)) {
		g_clear_pointer (&view->menu_entry, rhythmdb_entry_unref);
		view->menu_entry = rhythmdb_entry_ref (entry);
	}
}

static void
album_menu_toggled_cb (GtkMenuButton *button, GParamSpec *pspec, RBAlbumView *view)
{
	/* the header menu acts on the whole album */
	if (gtk_menu_button_get_active (button))
		g_clear_pointer (&view->menu_entry, rhythmdb_entry_unref);
}

static void
popup_track_menu (GtkGesture *gesture)
{
	GtkWidget *row = gtk_event_controller_get_widget (GTK_EVENT_CONTROLLER (gesture));
	GtkWidget *button = g_object_get_data (G_OBJECT (row), "rb-menu-button");

	gtk_gesture_set_state (gesture, GTK_EVENT_SEQUENCE_CLAIMED);
	if (button != NULL)
		gtk_menu_button_popup (GTK_MENU_BUTTON (button));
}

static void
track_row_right_click_cb (GtkGestureClick *gesture, int n_press, double x, double y, gpointer data)
{
	popup_track_menu (GTK_GESTURE (gesture));
}

static void
track_row_long_press_cb (GtkGestureLongPress *gesture, double x, double y, gpointer data)
{
	popup_track_menu (GTK_GESTURE (gesture));
}

static GtkWidget *
track_row_new (RBAlbumView *view, RhythmDBEntry *entry, guint position)
{
	GtkWidget *row = gtk_list_box_row_new ();
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 14);
	GtkWidget *stack = gtk_stack_new ();
	GtkWidget *number;
	GtkWidget *icon;
	GtkWidget *text = gtk_box_new (GTK_ORIENTATION_VERTICAL, 2);
	GtkWidget *title;
	GtkWidget *subtitle;
	GtkWidget *duration;
	gulong track_number = rhythmdb_entry_get_ulong (entry, RHYTHMDB_PROP_TRACK_NUMBER);
	gulong play_count = rhythmdb_entry_get_ulong (entry, RHYTHMDB_PROP_PLAY_COUNT);
	char *str;

	gtk_widget_add_css_class (row, "album-track");

	str = g_strdup_printf ("%lu", track_number > 0 ? track_number : (gulong) position);
	number = gtk_label_new (str);
	g_free (str);
	gtk_widget_add_css_class (number, "dim-label");
	gtk_widget_add_css_class (number, "numeric");
	icon = gtk_image_new_from_icon_name ("audio-volume-high-symbolic");
	gtk_stack_add_named (GTK_STACK (stack), number, "number");
	gtk_stack_add_named (GTK_STACK (stack), icon, "playing");
	gtk_widget_set_size_request (stack, 28, -1);
	gtk_widget_set_valign (stack, GTK_ALIGN_CENTER);
	gtk_box_append (GTK_BOX (box), stack);

	title = gtk_label_new (rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_TITLE));
	gtk_widget_add_css_class (title, "album-track-title");
	gtk_label_set_xalign (GTK_LABEL (title), 0.0);
	gtk_label_set_ellipsize (GTK_LABEL (title), PANGO_ELLIPSIZE_END);
	gtk_box_append (GTK_BOX (text), title);

	if (play_count > 0) {
		char *played = g_strdup_printf (ngettext ("Played %lu time", "Played %lu times", play_count), play_count);
		str = g_strdup_printf ("%s • %s", rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ARTIST), played);
		g_free (played);
	} else {
		str = g_strdup (rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_ARTIST));
	}
	subtitle = gtk_label_new (str);
	g_free (str);
	gtk_widget_add_css_class (subtitle, "dim-label");
	gtk_widget_add_css_class (subtitle, "album-track-subtitle");
	gtk_label_set_xalign (GTK_LABEL (subtitle), 0.0);
	gtk_label_set_ellipsize (GTK_LABEL (subtitle), PANGO_ELLIPSIZE_END);
	gtk_box_append (GTK_BOX (text), subtitle);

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

	if (view->track_menu != NULL) {
		GtkWidget *menu = gtk_menu_button_new ();
		GtkGesture *gesture;

		gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (menu), "view-more-symbolic");
		gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (menu), view->track_menu);
		gtk_menu_button_set_has_frame (GTK_MENU_BUTTON (menu), FALSE);
		gtk_widget_add_css_class (menu, "album-track-menu");
		gtk_widget_set_valign (menu, GTK_ALIGN_CENTER);
		gtk_widget_set_tooltip_text (menu, _("More options"));
		g_object_set_data (G_OBJECT (menu), "rb-entry", entry);
		g_signal_connect (menu, "notify::active", G_CALLBACK (track_menu_toggled_cb), view);
		gtk_box_append (GTK_BOX (box), menu);
		g_object_set_data (G_OBJECT (row), "rb-menu-button", menu);

		/* right click, or a long press on touch screens, opens the same menu */
		gesture = gtk_gesture_click_new ();
		gtk_gesture_single_set_button (GTK_GESTURE_SINGLE (gesture), GDK_BUTTON_SECONDARY);
		g_signal_connect (gesture, "pressed", G_CALLBACK (track_row_right_click_cb), NULL);
		gtk_widget_add_controller (row, GTK_EVENT_CONTROLLER (gesture));
		gesture = gtk_gesture_long_press_new ();
		gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (gesture), TRUE);
		g_signal_connect (gesture, "pressed", G_CALLBACK (track_row_long_press_cb), NULL);
		gtk_widget_add_controller (row, GTK_EVENT_CONTROLLER (gesture));
	}

	gtk_list_box_row_set_child (GTK_LIST_BOX_ROW (row), box);
	g_object_set_data_full (G_OBJECT (row), "rb-entry", rhythmdb_entry_ref (entry),
				(GDestroyNotify) rhythmdb_entry_unref);
	g_object_set_data (G_OBJECT (row), "rb-number-stack", stack);
	g_object_set_data (G_OBJECT (row), "rb-playing-icon", icon);
	return row;
}

static int
compare_tracks (gconstpointer a, gconstpointer b)
{
	RhythmDBEntry *ea = *(RhythmDBEntry * const *) a;
	RhythmDBEntry *eb = *(RhythmDBEntry * const *) b;
	gulong va, vb;

	va = rhythmdb_entry_get_ulong (ea, RHYTHMDB_PROP_DISC_NUMBER);
	vb = rhythmdb_entry_get_ulong (eb, RHYTHMDB_PROP_DISC_NUMBER);
	if (va != vb)
		return va < vb ? -1 : 1;

	va = rhythmdb_entry_get_ulong (ea, RHYTHMDB_PROP_TRACK_NUMBER);
	vb = rhythmdb_entry_get_ulong (eb, RHYTHMDB_PROP_TRACK_NUMBER);
	if (va != vb)
		return va < vb ? -1 : 1;

	return g_utf8_collate (rhythmdb_entry_get_string (ea, RHYTHMDB_PROP_TITLE),
			       rhythmdb_entry_get_string (eb, RHYTHMDB_PROP_TITLE));
}

static void
clear_tracks (RBAlbumView *view)
{
	GtkWidget *row;

	while ((row = gtk_widget_get_first_child (view->tracks)) != NULL)
		gtk_list_box_remove (GTK_LIST_BOX (view->tracks), row);
}

static void
rebuild_tracks (RBAlbumView *view)
{
	GPtrArray *entries = g_ptr_array_new_with_free_func ((GDestroyNotify) rhythmdb_entry_unref);
	RhythmDBQueryModel *model = view->base_model ? view->base_model : view->model;
	GtkTreeIter iter;
	gulong duration = 0;
	char *count;
	guint i;

	clear_tracks (view);

	if (model != NULL && gtk_tree_model_get_iter_first (GTK_TREE_MODEL (model), &iter)) {
		do {
			RhythmDBEntry *entry = rhythmdb_query_model_iter_to_entry (model, &iter);
			if (entry_is_in_album (view, entry))
				g_ptr_array_add (entries, entry);
			else
				rhythmdb_entry_unref (entry);
		} while (gtk_tree_model_iter_next (GTK_TREE_MODEL (model), &iter));
	}

	g_ptr_array_sort (entries, compare_tracks);
	for (i = 0; i < entries->len; i++) {
		RhythmDBEntry *entry = g_ptr_array_index (entries, i);

		gtk_list_box_append (GTK_LIST_BOX (view->tracks), track_row_new (view, entry, i + 1));
		duration += rhythmdb_entry_get_ulong (entry, RHYTHMDB_PROP_DURATION);
	}
	count = rhythmdb_compute_status_normal (entries->len, duration, 0, "%d song", "%d songs");
	gtk_label_set_text (GTK_LABEL (view->detail_count), count);
	gtk_widget_set_sensitive (view->play_button, entries->len > 0);
	gtk_widget_set_sensitive (view->add_button, entries->len > 0);
	g_free (count);
	g_ptr_array_unref (entries);

	update_playing (view);
}

static void
update_colors (RBAlbumView *view)
{
	char *css;

	if (view->current != NULL && view->current->has_color) {
		int r = (int) (view->current->color.red * 255);
		int g = (int) (view->current->color.green * 255);
		int b = (int) (view->current->color.blue * 255);

		css = g_strdup_printf (".%s { background-image: linear-gradient(to bottom, rgba(%d,%d,%d,0.42), rgba(%d,%d,%d,0.10) 360px, transparent 640px); }",
				       view->css_class, r, g, b, r, g, b);
	} else {
		css = g_strdup ("");
	}
	gtk_css_provider_load_from_string (view->css, css);
	g_free (css);
}

static void
detail_texture_cb (RBAlbumItem *item, GParamSpec *pspec, RBAlbumView *view)
{
	rb_album_cover_set_texture (view->detail_cover, item->texture);
	update_colors (view);
}

static void
set_current_item (RBAlbumView *view, RBAlbumItem *item)
{
	if (view->current == item)
		return;

	if (view->current != NULL) {
		g_signal_handler_disconnect (view->current, view->current_handler);
		view->current_handler = 0;
		g_clear_object (&view->current);
	}

	if (item != NULL) {
		view->current = g_object_ref (item);
		view->current_handler = g_signal_connect (item, "notify::texture",
							  G_CALLBACK (detail_texture_cb), view);
		request_art (view, item);
	}
}

static void
update_detail (RBAlbumView *view)
{
	RBAlbumItem *item = g_hash_table_lookup (view->items, view->album);
	char *str;

	set_current_item (view, item);

	gtk_label_set_text (GTK_LABEL (view->detail_title), item ? item->album : "");
	gtk_label_set_text (GTK_LABEL (view->detail_artist), item ? item->artist : "");

	if (item != NULL && item->year > 0)
		str = g_strdup_printf ("%s • %d", _("Album"), item->year);
	else
		str = g_strdup (_("Album"));
	gtk_label_set_text (GTK_LABEL (view->detail_meta), str);
	g_free (str);


	rb_album_cover_set_texture (view->detail_cover, item ? item->texture : NULL);
	update_colors (view);
	rebuild_tracks (view);
}

static void
back_clicked_cb (GtkButton *button, RBAlbumView *view)
{
	g_signal_emit (view, signals[BACK], 0);
}

static void
play_clicked_cb (GtkButton *button, RBAlbumView *view)
{
	RhythmDBEntry *playing_entry = rb_shell_player_get_playing_entry (view->player);
	GtkListBoxRow *row;

	if (entry_is_in_album (view, playing_entry)) {
		rb_shell_player_playpause (view->player, NULL);
	} else {
		row = gtk_list_box_get_row_at_index (GTK_LIST_BOX (view->tracks), 0);
		if (row != NULL)
			g_signal_emit (view, signals[ENTRY_ACTIVATED], 0, g_object_get_data (G_OBJECT (row), "rb-entry"));
	}

	if (playing_entry != NULL)
		rhythmdb_entry_unref (playing_entry);
}

static void
track_activated_cb (GtkListBox *box, GtkListBoxRow *row, RBAlbumView *view)
{
	RhythmDBEntry *entry = g_object_get_data (G_OBJECT (row), "rb-entry");
	RhythmDBEntry *playing_entry = rb_shell_player_get_playing_entry (view->player);

	if (entry != NULL && entry == playing_entry)
		rb_shell_player_playpause (view->player, NULL);
	else if (entry != NULL)
		g_signal_emit (view, signals[ENTRY_ACTIVATED], 0, entry);

	if (playing_entry != NULL)
		rhythmdb_entry_unref (playing_entry);
}

static void
facet_tab_toggled_cb (GtkToggleButton *button, RBAlbumView *view)
{
	if (!gtk_toggle_button_get_active (button))
		return;

	if (button == view->artist_tab)
		view->facet = RHYTHMDB_PROP_ARTIST;
	else if (button == view->genre_tab)
		view->facet = RHYTHMDB_PROP_GENRE;
	else
		view->facet = 0;

	g_clear_pointer (&view->facet_value, g_free);
	gtk_widget_set_visible (GTK_WIDGET (view->facet_values), view->facet != 0);
	rebuild_albums (view, TRUE);
}

static void
facet_value_changed_cb (GtkDropDown *dropdown, GParamSpec *pspec, RBAlbumView *view)
{
	GtkStringObject *item;

	if (view->updating_facet)
		return;

	g_clear_pointer (&view->facet_value, g_free);
	item = gtk_drop_down_get_selected_item (dropdown);
	if (item != NULL && gtk_drop_down_get_selected (dropdown) != 0)
		view->facet_value = g_strdup (gtk_string_object_get_string (item));
	rebuild_albums (view, FALSE);
}

static GtkWidget *
build_facet_bar (RBAlbumView *view)
{
	GtkFlowBox *bar = GTK_FLOW_BOX (gtk_flow_box_new ());
	GtkWidget *tabs = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
	GtkToggleButton *albums = GTK_TOGGLE_BUTTON (gtk_toggle_button_new_with_label (_("Albums")));

	gtk_widget_add_css_class (GTK_WIDGET (bar), "album-filters");
	gtk_widget_set_halign (GTK_WIDGET (bar), GTK_ALIGN_START);
	gtk_flow_box_set_selection_mode (bar, GTK_SELECTION_NONE);
	gtk_flow_box_set_max_children_per_line (bar, 2);
	gtk_flow_box_set_column_spacing (bar, 8);
	gtk_flow_box_set_row_spacing (bar, 6);
	gtk_widget_add_css_class (tabs, "linked");
	gtk_widget_set_halign (tabs, GTK_ALIGN_START);

	view->artist_tab = GTK_TOGGLE_BUTTON (gtk_toggle_button_new_with_label (_("Artists")));
	view->genre_tab = GTK_TOGGLE_BUTTON (gtk_toggle_button_new_with_label (_("Genres")));
	gtk_toggle_button_set_group (view->artist_tab, albums);
	gtk_toggle_button_set_group (view->genre_tab, albums);
	gtk_toggle_button_set_active (albums, TRUE);
	gtk_box_append (GTK_BOX (tabs), GTK_WIDGET (albums));
	gtk_box_append (GTK_BOX (tabs), GTK_WIDGET (view->artist_tab));
	gtk_box_append (GTK_BOX (tabs), GTK_WIDGET (view->genre_tab));
	gtk_flow_box_insert (bar, tabs, -1);

	view->facet_values = GTK_DROP_DOWN (gtk_drop_down_new (NULL,
					gtk_property_expression_new (GTK_TYPE_STRING_OBJECT, NULL, "string")));
	gtk_drop_down_set_enable_search (view->facet_values, TRUE);
	gtk_widget_set_halign (GTK_WIDGET (view->facet_values), GTK_ALIGN_START);
	gtk_widget_set_visible (GTK_WIDGET (view->facet_values), FALSE);
	gtk_flow_box_insert (bar, GTK_WIDGET (view->facet_values), -1);

	g_signal_connect (albums, "toggled", G_CALLBACK (facet_tab_toggled_cb), view);
	g_signal_connect (view->artist_tab, "toggled", G_CALLBACK (facet_tab_toggled_cb), view);
	g_signal_connect (view->genre_tab, "toggled", G_CALLBACK (facet_tab_toggled_cb), view);
	g_signal_connect (view->facet_values, "notify::selected", G_CALLBACK (facet_value_changed_cb), view);
	return GTK_WIDGET (bar);
}

static GtkWidget *
build_grid_page (RBAlbumView *view)
{
	GtkWidget *overlay;
	GtkWidget *page;

	view->albums = g_list_store_new (RB_TYPE_ALBUM_ITEM);
	view->grid = rb_alphabet_grid_new (G_LIST_MODEL (view->albums), album_tile_title, create_album_tile, view);
	g_signal_connect (view->grid, "item-activated", G_CALLBACK (grid_activate_cb), view);

	view->empty = gtk_label_new (_("No albums found"));
	gtk_widget_add_css_class (view->empty, "dim-label");
	gtk_widget_add_css_class (view->empty, "album-grid-empty");
	gtk_widget_set_halign (view->empty, GTK_ALIGN_CENTER);
	gtk_widget_set_valign (view->empty, GTK_ALIGN_CENTER);
	gtk_widget_set_can_target (view->empty, FALSE);

	overlay = gtk_overlay_new ();
	gtk_overlay_set_child (GTK_OVERLAY (overlay), view->grid);
	gtk_overlay_add_overlay (GTK_OVERLAY (overlay), view->empty);
	gtk_widget_set_vexpand (overlay, TRUE);
	page = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
	gtk_box_append (GTK_BOX (page), build_facet_bar (view));
	gtk_box_append (GTK_BOX (page), overlay);
	return page;
}

static GtkWidget *
build_detail_page (RBAlbumView *view)
{
	static guint serial = 0;
	GtkWidget *top;
	GtkWidget *back;
	GtkWidget *body;
	GtkWidget *info;
	GtkWidget *info_scroll;
	GtkWidget *actions;

	view->detail = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
	view->css_class = g_strdup_printf ("rb-album-page-%u", ++serial);
	gtk_widget_add_css_class (view->detail, "album-page");
	gtk_widget_add_css_class (view->detail, view->css_class);

	top = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_add_css_class (top, "album-page-header");
	back = gtk_button_new_from_icon_name ("go-previous-symbolic");
	gtk_widget_add_css_class (back, "flat");
	gtk_widget_add_css_class (back, "circular");
	gtk_widget_set_tooltip_text (back, _("Back"));
	gtk_accessible_update_property (GTK_ACCESSIBLE (back), GTK_ACCESSIBLE_PROPERTY_LABEL, _("Back"), -1);
	g_signal_connect (back, "clicked", G_CALLBACK (back_clicked_cb), view);
	gtk_box_append (GTK_BOX (top), back);
	gtk_box_append (GTK_BOX (view->detail), top);

	body = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 28);
	gtk_widget_set_vexpand (body, TRUE);
	gtk_widget_add_css_class (body, "album-page-body");
	view->body = body;

	/* only scrolls in the compact layout, where the columns are stacked */
	view->page_scroll = gtk_scrolled_window_new ();
	gtk_widget_add_css_class (view->page_scroll, "album-page-scroll");
	gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (view->page_scroll), GTK_POLICY_NEVER, GTK_POLICY_NEVER);
	gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (view->page_scroll), body);
	gtk_widget_set_vexpand (view->page_scroll, TRUE);
	gtk_box_append (GTK_BOX (view->detail), view->page_scroll);

	info = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_add_css_class (info, "album-info");
	gtk_widget_set_size_request (info, DETAIL_SIZE + 40, -1);
	gtk_widget_set_valign (info, GTK_ALIGN_START);

	/* scrollable, so a short window can still show the whole column */
	info_scroll = gtk_scrolled_window_new ();
	gtk_widget_add_css_class (info_scroll, "album-info-scroll");
	gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (info_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_propagate_natural_width (GTK_SCROLLED_WINDOW (info_scroll), TRUE);
	gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (info_scroll), info);
	gtk_box_append (GTK_BOX (body), info_scroll);
	view->info_scroll = info_scroll;

	view->detail_cover = rb_album_cover_new (0);
	gtk_widget_add_css_class (view->detail_cover, "album-cover-large");
	gtk_widget_set_margin_bottom (view->detail_cover, 14);
	gtk_box_append (GTK_BOX (info), view->detail_cover);

	view->detail_title = gtk_label_new (NULL);
	gtk_widget_add_css_class (view->detail_title, "album-title");
	gtk_label_set_wrap (GTK_LABEL (view->detail_title), TRUE);
	gtk_label_set_wrap_mode (GTK_LABEL (view->detail_title), PANGO_WRAP_WORD_CHAR);
	gtk_label_set_justify (GTK_LABEL (view->detail_title), GTK_JUSTIFY_CENTER);
	gtk_label_set_max_width_chars (GTK_LABEL (view->detail_title), 18);
	gtk_label_set_selectable (GTK_LABEL (view->detail_title), FALSE);
	gtk_box_append (GTK_BOX (info), view->detail_title);

	view->detail_artist = gtk_label_new (NULL);
	gtk_widget_add_css_class (view->detail_artist, "album-artist");
	gtk_label_set_ellipsize (GTK_LABEL (view->detail_artist), PANGO_ELLIPSIZE_END);
	gtk_box_append (GTK_BOX (info), view->detail_artist);

	view->detail_meta = gtk_label_new (NULL);
	gtk_widget_add_css_class (view->detail_meta, "dim-label");
	gtk_box_append (GTK_BOX (info), view->detail_meta);

	view->detail_count = gtk_label_new (NULL);
	gtk_widget_add_css_class (view->detail_count, "dim-label");
	gtk_box_append (GTK_BOX (info), view->detail_count);

	actions = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
	gtk_widget_set_halign (actions, GTK_ALIGN_CENTER);
	gtk_widget_set_margin_top (actions, 14);
	view->play_button = gtk_button_new_from_icon_name ("media-playback-start-symbolic");
	gtk_widget_add_css_class (view->play_button, "circular");
	gtk_widget_add_css_class (view->play_button, "album-play");
	gtk_accessible_update_property (GTK_ACCESSIBLE (view->play_button), GTK_ACCESSIBLE_PROPERTY_LABEL, _("Play"), -1);
	g_signal_connect (view->play_button, "clicked", G_CALLBACK (play_clicked_cb), view);
	gtk_box_append (GTK_BOX (actions), view->play_button);

	/* shown once a menu is set, see rb_album_view_set_track_menu () */
	view->add_button = gtk_menu_button_new ();
	gtk_menu_button_set_icon_name (GTK_MENU_BUTTON (view->add_button), "list-add-symbolic");
	gtk_widget_add_css_class (view->add_button, "circular");
	gtk_widget_add_css_class (view->add_button, "album-add");
	gtk_widget_set_valign (view->add_button, GTK_ALIGN_CENTER);
	gtk_widget_set_tooltip_text (view->add_button, _("Add to Playlist"));
	gtk_widget_set_visible (view->add_button, FALSE);
	g_signal_connect (view->add_button, "notify::active", G_CALLBACK (album_menu_toggled_cb), view);
	gtk_box_append (GTK_BOX (actions), view->add_button);
	gtk_box_append (GTK_BOX (info), actions);

	view->tracks = gtk_list_box_new ();
	gtk_widget_add_css_class (view->tracks, "album-tracks");
	gtk_list_box_set_selection_mode (GTK_LIST_BOX (view->tracks), GTK_SELECTION_NONE);
	gtk_list_box_set_activate_on_single_click (GTK_LIST_BOX (view->tracks), TRUE);
	g_signal_connect (view->tracks, "row-activated", G_CALLBACK (track_activated_cb), view);

	view->tracks_scroll = gtk_scrolled_window_new ();
	gtk_widget_add_css_class (view->tracks_scroll, "album-tracks-scroll");
	gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (view->tracks_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (view->tracks_scroll), view->tracks);
	gtk_widget_set_hexpand (view->tracks_scroll, TRUE);
	gtk_widget_set_vexpand (view->tracks_scroll, TRUE);
	gtk_box_append (GTK_BOX (body), view->tracks_scroll);

	return view->detail;
}

#ifdef HAVE_LIBADWAITA
static void
compact_applied_cb (AdwBreakpoint *breakpoint, RBAlbumView *view)
{
	gtk_widget_add_css_class (GTK_WIDGET (view), "compact");
	gtk_box_set_spacing (GTK_BOX (view->body), 10);
}

static void
compact_unapplied_cb (AdwBreakpoint *breakpoint, RBAlbumView *view)
{
	gtk_widget_remove_css_class (GTK_WIDGET (view), "compact");
	gtk_box_set_spacing (GTK_BOX (view->body), 28);
}

static void
add_setter (AdwBreakpoint *breakpoint, gpointer object, const char *property, GType type, ...)
{
	GValue value = G_VALUE_INIT;
	va_list args;

	va_start (args, type);
	g_value_init (&value, type);
	if (type == G_TYPE_BOOLEAN)
		g_value_set_boolean (&value, va_arg (args, gboolean));
	else
		g_value_set_enum (&value, va_arg (args, int));
	va_end (args);

	adw_breakpoint_add_setter (breakpoint, G_OBJECT (object), property, &value);
	g_value_unset (&value);
}

/* stacks the album page columns and shrinks the grid tiles when the view is narrow */
static void
setup_compact_layout (RBAlbumView *view)
{
	GtkWidget *bin = adw_breakpoint_bin_new ();
	AdwBreakpoint *breakpoint;

	gtk_widget_set_size_request (bin, 280, 240);
	gtk_widget_set_vexpand (bin, TRUE);
	adw_breakpoint_bin_set_child (ADW_BREAKPOINT_BIN (bin), view->stack);
	gtk_box_append (GTK_BOX (view), bin);

	breakpoint = adw_breakpoint_new (adw_breakpoint_condition_parse ("max-width: 600px"));
	add_setter (breakpoint, view->body, "orientation", GTK_TYPE_ORIENTATION, GTK_ORIENTATION_VERTICAL);
	add_setter (breakpoint, view->page_scroll, "vscrollbar-policy", GTK_TYPE_POLICY_TYPE, GTK_POLICY_AUTOMATIC);
	add_setter (breakpoint, view->info_scroll, "vscrollbar-policy", GTK_TYPE_POLICY_TYPE, GTK_POLICY_NEVER);
	add_setter (breakpoint, view->tracks_scroll, "vscrollbar-policy", GTK_TYPE_POLICY_TYPE, GTK_POLICY_NEVER);
	g_signal_connect_object (breakpoint, "apply", G_CALLBACK (compact_applied_cb), view, 0);
	g_signal_connect_object (breakpoint, "unapply", G_CALLBACK (compact_unapplied_cb), view, 0);
	adw_breakpoint_bin_add_breakpoint (ADW_BREAKPOINT_BIN (bin), breakpoint);
}
#endif

static void
rb_album_view_dispose (GObject *object)
{
	RBAlbumView *view = RB_ALBUM_VIEW (object);

	g_clear_handle_id (&view->rebuild_id, g_source_remove);
	rb_album_view_set_model (view, NULL);
	rb_album_view_set_base_model (view, NULL);
	set_current_item (view, NULL);

	if (view->css != NULL) {
		gtk_style_context_remove_provider_for_display (gdk_display_get_default (),
							       GTK_STYLE_PROVIDER (view->css));
		g_clear_object (&view->css);
	}

	g_clear_object (&view->art_store);
	g_clear_object (&view->track_menu);
	g_clear_pointer (&view->menu_entry, rhythmdb_entry_unref);
	g_clear_object (&view->player);
	g_clear_object (&view->db);
	g_clear_object (&view->albums);
	g_clear_pointer (&view->items, g_hash_table_unref);

	G_OBJECT_CLASS (rb_album_view_parent_class)->dispose (object);
}

static void
rb_album_view_finalize (GObject *object)
{
	RBAlbumView *view = RB_ALBUM_VIEW (object);

	g_free (view->album);
	g_free (view->css_class);
	g_free (view->facet_value);

	G_OBJECT_CLASS (rb_album_view_parent_class)->finalize (object);
}

static void
rb_album_view_class_init (RBAlbumViewClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = rb_album_view_dispose;
	object_class->finalize = rb_album_view_finalize;

	/**
	 * RBAlbumView::album-activated:
	 * @view: the #RBAlbumView
	 * @album: the album key
	 *
	 * Emitted when the user opens an album in the grid.
	 */
	signals[ALBUM_ACTIVATED] =
		g_signal_new ("album-activated",
			      G_TYPE_FROM_CLASS (klass),
			      G_SIGNAL_RUN_LAST,
			      0, NULL, NULL, NULL,
			      G_TYPE_NONE, 1, G_TYPE_STRING);

	/**
	 * RBAlbumView::back:
	 * @view: the #RBAlbumView
	 *
	 * Emitted when the user leaves the album page.
	 */
	signals[BACK] =
		g_signal_new ("back",
			      G_TYPE_FROM_CLASS (klass),
			      G_SIGNAL_RUN_LAST,
			      0, NULL, NULL, NULL,
			      G_TYPE_NONE, 0);

	/**
	 * RBAlbumView::entry-activated:
	 * @view: the #RBAlbumView
	 * @entry: the #RhythmDBEntry to play
	 *
	 * Emitted when the user asks to play a track.
	 */
	signals[ENTRY_ACTIVATED] =
		g_signal_new ("entry-activated",
			      G_TYPE_FROM_CLASS (klass),
			      G_SIGNAL_RUN_LAST,
			      0, NULL, NULL, NULL,
			      G_TYPE_NONE, 1, RHYTHMDB_TYPE_ENTRY);
}

static void
rb_album_view_init (RBAlbumView *view)
{
	gtk_orientable_set_orientation (GTK_ORIENTABLE (view), GTK_ORIENTATION_VERTICAL);
	gtk_widget_add_css_class (GTK_WIDGET (view), "album-view");
	gtk_widget_set_hexpand (GTK_WIDGET (view), TRUE);
	gtk_widget_set_vexpand (GTK_WIDGET (view), TRUE);

	view->items = g_hash_table_new_full (g_str_hash, g_str_equal, NULL, g_object_unref);

	view->stack = gtk_stack_new ();
	gtk_stack_set_hhomogeneous (GTK_STACK (view->stack), FALSE);
	gtk_stack_set_transition_type (GTK_STACK (view->stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
	gtk_stack_set_vhomogeneous (GTK_STACK (view->stack), FALSE);
	gtk_widget_set_vexpand (view->stack, TRUE);
	gtk_stack_add_named (GTK_STACK (view->stack), build_grid_page (view), "grid");
	gtk_stack_add_named (GTK_STACK (view->stack), build_detail_page (view), "album");
#ifdef HAVE_LIBADWAITA
	setup_compact_layout (view);
#else
	gtk_box_append (GTK_BOX (view), view->stack);
#endif

	view->css = gtk_css_provider_new ();
	gtk_style_context_add_provider_for_display (gdk_display_get_default (),
						    GTK_STYLE_PROVIDER (view->css),
						    GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);

	g_signal_connect (view, "map", G_CALLBACK (view_map_cb), view);
}

/**
 * rb_album_view_new:
 * @db: the #RhythmDB instance
 * @player: the #RBShellPlayer instance
 *
 * Creates an album grid with an album detail page.
 *
 * Return value: the new #RBAlbumView
 */
RBAlbumView *
rb_album_view_new (RhythmDB *db, RBShellPlayer *player)
{
	RBAlbumView *view = g_object_new (RB_TYPE_ALBUM_VIEW, NULL);

	view->db = g_object_ref (db);
	view->player = g_object_ref (player);
	view->art_store = rb_ext_db_new ("album-art");
	g_signal_connect_object (view->art_store, "added", G_CALLBACK (art_added_cb), view, 0);
	g_signal_connect_object (player, "playing-song-changed", G_CALLBACK (playing_song_changed_cb), view, 0);
	g_signal_connect_object (player, "playing-changed", G_CALLBACK (playing_changed_cb), view, 0);
	return view;
}

static void
set_model (RBAlbumView *view, RhythmDBQueryModel **slot, gulong handlers[3], RhythmDBQueryModel *model)
{
	if (*slot == model)
		return;

	if (*slot != NULL) {
		guint i;

		for (i = 0; i < 3; i++)
			g_clear_signal_handler (&handlers[i], *slot);
		g_clear_object (slot);
	}

	if (model != NULL) {
		*slot = g_object_ref (model);
		handlers[0] = g_signal_connect (model, "row-inserted", G_CALLBACK (row_inserted_cb), view);
		handlers[1] = g_signal_connect (model, "row-changed", G_CALLBACK (row_inserted_cb), view);
		handlers[2] = g_signal_connect (model, "row-deleted", G_CALLBACK (row_deleted_cb), view);
		schedule_rebuild (view);
	}
}

/**
 * rb_album_view_set_model:
 * @view: the #RBAlbumView
 * @model: (nullable): the search results to use for the grid and its filters
 */
void
rb_album_view_set_model (RBAlbumView *view, RhythmDBQueryModel *model)
{
	set_model (view, &view->model, view->model_handlers, model);
}

/**
 * rb_album_view_set_base_model:
 * @view: the #RBAlbumView
 * @model: (nullable): the unfiltered source model used to open complete albums
 */
void
rb_album_view_set_base_model (RBAlbumView *view, RhythmDBQueryModel *model)
{
	set_model (view, &view->base_model, view->base_model_handlers, model);
}

RhythmDBQueryModel *
rb_album_view_create_track_model (RBAlbumView *view)
{
	RhythmDBQueryModel *model = rhythmdb_query_model_new_empty (view->db);
	GtkWidget *row;

	for (row = gtk_widget_get_first_child (view->tracks); row != NULL; row = gtk_widget_get_next_sibling (row)) {
		RhythmDBEntry *entry = g_object_get_data (G_OBJECT (row), "rb-entry");

		if (entry != NULL)
			rhythmdb_query_model_add_entry (model, entry, -1);
	}
	return model;
}

/**
 * rb_album_view_show_album:
 * @view: the #RBAlbumView
 * @album: the album key from the activation signal
 *
 * Shows the detail page for the selected album.
 */
void
rb_album_view_show_album (RBAlbumView *view, const char *album)
{
	g_free (view->album);
	view->album = g_strdup (album);
	if (view->dirty)
		rebuild_albums (view, TRUE);
	update_detail (view);
	gtk_stack_set_visible_child_name (GTK_STACK (view->stack), "album");
	gtk_adjustment_set_value (gtk_scrolled_window_get_vadjustment (GTK_SCROLLED_WINDOW (view->tracks_scroll)), 0);
}

/**
 * rb_album_view_show_grid:
 * @view: the #RBAlbumView
 *
 * Shows the album grid.
 */
void
rb_album_view_show_grid (RBAlbumView *view)
{
	g_clear_pointer (&view->album, g_free);
	set_current_item (view, NULL);
	clear_tracks (view);
	gtk_stack_set_visible_child_name (GTK_STACK (view->stack), "grid");
}

/**
 * rb_album_view_get_album:
 * @view: the #RBAlbumView
 *
 * Return value: (nullable): the key of the album shown, if any
 */
const char *
rb_album_view_get_album (RBAlbumView *view)
{
	return view->album;
}

/**
 * rb_album_view_set_track_menu:
 * @view: a #RBAlbumView
 * @menu: the menu for the album and its tracks
 *
 * Sets the menu shown by the "add" button of the album page and by the
 * menu button of each of its tracks.  Its actions can find what to act on
 * with rb_album_view_get_menu_entries ().
 */
void
rb_album_view_set_track_menu (RBAlbumView *view, GMenuModel *menu)
{
	g_set_object (&view->track_menu, menu);
	gtk_menu_button_set_menu_model (GTK_MENU_BUTTON (view->add_button), menu);
	gtk_widget_set_visible (view->add_button, menu != NULL);
	if (view->album != NULL)
		rebuild_tracks (view);
}

/**
 * rb_album_view_get_menu_entries:
 * @view: a #RBAlbumView
 *
 * Returns the entries the track menu was last opened for: one track, or all
 * the tracks of the album shown, in album order.
 *
 * Return value: (element-type RhythmDBEntry) (transfer full): the entries
 */
GList *
rb_album_view_get_menu_entries (RBAlbumView *view)
{
	GList *entries = NULL;
	GtkWidget *row;

	if (view->menu_entry != NULL)
		return g_list_prepend (NULL, rhythmdb_entry_ref (view->menu_entry));

	for (row = gtk_widget_get_first_child (view->tracks); row != NULL; row = gtk_widget_get_next_sibling (row)) {
		RhythmDBEntry *entry = g_object_get_data (G_OBJECT (row), "rb-entry");

		if (entry != NULL)
			entries = g_list_prepend (entries, rhythmdb_entry_ref (entry));
	}
	return g_list_reverse (entries);
}
