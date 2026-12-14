/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef RB_ALPHABET_GRID_H
#define RB_ALPHABET_GRID_H

#include <gtk/gtk.h>

G_BEGIN_DECLS

#define RB_TYPE_ALPHABET_GRID (rb_alphabet_grid_get_type ())
G_DECLARE_FINAL_TYPE (RBAlphabetGrid, rb_alphabet_grid, RB, ALPHABET_GRID, GtkWidget)

typedef const char *(*RBAlphabetGridTitleFunc) (GObject *item);
typedef GtkWidget *(*RBAlphabetGridTileFunc) (GObject *item, gpointer user_data);

GtkWidget *rb_alphabet_grid_new (GListModel *items,
				RBAlphabetGridTitleFunc get_title,
				RBAlphabetGridTileFunc create_tile,
				gpointer user_data);

G_END_DECLS

#endif
