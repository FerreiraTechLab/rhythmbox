/* SPDX-License-Identifier: GPL-2.0-or-later */

#include "config.h"

#include <stdlib.h>
#include <string.h>

#include "rb-alphabet-grid.h"

typedef struct {
	GObject *item;
	gunichar initial;
	char *sort_key;
	guint position;
} GridItem;

typedef struct {
	GPtrArray *items;
	char heading[7];
} GridRow;

struct _RBAlphabetGrid {
	GtkWidget parent;

	GtkWidget *scrolled;
	GListModel *items;
	GListStore *rows;
	RBAlphabetGridTitleFunc get_title;
	RBAlphabetGridTileFunc create_tile;
	gpointer user_data;
	guint columns;
	guint update_id;
};

G_DEFINE_FINAL_TYPE (RBAlphabetGrid, rb_alphabet_grid, GTK_TYPE_WIDGET)

static guint item_activated;

static gunichar
get_initial (const char *title)
{
	char *normalized;
	gunichar initial;

	if (title == NULL || !g_utf8_validate (title, -1, NULL))
		return '#';

	while (g_unichar_isspace (g_utf8_get_char (title)))
		title = g_utf8_next_char (title);

	normalized = g_utf8_normalize (title, -1, G_NORMALIZE_NFD);
	initial = g_utf8_get_char (normalized);
	g_free (normalized);
	return g_unichar_isalpha (initial) ? g_unichar_toupper (initial) : '#';
}

static int
compare_items (gconstpointer a, gconstpointer b)
{
	const GridItem *left = a;
	const GridItem *right = b;
	int order;

	if (left->initial != right->initial)
		return left->initial < right->initial ? -1 : 1;

	order = strcmp (left->sort_key, right->sort_key);
	if (order != 0)
		return order;
	return (left->position > right->position) - (left->position < right->position);
}

static void
grid_row_free (GridRow *row)
{
	g_ptr_array_unref (row->items);
	g_free (row);
}

static gboolean
rebuild_rows (gpointer data)
{
	RBAlphabetGrid *grid = data;
	GPtrArray *rows = g_ptr_array_new_with_free_func (g_object_unref);
	guint count = g_list_model_get_n_items (grid->items);
	GridItem *items = g_new (GridItem, count);
	GridRow *row = NULL;
	gunichar initial = 0;
	guint i;

	grid->update_id = 0;
	for (i = 0; i < count; i++) {
		const char *title;
		char *folded;

		items[i].item = g_list_model_get_item (grid->items, i);
		title = grid->get_title (items[i].item);
		items[i].initial = get_initial (title);
		folded = g_utf8_casefold (title ? title : "", -1);
		items[i].sort_key = g_utf8_collate_key (folded, -1);
		items[i].position = i;
		g_free (folded);
	}
	if (count > 1)
		qsort (items, count, sizeof (GridItem), compare_items);

	for (i = 0; i < count; i++) {
		gboolean new_section = items[i].initial != initial;

		if (new_section || row->items->len == grid->columns) {
			GObject *row_object = g_object_new (G_TYPE_OBJECT, NULL);

			row = g_new0 (GridRow, 1);
			row->items = g_ptr_array_new_with_free_func (g_object_unref);
			if (new_section) {
				initial = items[i].initial;
				g_unichar_to_utf8 (initial, row->heading);
			}
			g_object_set_data_full (row_object, "row", row, (GDestroyNotify) grid_row_free);
			g_ptr_array_add (rows, row_object);
		}
		g_ptr_array_add (row->items, items[i].item);
		g_free (items[i].sort_key);
	}
	g_free (items);

	g_list_store_splice (grid->rows, 0, g_list_model_get_n_items (G_LIST_MODEL (grid->rows)),
			     rows->pdata, rows->len);
	g_ptr_array_unref (rows);
	return G_SOURCE_REMOVE;
}

static void
schedule_rebuild (RBAlphabetGrid *grid)
{
	if (grid->update_id == 0)
		grid->update_id = g_idle_add (rebuild_rows, grid);
}

static void
items_changed_cb (GListModel *items, guint position, guint removed, guint added, RBAlphabetGrid *grid)
{
	schedule_rebuild (grid);
}

static void
card_clicked_cb (GtkButton *button, RBAlphabetGrid *grid)
{
	GObject *item = g_object_get_data (G_OBJECT (button), "item");

	g_signal_emit (grid, item_activated, 0, item);
}

static void
setup_cb (GtkSignalListItemFactory *factory, GtkListItem *item, RBAlphabetGrid *grid)
{
	gtk_list_item_set_activatable (item, FALSE);
	gtk_list_item_set_selectable (item, FALSE);
}

