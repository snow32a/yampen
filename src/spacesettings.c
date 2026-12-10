#include <gtk/gtk.h>
#include <string.h>
#include <globals.h>
#include <yamp.h>
#include "hashtables.h"
#include <avatar.h>

typedef struct {
	GtkWidget* dpyname;
	GtkWidget* desc;
	GtkWidget* applybtn;
	GtkWidget* icon;
	GtkWidget* banner;

	char* space_id;
	int   space_type;
	char* orig_dpyname;
	char* orig_desc;
	char* new_icon_path;
	char* new_banner_path;
} SpaceCustomPayload;

typedef struct {
	char* space_id;
	int   space_type;
	gboolean is_banner;
} SpaceUploadCtx;

static char* SpaceNormalize(const char* s) {
	if (!s)
		return NULL;
	char* c = g_strstrip(g_strdup(s));
	if (!*c) {
		g_free(c);
		return NULL;
	}
	return c;
}

static YampSpace NewSpaceUpdate(const char* id) {
	YampSpace s = {0};
	g_strlcpy(s.id, id ? id : "", sizeof s.id);
	s.name        = YAMP_UNCHANGED;
	s.displayname = YAMP_UNCHANGED;
	s.description = YAMP_UNCHANGED;
	s.icon        = YAMP_UNCHANGED;
	s.banner      = YAMP_UNCHANGED;
	s.owner       = YAMP_UNCHANGED;
	s.type        = (int)YAMP_UNCHANGED;
	return s;
}

static char* SpaceReadDescription(SpaceCustomPayload* p) {
	GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(p->desc));
	GtkTextIter start, end;
	gtk_text_buffer_get_bounds(buf, &start, &end);
	char* raw = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
	char* out = SpaceNormalize(raw);
	g_free(raw);
	return out;
}

static void SpaceCustomRefresh(SpaceCustomPayload* p) {
	char* dn = SpaceNormalize(gtk_editable_get_text(GTK_EDITABLE(p->dpyname)));
	char* ds = SpaceReadDescription(p);

	gboolean changed = g_strcmp0(dn, p->orig_dpyname) != 0 ||
					   g_strcmp0(ds, p->orig_desc) != 0 ||
					   p->new_icon_path || p->new_banner_path;
	gtk_widget_set_sensitive(p->applybtn, changed);

	g_free(dn);
	g_free(ds);
}

static void SpaceCustomChanged(GtkWidget* w, gpointer data) {
	SpaceCustomRefresh(data);
}

static void SpaceCustomFree(GtkWidget* w, gpointer data) {
	SpaceCustomPayload* p = data;
	g_free(p->space_id);
	g_free(p->orig_dpyname);
	g_free(p->orig_desc);
	g_free(p->new_icon_path);
	g_free(p->new_banner_path);
	g_free(p);
}

// icon picking

static void PickImage(GtkWidget* anchor, const char* title,
					  GAsyncReadyCallback cb, gpointer data) {
	GtkFileFilter* filter = gtk_file_filter_new();
	gtk_file_filter_set_name(filter, "Images");
	gtk_file_filter_add_mime_type(filter, "image/*");
	GListStore* filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
	g_list_store_append(filters, filter);
	g_object_unref(filter);

	GtkFileDialog* dlg = gtk_file_dialog_new();
	gtk_file_dialog_set_title(dlg, title);
	gtk_file_dialog_set_filters(dlg, G_LIST_MODEL(filters));
	g_object_unref(filters);

	GtkRoot* root = gtk_widget_get_root(anchor);
	gtk_file_dialog_open(dlg, GTK_WINDOW(root), NULL, cb, data);
	g_object_unref(dlg);
}

static char* FinishPick(GObject* src, GAsyncResult* res) {
	GError* err = NULL;
	GFile* file = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, &err);
	if (!file) {
		g_clear_error(&err);
		return NULL;
	}
	char* path = g_file_get_path(file);
	g_object_unref(file);
	return path;
}

