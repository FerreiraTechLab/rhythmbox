/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "config.h"

#include "rb-album-view.h"
#include "rb-alphabet-grid.h"
#include "rb-ext-db.h"
#include "rb-media-grid.h"
#include "rb-podcast-entry-types.h"

typedef struct {
	RhythmDBQueryModel *query;
	gulong handlers[3];
} QueryBinding;

struct _RBMediaGrid {
	GtkBox parent;

	QueryBinding entries;
	QueryBinding episodes;
	GListStore *items;
	GtkWidget *empty;
	RBExtDB *art_store;
	RhythmDBPropType subtitle;
	char *icon;
	guint update_id;
	gboolean dirty;
};

G_DEFINE_FINAL_TYPE (RBMediaGrid, rb_media_grid, GTK_TYPE_BOX)

static guint entry_activated;

GdkTexture *
rb_media_grid_load_feed_cover (RBMediaGrid *grid, RhythmDBEntry *feed, int size)
{
	const char *location = rhythmdb_entry_get_string (feed, RHYTHMDB_PROP_LOCATION);
	RBExtDBKey *key = rb_ext_db_key_create_lookup ("subtitle", location);
	char *filename = rb_ext_db_lookup (grid->art_store, key, NULL);
	GdkTexture *texture = rb_album_art_load (filename, NULL, size, NULL);

	g_free (filename);
	rb_ext_db_key_free (key);
	return texture;
}

static void
rebuild (RBMediaGrid *grid)
{
	GPtrArray *items = g_ptr_array_new_with_free_func (g_object_unref);
	GHashTable *feeds = NULL;
	GtkTreeIter iter;

	grid->dirty = FALSE;
	if (grid->episodes.query != NULL) {
		GtkTreeModel *episodes = GTK_TREE_MODEL (grid->episodes.query);

		feeds = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
		if (gtk_tree_model_get_iter_first (episodes, &iter)) {
			do {
				RhythmDBEntry *entry = rhythmdb_query_model_iter_to_entry (grid->episodes.query, &iter);
				const char *feed = rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_SUBTITLE);

				if (feed != NULL && !g_hash_table_contains (feeds, feed))
					g_hash_table_add (feeds, g_strdup (feed));
				rhythmdb_entry_unref (entry);
			} while (gtk_tree_model_iter_next (episodes, &iter));
		}
	}

	if (grid->entries.query != NULL) {
		GtkTreeModel *entries = GTK_TREE_MODEL (grid->entries.query);

		if (gtk_tree_model_get_iter_first (entries, &iter)) {
			do {
				RhythmDBEntry *entry = rhythmdb_query_model_iter_to_entry (grid->entries.query, &iter);
				const char *location = rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_LOCATION);

				if (feeds == NULL || (location != NULL && g_hash_table_contains (feeds, location))) {
					GObject *item = g_object_new (G_TYPE_OBJECT, NULL);

					g_object_set_data_full (item, "entry", rhythmdb_entry_ref (entry),
								(GDestroyNotify) rhythmdb_entry_unref);
					g_ptr_array_add (items, item);
				}
				rhythmdb_entry_unref (entry);
			} while (gtk_tree_model_iter_next (entries, &iter));
		}
	}

	g_list_store_splice (grid->items, 0, g_list_model_get_n_items (G_LIST_MODEL (grid->items)),
			     items->pdata, items->len);
	gtk_widget_set_visible (grid->empty, items->len == 0);
	g_ptr_array_unref (items);
	g_clear_pointer (&feeds, g_hash_table_unref);
}

static gboolean
rebuild_cb (gpointer data)
{
	RBMediaGrid *grid = data;

	grid->update_id = 0;
	if (gtk_widget_get_mapped (GTK_WIDGET (grid)))
		rebuild (grid);
	return G_SOURCE_REMOVE;
}

static void
schedule_rebuild (RBMediaGrid *grid)
{
	grid->dirty = TRUE;
	if (gtk_widget_get_mapped (GTK_WIDGET (grid)) && grid->update_id == 0)
		grid->update_id = g_timeout_add (120, rebuild_cb, grid);
}

static void
grid_mapped_cb (RBMediaGrid *grid)
{
	if (grid->dirty)
		rebuild (grid);
}

static void
row_changed_cb (GtkTreeModel *model, GtkTreePath *path, GtkTreeIter *iter, RBMediaGrid *grid)
{
	schedule_rebuild (grid);
}

static void
row_deleted_cb (GtkTreeModel *model, GtkTreePath *path, RBMediaGrid *grid)
{
	schedule_rebuild (grid);
}

static void
art_added_cb (RBExtDB *store, RBExtDBKey *key, const char *filename, GValue *data, RBMediaGrid *grid)
{
	if (rb_ext_db_key_get_field (key, "subtitle") != NULL)
		schedule_rebuild (grid);
}

static void
set_query (RBMediaGrid *grid, QueryBinding *binding, RhythmDBQueryModel *query)
{
	guint i;

	if (binding->query == query)
		return;

	for (i = 0; i < G_N_ELEMENTS (binding->handlers); i++)
		g_clear_signal_handler (&binding->handlers[i], binding->query);

	g_set_object (&binding->query, query);
	if (query != NULL) {
		binding->handlers[0] = g_signal_connect (query, "row-inserted", G_CALLBACK (row_changed_cb), grid);
		binding->handlers[1] = g_signal_connect (query, "row-changed", G_CALLBACK (row_changed_cb), grid);
		binding->handlers[2] = g_signal_connect (query, "row-deleted", G_CALLBACK (row_deleted_cb), grid);
	}
	schedule_rebuild (grid);
}

