/* SPDX-License-Identifier: GPL-2.0-or-later */

#ifndef RB_MEDIA_GRID_H
#define RB_MEDIA_GRID_H

#include <gtk/gtk.h>
#include "rhythmdb-query-model.h"

G_BEGIN_DECLS

#define RB_TYPE_MEDIA_GRID (rb_media_grid_get_type ())
G_DECLARE_FINAL_TYPE (RBMediaGrid, rb_media_grid, RB, MEDIA_GRID, GtkBox)

RBMediaGrid *	rb_media_grid_new		(RhythmDBPropType subtitle,
						 const char *icon,
						 const char *empty_text);
void		rb_media_grid_set_model		(RBMediaGrid *grid, RhythmDBQueryModel *model);
void		rb_media_grid_set_feed_matches	(RBMediaGrid *grid, RhythmDBQueryModel *episodes);
GdkTexture *	rb_media_grid_load_feed_cover	(RBMediaGrid *grid, RhythmDBEntry *feed, int size);

G_END_DECLS

#endif
