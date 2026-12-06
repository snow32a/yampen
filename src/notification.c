#include <gtk/gtk.h>
#include <globals.h>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif
GtkWidget* notifs_box = NULL;
void ClientNotificationCloseCB(GtkButton* btn, void* data) {
	gtk_widget_unparent(GTK_WIDGET(data));
}
void CreateDesktopNotification(char* title, char* body) {
#ifdef _WIN32
#else
	GNotification* notif = g_notification_new(title);
	g_notification_set_body(notif, body);
	g_application_send_notification(G_APPLICATION(global_app), NULL, notif);
#endif
}
#define WM_TRAY (WM_APP + 1)
void InitTray() {
#ifdef _WIN32
	NOTIFYICONDATAA nid = {.cbSize = sizeof nid};
	nid.hWnd = hwnd;
	nid.uID = 1;
	nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
	nid.uCallbackMessage = WM_TRAY;
	nid.hIcon = LoadIconA(NULL, IDI_APPLICATION);
	strncpy(nid.szTip, "Yampen", ARRAYSIZE(nid.szTip));
	Shell_NotifyIconW(NIM_ADD, &nid);

	nid.uVersion = NOTIFYICON_VERSION_4;
	Shell_NotifyIconW(NIM_SETVERSION, &nid);
#endif
}
typedef struct { GtkWidget *bar; GtkWidget* notif; gint64 start; double total_us; } Cooldown;

static gboolean tick(GtkWidget *w, GdkFrameClock *clock, gpointer data)
{
    Cooldown *cd = data;
    double f = 1.0 - (double)(g_get_monotonic_time() - cd->start) / cd->total_us;

    if (f <= 0.0) {
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(cd->bar), 0.0);
		gtk_widget_unparent(cd->notif);
        g_free(cd);
        return G_SOURCE_REMOVE;
    }
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(cd->bar), f);
    return G_SOURCE_CONTINUE;
}

void StartNotifCooldown(GtkWidget *bar, GtkWidget *notif, double seconds)
{
    Cooldown *cd = g_new(Cooldown, 1);
    cd->bar = bar;
    cd->start = g_get_monotonic_time();
	cd->notif = notif;
    cd->total_us = seconds * G_USEC_PER_SEC;
    gtk_widget_add_tick_callback(bar, tick, cd, NULL);
}
GtkWidget* CreateClientNotification(GtkWidget* overlay, char* title,
									GtkWidget* content) {
	if(!notifs_box){
	notifs_box = gtk_box_new(GTK_ORIENTATION_VERTICAL,2);
	gtk_widget_set_halign(notifs_box, GTK_ALIGN_END);
	gtk_widget_set_valign(notifs_box, GTK_ALIGN_END);
	gtk_overlay_add_overlay(GTK_OVERLAY(overlay), notifs_box);
	}
	GtkWidget* notifbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);

	GtkWidget *bar = gtk_progress_bar_new();
	gtk_widget_add_css_class(bar, "cooldown");
	gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar), 1.0);
	StartNotifCooldown(bar,notifbox,10);

	GtkWidget* headerbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
	gtk_widget_set_hexpand(headerbox, 1);
	gtk_widget_add_css_class(notifbox, "client-notif");
	GtkWidget* label = gtk_label_new(title);
	gtk_widget_add_css_class(label, "bold");
	gtk_widget_set_hexpand(label, 1);
	gtk_box_append(GTK_BOX(headerbox), label);
	g_object_set_data(G_OBJECT(headerbox), "label", label);

	GtkWidget* close = gtk_button_new_from_icon_name("window-close-symbolic");
	gtk_widget_add_css_class(close, "flat");
	gtk_widget_add_css_class(close, "circular");
	g_signal_connect(close, "clicked", G_CALLBACK(ClientNotificationCloseCB),
					 notifbox);
	gtk_box_append(GTK_BOX(headerbox), close);

	gtk_box_append(GTK_BOX(notifbox), bar);
	gtk_box_append(GTK_BOX(notifbox), headerbox);
	GtkWidget* bodybox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL,0);
	gtk_widget_set_margin_start(bodybox, 8);
	gtk_widget_set_margin_end(bodybox, 8);
	gtk_widget_set_margin_bottom(bodybox, 8);
	gtk_box_append(GTK_BOX(bodybox), content);
	gtk_box_append(GTK_BOX(notifbox), bodybox);

	gtk_widget_set_margin_end(notifbox, 16);
	gtk_widget_set_margin_bottom(notifbox, 16);

	gtk_box_prepend(GTK_BOX(notifs_box), notifbox);
	
	return notifbox;
}