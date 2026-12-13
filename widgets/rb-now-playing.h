/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 *  Full-window "now playing" page: large cover art and the upcoming
 *  tracks of the playing source (GTK 4 only).
 */

#ifndef RB_NOW_PLAYING_H
#define RB_NOW_PLAYING_H

#include <gtk/gtk.h>

#include <rhythmdb/rhythmdb.h>
#include "rb-shell-player.h"

G_BEGIN_DECLS

#define RB_TYPE_NOW_PLAYING (rb_now_playing_get_type ())
G_DECLARE_FINAL_TYPE (RBNowPlaying, rb_now_playing, RB, NOW_PLAYING, GtkBox)

RBNowPlaying *	rb_now_playing_new	(RhythmDB *db, RBShellPlayer *player);

G_END_DECLS

#endif /* RB_NOW_PLAYING_H */