static void
bind_cb (GtkSignalListItemFactory *factory, GtkListItem *item, RBAlphabetGrid *grid)
{
	GridRow *row = g_object_get_data (gtk_list_item_get_item (item), "row");
	GtkWidget *content = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
	GtkWidget *cards = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 4);
	guint i;

	if (row->heading[0] != '\0') {
		GtkWidget *heading = gtk_label_new (row->heading);

		gtk_label_set_xalign (GTK_LABEL (heading), 0.0);
		gtk_widget_add_css_class (heading, "alphabet-heading");
		gtk_box_append (GTK_BOX (content), heading);
	}

	gtk_box_set_homogeneous (GTK_BOX (cards), TRUE);
	gtk_box_append (GTK_BOX (content), cards);
	for (i = 0; i < row->items->len; i++) {
		GObject *entry = g_ptr_array_index (row->items, i);
		GtkWidget *button = gtk_button_new ();

		gtk_widget_add_css_class (button, "flat");
		gtk_widget_add_css_class (button, "alphabet-card");
		gtk_button_set_child (GTK_BUTTON (button), grid->create_tile (entry, grid->user_data));
		g_object_set_data_full (G_OBJECT (button), "item", g_object_ref (entry), g_object_unref);
		g_signal_connect_object (button, "clicked", G_CALLBACK (card_clicked_cb), grid, 0);
		gtk_box_append (GTK_BOX (cards), button);
	}
	/* Keep the cards aligned when the last row in a section is short. */
	for (; i < grid->columns; i++)
		gtk_box_append (GTK_BOX (cards), gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 0));

	gtk_list_item_set_child (item, content);
}

static void
unbind_cb (GtkSignalListItemFactory *factory, GtkListItem *item, RBAlphabetGrid *grid)
{
	gtk_list_item_set_child (item, NULL);
}

static void
rb_alphabet_grid_measure (GtkWidget *widget, GtkOrientation orientation, int for_size,
			  int *minimum, int *natural, int *minimum_baseline, int *natural_baseline)
{
	RBAlphabetGrid *grid = RB_ALPHABET_GRID (widget);

	gtk_widget_measure (grid->scrolled, orientation, for_size, minimum, natural,
			    minimum_baseline, natural_baseline);
}

static void
rb_alphabet_grid_size_allocate (GtkWidget *widget, int width, int height, int baseline)
{
	RBAlphabetGrid *grid = RB_ALPHABET_GRID (widget);
	int card_width = width <= 600 ? 148 : 190;
	guint columns = CLAMP ((width - 16) / card_width, 1, 32);

	if (width <= 600)
		gtk_widget_add_css_class (widget, "compact-cards");
	else
		gtk_widget_remove_css_class (widget, "compact-cards");

	if (grid->columns != columns) {
		grid->columns = columns;
		schedule_rebuild (grid);
	}
	gtk_widget_allocate (grid->scrolled, width, height, baseline, NULL);
}

static void
rb_alphabet_grid_dispose (GObject *object)
{
	RBAlphabetGrid *grid = RB_ALPHABET_GRID (object);

	g_clear_handle_id (&grid->update_id, g_source_remove);
	if (grid->items != NULL)
		g_signal_handlers_disconnect_by_func (grid->items, G_CALLBACK (items_changed_cb), grid);
	g_clear_pointer (&grid->scrolled, gtk_widget_unparent);
	g_clear_object (&grid->items);
	g_clear_object (&grid->rows);

	G_OBJECT_CLASS (rb_alphabet_grid_parent_class)->dispose (object);
}

static void
rb_alphabet_grid_class_init (RBAlphabetGridClass *klass)
{
	GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

	G_OBJECT_CLASS (klass)->dispose = rb_alphabet_grid_dispose;
	widget_class->measure = rb_alphabet_grid_measure;
	widget_class->size_allocate = rb_alphabet_grid_size_allocate;

	item_activated = g_signal_new ("item-activated", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
				       0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_OBJECT);
}

static void
rb_alphabet_grid_init (RBAlphabetGrid *grid)
{
	GtkListItemFactory *factory = gtk_signal_list_item_factory_new ();
	GtkWidget *list;

	grid->columns = 1;
	grid->rows = g_list_store_new (G_TYPE_OBJECT);
	g_signal_connect (factory, "setup", G_CALLBACK (setup_cb), grid);
	g_signal_connect (factory, "bind", G_CALLBACK (bind_cb), grid);
	g_signal_connect (factory, "unbind", G_CALLBACK (unbind_cb), grid);
	list = gtk_list_view_new (GTK_SELECTION_MODEL (gtk_no_selection_new (G_LIST_MODEL (g_object_ref (grid->rows)))),
				  factory);
	gtk_widget_add_css_class (list, "album-grid");

	grid->scrolled = gtk_scrolled_window_new ();
	gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (grid->scrolled), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
	gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (grid->scrolled), list);
	gtk_widget_set_parent (grid->scrolled, GTK_WIDGET (grid));
}

GtkWidget *
rb_alphabet_grid_new (GListModel *items,
		      RBAlphabetGridTitleFunc get_title,
		      RBAlphabetGridTileFunc create_tile,
		      gpointer user_data)
{
	RBAlphabetGrid *grid = g_object_new (RB_TYPE_ALPHABET_GRID, NULL);

	grid->items = g_object_ref (items);
	grid->get_title = get_title;
	grid->create_tile = create_tile;
	grid->user_data = user_data;
	g_signal_connect (items, "items-changed", G_CALLBACK (items_changed_cb), grid);
	schedule_rebuild (grid);
	return GTK_WIDGET (grid);
}