static void OnSpaceIconChosen(GObject* src, GAsyncResult* res, gpointer data) {
	SpaceCustomPayload* p = data;
	char* path = FinishPick(src, res);
	if (!path)
		return;
	g_free(p->new_icon_path);
	p->new_icon_path = path;
	gtk_image_set_from_file(GTK_IMAGE(p->icon), path);
	gtk_image_set_pixel_size(GTK_IMAGE(p->icon), 80);
	SpaceCustomRefresh(p);
}

static void OnSpaceBannerChosen(GObject* src, GAsyncResult* res, gpointer data) {
	SpaceCustomPayload* p = data;
	char* path = FinishPick(src, res);
	if (!path)
		return;
	g_free(p->new_banner_path);
	p->new_banner_path = path;
	gtk_picture_set_filename(GTK_PICTURE(p->banner), path);
	SpaceCustomRefresh(p);
}

static void OnSpaceIconClicked(GtkGestureClick* g, int n, double x, double y,
							   gpointer data) {
	SpaceCustomPayload* p = data;
	PickImage(p->icon, "Choose space icon", OnSpaceIconChosen, p);
}

static void OnSpaceBannerClicked(GtkGestureClick* g, int n, double x, double y,
								 gpointer data) {
	SpaceCustomPayload* p = data;
	PickImage(p->banner, "Choose space banner", OnSpaceBannerChosen, p);
}

static void OnSpaceImageUploaded(char* url, int success, void* userdat) {
	SpaceUploadCtx* ctx = userdat;

	if (success && url) {
		YampSpace upd = NewSpaceUpdate(ctx->space_id);
		if (ctx->is_banner)
			upd.banner = url;
		else
			upd.icon = url;
		YAMPUpdateSpace(mainsock, &upd, NULL);
	} else {
		g_warning("Space %s upload failed", ctx->is_banner ? "banner" : "icon");
	}

	g_free(ctx->space_id);
	g_free(ctx);
}

static gboolean StartSpaceImageUpload(SpaceCustomPayload* p, const char* path,
									  gboolean is_banner) {
	unsigned char* data = NULL;
	gsize len = 0;
	GError* err = NULL;

	if (!g_file_get_contents(path, (gchar**)&data, &len, &err)) {
		g_warning("failed to read %s: %s", path, err->message);
		g_clear_error(&err);
		return FALSE;
	}

	gboolean uncertain = FALSE;
	char* ctype = g_content_type_guess(path, data, len, &uncertain);
	char* mime = g_content_type_get_mime_type(ctype);
	g_free(ctype);

	if (!mime || strncmp(mime, "image/", 6) != 0) {
		g_warning("%s isn't an image (%s)", path, mime ? mime : "unknown");
		g_free(mime);
		g_free(data);
		return FALSE;
	}

	SpaceUploadCtx* ctx = g_new0(SpaceUploadCtx, 1);
	ctx->space_id = g_strdup(p->space_id);
	ctx->space_type = p->space_type;
	ctx->is_banner = is_banner;

	// YAMPUploadFile copies the buffer, so we can free ours right away
	YAMPUploadFile(mainsock, mime, data, (int)len, OnSpaceImageUploaded, ctx);
	g_free(mime);
	g_free(data);
	return TRUE;
}

// apply

static void SpaceCustomApply(GtkWidget* btn, gpointer data) {
	SpaceCustomPayload* p = data;

	char* dn = SpaceNormalize(gtk_editable_get_text(GTK_EDITABLE(p->dpyname)));
	char* ds = SpaceReadDescription(p);

	YampSpace upd = NewSpaceUpdate(p->space_id);
	gboolean text_changed = FALSE;

	if (g_strcmp0(dn, p->orig_dpyname)) {
		upd.displayname = dn; // NULL = explicit clear
		text_changed = TRUE;
	}
	if (g_strcmp0(ds, p->orig_desc)) {
		upd.description = ds;
		text_changed = TRUE;
	}
	if (text_changed)
		YAMPUpdateSpace(mainsock, &upd, NULL);

	if (p->new_icon_path)
		StartSpaceImageUpload(p, p->new_icon_path, FALSE);
	if (p->new_banner_path)
		StartSpaceImageUpload(p, p->new_banner_path, TRUE);

	g_free(p->orig_dpyname);
	p->orig_dpyname = dn;
	g_free(p->orig_desc);
	p->orig_desc = ds;
	g_clear_pointer(&p->new_icon_path, g_free);
	g_clear_pointer(&p->new_banner_path, g_free);

	SpaceCustomRefresh(p);
}

