/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 *  Header shown above the track list of playlists: a mosaic of the album
 *  covers, the playlist name and size, and play / shuffle buttons (GTK 4 only).
 */

#ifndef __RB_PLAYLIST_HEADER_H
#define __RB_PLAYLIST_HEADER_H

#include <gtk/gtk.h>

#include "rb-source.h"
#include "rb-shell-player.h"

G_BEGIN_DECLS

#define RB_TYPE_PLAYLIST_HEADER (rb_playlist_header_get_type ())
G_DECLARE_FINAL_TYPE (RBPlaylistHeader, rb_playlist_header, RB, PLAYLIST_HEADER, GtkBox)

GtkWidget *	rb_playlist_header_new	(RBSource *source,
					 RBShellPlayer *player,
					 const char *kind);
GtkWidget *	rb_playlist_header_attach (RBSource *source,
					 GtkGrid *grid,
					 const char *kind);

G_END_DECLS

#endif /* __RB_PLAYLIST_HEADER_H */
