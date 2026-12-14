/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 *  Album grid and album detail page for browser sources (GTK 4 only).
 */

#ifndef RB_ALBUM_VIEW_H
#define RB_ALBUM_VIEW_H

#include <gtk/gtk.h>

#include <rhythmdb/rhythmdb.h>
#include <rhythmdb/rhythmdb-query-model.h>
#include "rb-shell-player.h"

G_BEGIN_DECLS

#define RB_TYPE_ALBUM_VIEW (rb_album_view_get_type ())
G_DECLARE_FINAL_TYPE (RBAlbumView, rb_album_view, RB, ALBUM_VIEW, GtkBox)

RBAlbumView *	rb_album_view_new		(RhythmDB *db, RBShellPlayer *player);
void		rb_album_view_set_model		(RBAlbumView *view, RhythmDBQueryModel *model);
void		rb_album_view_set_base_model	(RBAlbumView *view, RhythmDBQueryModel *model);
RhythmDBQueryModel *rb_album_view_create_track_model	(RBAlbumView *view);
void		rb_album_view_show_album	(RBAlbumView *view, const char *album);
void		rb_album_view_show_grid		(RBAlbumView *view);
const char *	rb_album_view_get_album		(RBAlbumView *view);
void		rb_album_view_set_track_menu	(RBAlbumView *view, GMenuModel *menu);
GList *		rb_album_view_get_menu_entries	(RBAlbumView *view);

GtkWidget *	rb_album_cover_new		(int size);
void		rb_album_cover_set_icon		(GtkWidget *cover, const char *icon_name);
void		rb_album_cover_set_texture	(GtkWidget *cover, GdkTexture *texture);
GdkTexture *	rb_album_art_load		(const char *filename, GValue *data, int size, GdkRGBA *color);
GtkWidget *	rb_album_tile_new		(const char *icon_name);
GtkWidget *	rb_album_tile_get_cover		(GtkWidget *tile);
void		rb_album_tile_set_info		(GtkWidget *tile, const char *title, const char *subtitle);

G_END_DECLS

#endif /* RB_ALBUM_VIEW_H */
