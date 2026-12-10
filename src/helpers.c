#include <yamp.h>
#include <gtk/gtk.h>
char* JoinUsernames(YampUser** people, int n) {
	size_t len = 1;
	for (int i = 0; i < n; i++) {
		const char* nm = people[i]->displayname ? people[i]->displayname
												: people[i]->username;
		len += strlen(nm) + (i ? 2 : 0);
	}

	char* out = malloc(len);
	if (!out)
		return NULL;

	char* p = out;
	for (int i = 0; i < n; i++) {
		const char* nm = people[i]->displayname ? people[i]->displayname
												: people[i]->username;
		if (i) {
			*p++ = ',';
			*p++ = ' ';
		}
		size_t l = strlen(nm);
		memcpy(p, nm, l);
		p += l;
	}
	*p = '\0';
	return out;
}

void SetSpaceInitials(GtkWidget* lbl, const char* dpyname) {
	if (!dpyname)
		dpyname = "";
	char* initials = malloc(strlen(dpyname) + 1);
	int n = 0;
	if (*dpyname)
		initials[n++] = *dpyname;
	for (const char* c = dpyname; *c; c++) {
		if (*c == ' ' && c[1] && c[1] != ' ')
			initials[n++] = c[1];
	}
	initials[n] = '\0';
	gtk_label_set_text(GTK_LABEL(lbl), initials);

	int avail = 48 - 10;
	PangoLayout* layout = gtk_widget_create_pango_layout(lbl, initials);
	int textw, texth;
	pango_layout_get_pixel_size(layout, &textw, &texth);
	g_object_unref(layout);

	if (textw > avail) {
		double scale = (double)avail / (double)textw;
		if (scale < 0.4)
			scale = 0.4;
		PangoAttrList* attrs = pango_attr_list_new();
		pango_attr_list_insert(attrs, pango_attr_scale_new(scale));
		gtk_label_set_attributes(GTK_LABEL(lbl), attrs);
		pango_attr_list_unref(attrs);
	} else {
		gtk_label_set_attributes(GTK_LABEL(lbl), NULL);
	}
	free(initials);
}