#include <gtk/gtk.h>
#include <imwnd.h>
#include <chatwnd.h>
#include <mention_popover.h>

void MentionPopoverHide(MentionPayload* payload) {
	payload->count = 0;

	if (payload->popover)
		gtk_popover_popdown(GTK_POPOVER(payload->popover));
}

void MentionPopoverClose(MentionPayload* payload) {
	MentionPopoverHide(payload);
	if (!payload->mark)
		return;

	GtkTextMark* mark = payload->mark;
	gtk_text_buffer_delete_mark(payload->buf, mark);
	payload->mark = NULL;
}


void MentionPopoverSelect(MentionPayload* payload, guint i) {
	if (payload->count == 0 || i >= payload->count)
		return;

	if (payload->sel < payload->count)
		gtk_widget_remove_css_class(payload->btns[payload->sel], "emoji-sel");

	payload->sel = i;

	gtk_widget_add_css_class(payload->btns[payload->sel], "emoji-sel");
}

void MentionPopoverInsert(MentionPayload* payload, const char* emoji) {
	if (!payload->mark || gtk_text_mark_get_deleted(payload->mark) || !emoji)
		return;

	GtkTextMark* mark = payload->mark;
	payload->mark = NULL; // really drop it first this time
	MentionPopoverHide(payload);

	GtkTextIter s, e;
	gtk_text_buffer_get_iter_at_mark(payload->buf, &s, mark);
	gtk_text_buffer_get_iter_at_mark(payload->buf, &e,
									 gtk_text_buffer_get_insert(payload->buf));

	gtk_text_buffer_begin_user_action(payload->buf);
	gtk_text_buffer_delete(payload->buf, &s, &e);

	char mention_wrapped[strlen(emoji) + 5];
	sprintf(mention_wrapped, "<@%s> ", emoji);
	gtk_text_buffer_insert(payload->buf, &s, mention_wrapped, -1);
	gtk_text_buffer_end_user_action(payload->buf);

	gtk_text_buffer_delete_mark(payload->buf, mark);
}

void MentionPopoverPick(GtkButton* btn, gpointer data) {
	MentionPayload* payload = data;

	const char* uid = g_object_get_data(G_OBJECT(btn), "user_id");

	MentionPopoverInsert(payload, uid);
}

int MentionPopoverPopulate(MentionPayload* payload, const char* query) {
	GtkWidget* c;
	while ((c = gtk_widget_get_first_child(payload->box)))
		gtk_box_remove(GTK_BOX(payload->box), c);

	payload->count = 0;

	char* needle = g_ascii_strdown(query, -1);
	int n = 0;

	YampUser** members;
	int n_members = 0;
	if (currentChannel->type == YAMP_GC || currentChannel->type == YAMP_DM) {
		members = currentChannel->people;
		n_members = currentChannel->npeople;
	}

	for (int i = 0; i < n_members && n < 8; i++) {
		// a safer version of the display name, null checks and uses the
		// username if so
		char* safe_dpyname = members[i]->displayname ? members[i]->displayname
													 : members[i]->username;

		if (!(strstr(safe_dpyname, needle) ||
			  strstr(members[i]->username, needle)))
			continue;

		GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

		GtkWidget* lb = gtk_label_new(safe_dpyname);

		gtk_label_set_xalign(GTK_LABEL(lb), 0);
		gtk_box_append(GTK_BOX(box), lb);

		GtkWidget* btn = gtk_button_new();

		gtk_button_set_child(GTK_BUTTON(btn), box);
		gtk_widget_add_css_class(btn, "flat");
		gtk_widget_set_focusable(btn, FALSE);
		gtk_widget_set_focus_on_click(btn, FALSE);

		g_object_set_data_full(G_OBJECT(btn), "user_id", dup0(members[i]->id),
							   free);

		g_signal_connect(btn, "clicked", G_CALLBACK(MentionPopoverPick),
						 payload);

		gtk_box_append(GTK_BOX(payload->box), btn);

		payload->btns[n++] = btn;
	}

	g_free(needle);

	payload->count = n;
	payload->sel = 0;

	if (n)
		gtk_widget_add_css_class(payload->btns[0], "emoji-sel");

	return n;
}

