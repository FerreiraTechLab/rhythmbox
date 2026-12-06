
#include "rb-uri-dialog.h"
#include "rb-file-helpers.h"

#if GTK_MAJOR_VERSION >= 4
static void
dialog_response (GtkDialog *dialog, int response, GMainLoop *loop)
{
	g_main_loop_quit (loop);
}
#endif

static void
location_added (RBURIDialog *dialog,
		const char  *uri,
		gpointer     user_data)
{
	g_message ("URI selected was: %s", uri);
}

int main (int argc, char **argv)
{
	GtkWidget *dialog;

#if GTK_MAJOR_VERSION >= 4
	g_autoptr(GMainLoop) loop = g_main_loop_new (NULL, FALSE);
	gtk_init ();
#else
	gtk_init (&argc, &argv);
#endif
	rb_file_helpers_init ();

	dialog = rb_uri_dialog_new ("Dialog title", "dialog label");
	g_signal_connect (G_OBJECT (dialog), "location-added",
			  G_CALLBACK (location_added), NULL);

#if GTK_MAJOR_VERSION >= 4
	g_signal_connect (dialog, "response", G_CALLBACK (dialog_response), loop);
	gtk_window_present (GTK_WINDOW (dialog));
	g_main_loop_run (loop);
	gtk_window_destroy (GTK_WINDOW (dialog));
#else
	gtk_dialog_run (GTK_DIALOG (dialog));
	gtk_widget_destroy (dialog);
#endif

	return 0;
}