// pages

static void BuildCustomizationPage(GtkWidget* page, const char* space_id) {
	SpaceCustomPayload* p = g_new0(SpaceCustomPayload, 1);
	p->space_id = g_strdup(space_id);

	YampSpace* sp = GetSpaceObject(space_id);
	if (sp) {
		p->space_type = sp->type;
		p->orig_dpyname = SpaceNormalize(sp->displayname);
		p->orig_desc = SpaceNormalize(sp->description);
	}

	gtk_widget_set_margin_top(page, 10);
	gtk_widget_set_margin_bottom(page, 10);
	gtk_widget_set_margin_start(page, 10);
	gtk_widget_set_margin_end(page, 10);

	GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_widget_set_vexpand(content, TRUE);
	gtk_widget_set_halign(content, GTK_ALIGN_START);
	gtk_widget_set_size_request(content, 300, -1);

	GtkWidget* title = gtk_label_new(NULL);
	gtk_label_set_markup(
		GTK_LABEL(title),
		"<span size=\"large\" weight=\"bold\">Space Customization</span>");
	gtk_box_append(GTK_BOX(content), title);

	// banner & icon overlay
	GtkWidget* overlay = gtk_overlay_new();
	GtkWidget* base = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

	GtkWidget* banner = gtk_picture_new();
	gtk_picture_set_content_fit(GTK_PICTURE(banner), GTK_CONTENT_FIT_COVER);
	gtk_picture_set_can_shrink(GTK_PICTURE(banner), TRUE);
	gtk_widget_add_css_class(banner, "banner");
	gtk_widget_set_size_request(banner, -1, 100);
	gtk_widget_set_hexpand(banner, TRUE);
	gtk_widget_set_overflow(banner, GTK_OVERFLOW_HIDDEN);
	gtk_widget_set_cursor_from_name(banner, "pointer");
	gtk_box_append(GTK_BOX(base), banner);
	p->banner = banner;

	GtkWidget* spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_size_request(spacer, -1, 40);
	gtk_box_append(GTK_BOX(base), spacer);
	gtk_overlay_set_child(GTK_OVERLAY(overlay), base);

	GtkWidget* icon;
	if (sp && sp->icon && *sp->icon) {
		icon = gtk_image_new();
		char* url = ProcessAttachmentURL(sp->icon);
		LoadAvatarAsync(icon, url, NULL, 80);
		free(url);
	} else {
		icon = gtk_image_new_from_icon_name("image-x-generic-symbolic");
	}
	gtk_image_set_pixel_size(GTK_IMAGE(icon), 80);
	gtk_widget_add_css_class(icon, "avatar");
	gtk_widget_set_overflow(icon, GTK_OVERFLOW_HIDDEN);
	gtk_widget_set_halign(icon, GTK_ALIGN_START);
	gtk_widget_set_valign(icon, GTK_ALIGN_END);
	gtk_widget_set_margin_start(icon, 16);
	gtk_widget_set_cursor_from_name(icon, "pointer");
	gtk_overlay_add_overlay(GTK_OVERLAY(overlay), icon);
	p->icon = icon;

	GtkGesture* iconclick = gtk_gesture_click_new();
	g_signal_connect(iconclick, "released", G_CALLBACK(OnSpaceIconClicked), p);
	gtk_widget_add_controller(icon, GTK_EVENT_CONTROLLER(iconclick));

	GtkGesture* bannerclick = gtk_gesture_click_new();
	g_signal_connect(bannerclick, "released", G_CALLBACK(OnSpaceBannerClicked), p);
	gtk_widget_add_controller(banner, GTK_EVENT_CONTROLLER(bannerclick));

	gtk_box_append(GTK_BOX(content), overlay);

	GtkWidget* namelbl = gtk_label_new("Display name");
	gtk_label_set_xalign(GTK_LABEL(namelbl), 0.0f);
	gtk_widget_set_margin_start(namelbl, 16);
	gtk_widget_set_margin_top(namelbl, 8);
	gtk_box_append(GTK_BOX(content), namelbl);

	GtkWidget* dpyname = gtk_entry_new();
	gtk_widget_set_margin_start(dpyname, 16);
	gtk_widget_set_margin_end(dpyname, 16);
	if (sp && sp->name)
		gtk_entry_set_placeholder_text(GTK_ENTRY(dpyname), sp->name);
	if (p->orig_dpyname)
		gtk_editable_set_text(GTK_EDITABLE(dpyname), p->orig_dpyname);
	gtk_box_append(GTK_BOX(content), dpyname);
	p->dpyname = dpyname;

	GtkWidget* desclbl = gtk_label_new("Description");
	gtk_label_set_xalign(GTK_LABEL(desclbl), 0.0f);
	gtk_widget_set_margin_top(desclbl, 12);
	gtk_widget_set_margin_start(desclbl, 16);
	gtk_box_append(GTK_BOX(content), desclbl);

	GtkWidget* descscroll = gtk_scrolled_window_new();
	gtk_widget_set_margin_start(descscroll, 16);
	gtk_widget_set_margin_end(descscroll, 16);
	gtk_widget_set_size_request(descscroll, -1, 120);
	GtkWidget* descentry = gtk_text_view_new();
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(descentry), GTK_WRAP_WORD_CHAR);
	gtk_widget_set_hexpand(descentry, TRUE);
	gtk_widget_set_vexpand(descentry, TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(descscroll), descentry);
	gtk_box_append(GTK_BOX(content), descscroll);
	p->desc = descentry;

	if (p->orig_desc)
		gtk_text_buffer_set_text(
			gtk_text_view_get_buffer(GTK_TEXT_VIEW(descentry)), p->orig_desc, -1);

	gtk_box_append(GTK_BOX(page), content);

	GtkWidget* btnbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_halign(btnbox, GTK_ALIGN_END);
	GtkWidget* applybtn = gtk_button_new_with_label("Apply");
	gtk_widget_set_sensitive(applybtn, FALSE);
	g_signal_connect(applybtn, "clicked", G_CALLBACK(SpaceCustomApply), p);
	gtk_box_append(GTK_BOX(btnbox), applybtn);
	gtk_box_append(GTK_BOX(page), btnbox);
	p->applybtn = applybtn;

	g_signal_connect(p->dpyname, "changed", G_CALLBACK(SpaceCustomChanged), p);
	g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(descentry)),
					 "changed", G_CALLBACK(SpaceCustomChanged), p);
	g_signal_connect(page, "destroy", G_CALLBACK(SpaceCustomFree), p);
}