char* MentionPopoverQuery(MentionPayload* payload) {
	if (!payload->mark || gtk_text_mark_get_deleted(payload->mark))
		return NULL;

	GtkTextIter colon, from, cur;

	gtk_text_buffer_get_iter_at_mark(payload->buf, &colon, payload->mark);

	gtk_text_buffer_get_iter_at_mark(payload->buf, &cur,
									 gtk_text_buffer_get_insert(payload->buf));

	if (gtk_text_iter_get_char(&colon) != '@' ||
		gtk_text_iter_compare(&cur, &colon) <= 0)
		return NULL;

	from = colon;
	gtk_text_iter_forward_char(&from);

	char* q = gtk_text_buffer_get_text(payload->buf, &from, &cur, FALSE);

	for (const char* p = q; *p; p++) {
		if (g_ascii_isspace(*p) || *p == '@') {
			g_free(q);
			return NULL;
		}
	}

	return q;
}

void MentionPopoverUpdate(MentionPayload* payload) {
	if (!payload->mark)
		return;

	char* q = MentionPopoverQuery(payload);

	if (!q) {
		MentionPopoverClose(payload);
		return;
	}

	if (MentionPopoverPopulate(payload, q) == 0) {
		MentionPopoverHide(payload);
		g_free(q);
		return;
	}

	g_free(q);

	GtkTextIter cur;

	gtk_text_buffer_get_iter_at_mark(payload->buf, &cur,
									 gtk_text_buffer_get_insert(payload->buf));

	GdkRectangle r;

	gtk_text_view_get_iter_location(payload->tv, &cur, &r);

	gtk_text_view_buffer_to_window_coords(payload->tv, GTK_TEXT_WINDOW_WIDGET,
										  r.x, r.y, &r.x, &r.y);

	gtk_popover_set_pointing_to(GTK_POPOVER(payload->popover), &r);

	gtk_popover_popup(GTK_POPOVER(payload->popover));
}

void MentionPopoverOnChanged(GtkTextBuffer* buf, gpointer data) {
	MentionPayload* payload = data;
	MentionPopoverUpdate(payload);
}

void MentionPopoverOnCursor(GObject* obj, GParamSpec* pspec, gpointer data) {
	MentionPayload* payload = data;
	MentionPopoverUpdate(payload);
}

void MentionPopoverInit(MentionPayload* payload, GtkTextView* tv) {
	payload->tv = tv;
	payload->buf = gtk_text_view_get_buffer(tv);

	payload->popover = gtk_popover_new();

	gtk_widget_set_size_request(payload->popover,
								gtk_widget_get_width(GTK_WIDGET(tv)), -1);

	gtk_widget_set_parent(payload->popover,
						  gtk_widget_get_parent(GTK_WIDGET(tv)));
	gtk_widget_set_halign(payload->popover, GTK_ALIGN_START);

	gtk_popover_set_autohide(GTK_POPOVER(payload->popover), FALSE); // no grab

	gtk_popover_set_has_arrow(GTK_POPOVER(payload->popover), FALSE);

	gtk_popover_set_position(GTK_POPOVER(payload->popover), GTK_POS_TOP);

	gtk_widget_set_focusable(payload->popover, FALSE);

	payload->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);

	gtk_popover_set_child(GTK_POPOVER(payload->popover), payload->box);

	payload->mark = NULL;
	payload->count = 0;
	payload->sel = 0;

	g_signal_connect(payload->buf, "changed",
					 G_CALLBACK(MentionPopoverOnChanged), payload);

	g_signal_connect(payload->buf, "notify::cursor-position",
					 G_CALLBACK(MentionPopoverOnCursor), payload);
}