void
rb_media_grid_set_model (RBMediaGrid *grid, RhythmDBQueryModel *model)
{
	set_query (grid, &grid->entries, model);
}

void
rb_media_grid_set_feed_matches (RBMediaGrid *grid, RhythmDBQueryModel *episodes)
{
	set_query (grid, &grid->episodes, episodes);
}

static const char *
tile_title (GObject *item)
{
	RhythmDBEntry *entry = g_object_get_data (item, "entry");

	return rhythmdb_entry_get_string (entry, RHYTHMDB_PROP_TITLE);
}

static GtkWidget *
create_tile (GObject *item, gpointer data)
{
	RBMediaGrid *grid = data;
	GtkWidget *tile = rb_album_tile_new (grid->icon);
	RhythmDBEntry *entry = g_object_get_data (item, "entry");
	const char *title = tile_title (item);
	const char *subtitle = rhythmdb_entry_get_string (entry, grid->subtitle);
	GdkTexture *texture = NULL;

	if (rhythmdb_entry_get_entry_type (entry) == RHYTHMDB_ENTRY_TYPE_PODCAST_FEED)
		texture = rb_media_grid_load_feed_cover (grid, entry, 264);

	rb_album_tile_set_info (tile, title ? title : "", subtitle ? subtitle : "");
	rb_album_cover_set_texture (rb_album_tile_get_cover (tile), texture);
	g_clear_object (&texture);
	return tile;
}

static void
activate_cb (RBAlphabetGrid *view, GObject *item, RBMediaGrid *grid)
{
	g_signal_emit (grid, entry_activated, 0, g_object_get_data (item, "entry"));
}

static void
rb_media_grid_dispose (GObject *object)
{
	RBMediaGrid *grid = RB_MEDIA_GRID (object);

	set_query (grid, &grid->entries, NULL);
	set_query (grid, &grid->episodes, NULL);
	g_clear_handle_id (&grid->update_id, g_source_remove);
	g_clear_object (&grid->art_store);
	g_clear_object (&grid->items);

	G_OBJECT_CLASS (rb_media_grid_parent_class)->dispose (object);
}

static void
rb_media_grid_finalize (GObject *object)
{
	RBMediaGrid *grid = RB_MEDIA_GRID (object);

	g_free (grid->icon);
	G_OBJECT_CLASS (rb_media_grid_parent_class)->finalize (object);
}

static void
rb_media_grid_class_init (RBMediaGridClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = rb_media_grid_dispose;
	object_class->finalize = rb_media_grid_finalize;
	entry_activated = g_signal_new ("entry-activated",
					G_TYPE_FROM_CLASS (klass),
					G_SIGNAL_RUN_LAST,
					0, NULL, NULL, NULL,
					G_TYPE_NONE, 1, RHYTHMDB_TYPE_ENTRY);
}

static void
rb_media_grid_init (RBMediaGrid *grid)
{
	GtkWidget *overlay = gtk_overlay_new ();
	GtkWidget *view;

	grid->items = g_list_store_new (G_TYPE_OBJECT);
	grid->art_store = rb_ext_db_new ("album-art");
	g_signal_connect_object (grid->art_store, "added", G_CALLBACK (art_added_cb), grid, 0);
	grid->empty = gtk_label_new (NULL);
	gtk_widget_add_css_class (grid->empty, "album-grid-empty");
	gtk_widget_add_css_class (grid->empty, "dim-label");
	gtk_widget_set_halign (grid->empty, GTK_ALIGN_CENTER);
	gtk_widget_set_valign (grid->empty, GTK_ALIGN_CENTER);
	gtk_widget_set_can_target (grid->empty, FALSE);

	view = rb_alphabet_grid_new (G_LIST_MODEL (grid->items), tile_title, create_tile, grid);
	g_signal_connect (view, "item-activated", G_CALLBACK (activate_cb), grid);
	gtk_overlay_set_child (GTK_OVERLAY (overlay), view);
	gtk_overlay_add_overlay (GTK_OVERLAY (overlay), grid->empty);
	gtk_widget_set_vexpand (overlay, TRUE);
	gtk_orientable_set_orientation (GTK_ORIENTABLE (grid), GTK_ORIENTATION_VERTICAL);
	gtk_widget_add_css_class (GTK_WIDGET (grid), "media-grid");
	gtk_box_append (GTK_BOX (grid), overlay);

	g_signal_connect (grid, "map", G_CALLBACK (grid_mapped_cb), NULL);
}

RBMediaGrid *
rb_media_grid_new (RhythmDBPropType subtitle, const char *icon, const char *empty_text)
{
	RBMediaGrid *grid = g_object_new (RB_TYPE_MEDIA_GRID, NULL);

	grid->subtitle = subtitle;
	grid->icon = g_strdup (icon);
	gtk_label_set_text (GTK_LABEL (grid->empty), empty_text);
	return grid;
}