void LaunchSpaceSettings(char* space_id) {
	GtkWidget* wnd = gtk_application_window_new(global_app);
	gtk_window_set_default_size(GTK_WINDOW(wnd), 800, 500);
	gtk_window_set_title(GTK_WINDOW(wnd), "Space Settings");

	GtkWidget* pages[5];
	for (int i = 0; i < 5; i++)
		pages[i] = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
	gtk_widget_set_hexpand(pages[0], 1);
	gtk_widget_set_vexpand(pages[0], 1);
	BuildCustomizationPage(pages[0], space_id);

	GtkWidget* stack = gtk_stack_new();
	gtk_stack_add_titled(GTK_STACK(stack), pages[0], "0", "Customization");
	gtk_stack_add_titled(GTK_STACK(stack), pages[1], "1", "Configuration");
	gtk_stack_add_titled(GTK_STACK(stack), pages[2], "2", "Roles");
	gtk_stack_add_titled(GTK_STACK(stack), pages[3], "3", "Invites");
	gtk_stack_add_titled(GTK_STACK(stack), pages[4], "4", "Ownership");

	GtkWidget* sw = gtk_stack_switcher_new();
	gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(sw), GTK_STACK(stack));
	gtk_orientable_set_orientation(GTK_ORIENTABLE(sw), GTK_ORIENTATION_VERTICAL);

	GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_box_append(GTK_BOX(box), sw);
	gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
	gtk_box_append(GTK_BOX(box), stack);

	gtk_window_set_child(GTK_WINDOW(wnd), box);
	gtk_window_present(GTK_WINDOW(wnd));
}