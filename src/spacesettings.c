#include <gtk/gtk.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <globals.h>
#include <yamp.h>
#include "hashtables.h"
#include <avatar.h>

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

static void PageMargins(GtkWidget* page) {
	gtk_widget_set_margin_top(page, 10);
	gtk_widget_set_margin_bottom(page, 10);
	gtk_widget_set_margin_start(page, 10);
	gtk_widget_set_margin_end(page, 10);
}

static GtkWidget* PageTitle(const char* text) {
	GtkWidget* title = gtk_label_new(NULL);
	char* esc = g_markup_escape_text(text, -1);
	char* mk = g_strdup_printf(
		"<span size=\"large\" weight=\"bold\">%s</span>", esc);
	gtk_label_set_markup(GTK_LABEL(title), mk);
	gtk_widget_set_halign(title, GTK_ALIGN_START);
	g_free(mk);
	g_free(esc);
	return title;
}

static gboolean IsOwner(YampSpace* s) {
	return s->owner && curUserID && strcmp(s->owner, curUserID) == 0;
}

// owner = everything, otherwise the union of the user's own roles
static YampPerms MyPerms(YampSpace* s) {
	if (IsOwner(s))
		return ~0ULL;
	YampPerms m = 0;
	for (int i = 0; i < s->nOwnRoles; i++)
		m |= s->ownRoles[i]->perms;
	return m;
}

static int MyTopIdx(YampSpace* s) {
	if (IsOwner(s))
		return INT_MAX;
	int top = 0;
	for (int i = 0; i < s->nOwnRoles; i++)
		if (s->ownRoles[i]->idx > top)
			top = s->ownRoles[i]->idx;
	return top;
}

static gboolean CanManageRoles(YampSpace* s) {
	return YAMP_HAS_PERM(MyPerms(s), YAMP_PERM_MANAGE_ROLES);
}

static YampRole* FindRole(YampSpace* s, const char* id) {
	if (!s || !id)
		return NULL;
	for (int i = 0; i < s->nRoles; i++)
		if (strcmp(s->roles[i]->id, id) == 0)
			return s->roles[i];
	return NULL;
}

typedef struct {
	GtkWidget* dpyname;
	GtkWidget* desc;
	GtkWidget* applybtn;
	GtkWidget* icon;
	GtkWidget* banner;

	char* space_id;
	int space_type;
	char* orig_dpyname;
	char* orig_desc;
	char* new_icon_path;
	char* new_banner_path;

	// file dialogs can outlive the window, so the payload is refcounted
	int refs;
	gboolean closed;
} SpaceCustomPayload;

typedef struct {
	char* space_id;
	int space_type;
	gboolean is_banner;
} SpaceUploadCtx;

static YampSpace NewSpaceUpdate(const char* id) {
	YampSpace s = {0};
	g_strlcpy(s.id, id ? id : "", sizeof s.id);
	s.name = YAMP_UNCHANGED;
	s.displayname = YAMP_UNCHANGED;
	s.description = YAMP_UNCHANGED;
	s.icon = YAMP_UNCHANGED;
	s.banner = YAMP_UNCHANGED;
	s.owner = YAMP_UNCHANGED;
	s.type = (int)YAMP_UNCHANGED;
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
	if (p->closed)
		return;
	char* dn = SpaceNormalize(gtk_editable_get_text(GTK_EDITABLE(p->dpyname)));
	char* ds = SpaceReadDescription(p);

	gboolean changed = g_strcmp0(dn, p->orig_dpyname) != 0 ||
					   g_strcmp0(ds, p->orig_desc) != 0 || p->new_icon_path ||
					   p->new_banner_path;
	gtk_widget_set_sensitive(p->applybtn, changed);

	g_free(dn);
	g_free(ds);
}

static void SpaceCustomChanged(GtkWidget* w, gpointer data) {
	SpaceCustomRefresh(data);
}

static void SpaceCustomUnref(SpaceCustomPayload* p) {
	if (--p->refs > 0)
		return;
	g_free(p->space_id);
	g_free(p->orig_dpyname);
	g_free(p->orig_desc);
	g_free(p->new_icon_path);
	g_free(p->new_banner_path);
	g_free(p);
}

static void SpaceCustomFree(GtkWidget* w, gpointer data) {
	SpaceCustomPayload* p = data;
	p->closed = TRUE;
	SpaceCustomUnref(p);
}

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
	if (path && !p->closed) {
		g_free(p->new_icon_path);
		p->new_icon_path = path;
		gtk_image_set_from_file(GTK_IMAGE(p->icon), path);
		gtk_image_set_pixel_size(GTK_IMAGE(p->icon), 80);
		SpaceCustomRefresh(p);
	} else {
		g_free(path);
	}
	SpaceCustomUnref(p);
}

static void OnSpaceBannerChosen(GObject* src, GAsyncResult* res,
								gpointer data) {
	SpaceCustomPayload* p = data;
	char* path = FinishPick(src, res);
	if (path && !p->closed) {
		g_free(p->new_banner_path);
		p->new_banner_path = path;
		gtk_picture_set_filename(GTK_PICTURE(p->banner), path);
		SpaceCustomRefresh(p);
	} else {
		g_free(path);
	}
	SpaceCustomUnref(p);
}

static void OnSpaceIconClicked(GtkGestureClick* g, int n, double x, double y,
							   gpointer data) {
	SpaceCustomPayload* p = data;
	p->refs++;
	PickImage(p->icon, "Choose space icon", OnSpaceIconChosen, p);
}

static void OnSpaceBannerClicked(GtkGestureClick* g, int n, double x, double y,
								 gpointer data) {
	SpaceCustomPayload* p = data;
	p->refs++;
	PickImage(p->banner, "Choose space banner", OnSpaceBannerChosen, p);
}

// NOTE: runs on the upload worker thread, never touch GTK here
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

static void BuildCustomizationPage(GtkWidget* page, const char* space_id) {
	SpaceCustomPayload* p = g_new0(SpaceCustomPayload, 1);
	p->refs = 1; // dropped when the page is destroyed
	p->space_id = g_strdup(space_id);

	YampSpace* sp = GetSpaceObject(space_id);
	if (sp) {
		p->space_type = sp->type;
		p->orig_dpyname = SpaceNormalize(sp->displayname);
		p->orig_desc = SpaceNormalize(sp->description);
	}

	PageMargins(page);

	GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_widget_set_vexpand(content, TRUE);
	gtk_widget_set_halign(content, GTK_ALIGN_START);
	gtk_widget_set_size_request(content, 300, -1);

	gtk_box_append(GTK_BOX(content), PageTitle("Space Customization"));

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
	g_signal_connect(bannerclick, "released", G_CALLBACK(OnSpaceBannerClicked),
					 p);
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
			gtk_text_view_get_buffer(GTK_TEXT_VIEW(descentry)), p->orig_desc,
			-1);

	gtk_box_append(GTK_BOX(page), content);

	GtkWidget* btnbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_halign(btnbox, GTK_ALIGN_END);
	GtkWidget* applybtn = gtk_button_new_with_label("Apply");
	gtk_widget_set_sensitive(applybtn, FALSE);
	g_signal_connect(applybtn, "clicked", G_CALLBACK(SpaceCustomApply), p);
	gtk_box_append(GTK_BOX(btnbox), applybtn);
	gtk_box_append(GTK_BOX(page), btnbox);
	p->applybtn = applybtn;

	// only editable by people who may manage the space
	if (sp && !YAMP_HAS_PERM(MyPerms(sp), YAMP_PERM_MANAGE_SPACE)) {
		gtk_widget_set_sensitive(dpyname, FALSE);
		gtk_widget_set_sensitive(descentry, FALSE);
		gtk_widget_set_sensitive(icon, FALSE);
		gtk_widget_set_sensitive(banner, FALSE);
	}

	g_signal_connect(p->dpyname, "changed", G_CALLBACK(SpaceCustomChanged), p);
	g_signal_connect(gtk_text_view_get_buffer(GTK_TEXT_VIEW(descentry)),
					 "changed", G_CALLBACK(SpaceCustomChanged), p);
	g_signal_connect(page, "destroy", G_CALLBACK(SpaceCustomFree), p);
}

typedef struct {
	char* space_id;
	char* role_id;
	YampPerms edit;
	GtkWidget* list;
	GtkWidget* name_entry;
	GtkWidget* save_btn;
	GtkWidget* delete_btn;
	GtkWidget* create_btn;
	GtkWidget* admin_switch;
	GtkWidget* switches[64];
	gboolean loading;
	gboolean rebuilding;
} RolesPayload;

static RolesPayload* g_roles_active = NULL;

static gboolean RoleBelowTop(YampSpace* s, YampRole* r) {
	return r->idx < MyTopIdx(s);
}

static gboolean CanEditPerms(YampSpace* s, YampRole* r) {
	return CanManageRoles(s) && (RoleBelowTop(s, r));
}

static gboolean CanEditStructure(YampSpace* s, YampRole* r) {
	return CanManageRoles(s) && r->idx > 0 && RoleBelowTop(s, r);
}

static gboolean RolesResyncIdle(gpointer d);

static void SpaceSettings_RolesRefreshSave(RolesPayload* p) {
	if (p->loading)
		return;
	YampSpace* sp = GetSpaceObject(p->space_id);
	YampRole* r = sp ? FindRole(sp, p->role_id) : NULL;
	gboolean dirty = FALSE;
	if (r) {
		char* nm =
			SpaceNormalize(gtk_editable_get_text(GTK_EDITABLE(p->name_entry)));
		dirty = p->edit != r->perms || (nm && g_strcmp0(nm, r->name) != 0);
		g_free(nm);
		dirty = dirty && CanEditPerms(sp, r);
	}
	gtk_widget_set_sensitive(p->save_btn, dirty);
}

static void SpaceSettings_OnRoleNameChanged(GtkEditable* e, gpointer data) {
	SpaceSettings_RolesRefreshSave(data);
}

static gboolean OnPermToggled(GtkSwitch* sw, gboolean state, gpointer data) {
	RolesPayload* p = data;
	if (p->loading)
		return FALSE;
	int i = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(sw), "perm-idx"));
	YampPerms flag =
		i < 0 ? YAMP_PERM_ADMINISTRATOR : YAMP_PermissionsInfo[i].flag;
	if (state)
		p->edit |= flag;
	else
		p->edit &= ~flag;
	SpaceSettings_RolesRefreshSave(p);
	return FALSE;
}

static void SpaceSettings_RolesLoadRole(RolesPayload* p, YampRole* r) {
	YampSpace* sp = GetSpaceObject(p->space_id);
	if (!sp || !r)
		return;
	YampPerms mine = MyPerms(sp);
	gboolean perm_ok = CanEditPerms(sp, r);
	gboolean struct_ok = CanEditStructure(sp, r);

	p->loading = TRUE;
	p->edit = r->perms;
	gtk_editable_set_text(GTK_EDITABLE(p->name_entry), r->name ? r->name : "");
	gtk_widget_set_sensitive(p->name_entry, struct_ok);
	gtk_widget_set_sensitive(p->delete_btn, struct_ok);

	for (size_t i = 0; i < YAMP_PERMISSION_COUNT; i++) {
		YampPerms f = YAMP_PermissionsInfo[i].flag;
		gtk_switch_set_active(GTK_SWITCH(p->switches[i]), (r->perms & f) == f);
		gtk_widget_set_sensitive(p->switches[i],
								 perm_ok && YAMP_HAS_PERM(mine, f));
	}
	p->loading = FALSE;
	gtk_widget_set_sensitive(p->save_btn, FALSE);
}

static void OnRoleSelected(GtkListBox* box, GtkListBoxRow* row,
						   gpointer data) {
	RolesPayload* p = data;
	if (p->rebuilding || !row)
		return;
	const char* rid = g_object_get_data(G_OBJECT(row), "role-id");
	g_free(p->role_id);
	p->role_id = g_strdup(rid);
	YampSpace* sp = GetSpaceObject(p->space_id);
	SpaceSettings_RolesLoadRole(p, FindRole(sp, rid));
}

static GdkContentProvider* RoleRow_OnPrepare(GtkDragSource* src, double x,
											 double y, gpointer data) {
	GtkWidget* row = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(src));
	GValue v = G_VALUE_INIT;
	g_value_init(&v, GTK_TYPE_LIST_BOX_ROW);
	g_value_set_object(&v, row);
	GdkContentProvider* cp = gdk_content_provider_new_for_value(&v);
	g_value_unset(&v);
	return cp;
}

static void RoleRow_OnDragBegin(GtkDragSource* src, GdkDrag* drag,
								gpointer data) {
	GtkWidget* row = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(src));
	GdkPaintable* pt = gtk_widget_paintable_new(row); // row snapshot as icon
	gtk_drag_source_set_icon(src, pt, 0, 0);
	g_object_unref(pt);
}

static gboolean RoleRow_OnDrop(GtkDropTarget* dt, const GValue* v, double x,
							   double y, gpointer data) {
	RolesPayload* p = data;
	GtkWidget* dragged = GTK_WIDGET(g_value_get_object(v));
	GtkWidget* target =
		gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(dt));
	if (dragged == target)
		return FALSE;

	YampSpace* sp = GetSpaceObject(p->space_id);
	YampRole* d = FindRole(sp, g_object_get_data(G_OBJECT(dragged), "role-id"));
	YampRole* t = FindRole(sp, g_object_get_data(G_OBJECT(target), "role-id"));
	if (!d || !t || !CanEditStructure(sp, d) || !CanEditStructure(sp, t))
		return FALSE;
	
	YAMPUpdateRole(mainsock,sp->id,d->id,NULL,t->idx,NULL,NULL,NULL);
	return TRUE;
}

static void RoleRow_Setup(GtkListBoxRow* row, RolesPayload* p,
						  gboolean draggable) {
	if (draggable) {
		GtkDragSource* ds = gtk_drag_source_new();
		gtk_drag_source_set_actions(ds, GDK_ACTION_MOVE);
		g_signal_connect(ds, "prepare", G_CALLBACK(RoleRow_OnPrepare), NULL);
		g_signal_connect(ds, "drag-begin", G_CALLBACK(RoleRow_OnDragBegin),
						 NULL);
		gtk_widget_add_controller(GTK_WIDGET(row), GTK_EVENT_CONTROLLER(ds));
	}
	GtkDropTarget* dt =
		gtk_drop_target_new(GTK_TYPE_LIST_BOX_ROW, GDK_ACTION_MOVE);
	g_signal_connect(dt, "drop", G_CALLBACK(RoleRow_OnDrop), p);
	gtk_widget_add_controller(GTK_WIDGET(row), GTK_EVENT_CONTROLLER(dt));
}

static void RolesRebuild(RolesPayload* p) {
	YampSpace* sp = GetSpaceObject(p->space_id);
	if (!sp)
		return;

	p->rebuilding = TRUE;
	GtkWidget* c;
	while ((c = gtk_widget_get_first_child(p->list)))
		gtk_list_box_remove(GTK_LIST_BOX(p->list), c);

	GtkListBoxRow* want = NULL;
	GtkListBoxRow* first = NULL;
	for (int i = sp->nRoles-1; i >= 0; i--) {
		YampRole* r = sp->roles[i];
		GtkWidget* row = gtk_list_box_row_new();
		GtkWidget* lbl = gtk_label_new(r->name);
		gtk_widget_set_halign(lbl, GTK_ALIGN_START);
		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), lbl);
		g_object_set_data_full(G_OBJECT(row), "role-id", g_strdup(r->id),
							   g_free);
		RoleRow_Setup(GTK_LIST_BOX_ROW(row), p, CanEditStructure(sp, r));
		gtk_list_box_append(GTK_LIST_BOX(p->list), row);
		if (!first)
			first = GTK_LIST_BOX_ROW(row);
		if (p->role_id && strcmp(p->role_id, r->id) == 0)
			want = GTK_LIST_BOX_ROW(row);
	}

	gtk_widget_set_sensitive(p->create_btn, CanManageRoles(sp));
	gtk_widget_set_sensitive(p->name_entry, CanManageRoles(sp));
	gtk_widget_set_sensitive(p->delete_btn, CanManageRoles(sp));

	GtkListBoxRow* sel = want ? want : first;
	if (sel)
		gtk_list_box_select_row(GTK_LIST_BOX(p->list), sel);
	p->rebuilding = FALSE;

	if (sel) {
		const char* rid = g_object_get_data(G_OBJECT(sel), "role-id");
		if (!p->role_id || strcmp(p->role_id, rid) != 0) {
			g_free(p->role_id);
			p->role_id = g_strdup(rid);
		}
		SpaceSettings_RolesLoadRole(p, FindRole(sp, p->role_id));
	}
}

static gboolean RolesResyncIdle(gpointer d) {
	if (g_roles_active)
		RolesRebuild(g_roles_active);
	return G_SOURCE_REMOVE;
}

static void OnCreateRoleClicked(GtkButton* btn, RolesPayload* p) {
	YAMPCreateRole(mainsock, p->space_id, "New Role", -1, 0, NULL,
				   NULL);
}

static void OnRoleSave(GtkButton* btn, RolesPayload* p) {
	YampSpace* sp = GetSpaceObject(p->space_id);
	YampRole* r = FindRole(sp, p->role_id);
	if (!r)
		return;
	char* nm = SpaceNormalize(gtk_editable_get_text(GTK_EDITABLE(p->name_entry)));
	gboolean name_changed = nm && g_strcmp0(nm, r->name) != 0;
	gboolean perms_changed = p->edit != r->perms;
	if (name_changed || perms_changed)
		YAMPUpdateRole(mainsock, p->space_id, p->role_id,
					   name_changed ? nm : NULL, -1,
					   perms_changed ? &p->edit : NULL, NULL, NULL);
	g_free(nm);
	gtk_widget_set_sensitive(GTK_WIDGET(btn), FALSE);
}

typedef struct {
	char* space_id;
	char* role_id;
} DeleteCtx;

static void OnDeleteAnswered(GObject* src, GAsyncResult* res, gpointer data) {
	DeleteCtx* c = data;
	GError* err = NULL;
	int choice =
		gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, &err);
	g_clear_error(&err);
	if (choice == 1)
		YAMPDeleteRole(mainsock, c->space_id, c->role_id, NULL, NULL);
	g_free(c->space_id);
	g_free(c->role_id);
	g_free(c);
}

static void OnRoleDelete(GtkButton* btn, RolesPayload* p) {
	if (!p->role_id)
		return;
	DeleteCtx* c = g_new0(DeleteCtx, 1);
	c->space_id = g_strdup(p->space_id);
	c->role_id = g_strdup(p->role_id);

	GtkAlertDialog* dlg = gtk_alert_dialog_new("Delete this role?");
	gtk_alert_dialog_set_detail(
		dlg, "Members will lose the permissions it gave them.");
	const char* buttons[] = {"Cancel", "Delete", NULL};
	gtk_alert_dialog_set_buttons(dlg, buttons);
	gtk_alert_dialog_set_cancel_button(dlg, 0);
	gtk_alert_dialog_set_default_button(dlg, 0);
	gtk_alert_dialog_choose(dlg,
							GTK_WINDOW(gtk_widget_get_root(GTK_WIDGET(btn))),
							NULL, OnDeleteAnswered, c);
	g_object_unref(dlg);
}

static void RolesFree(GtkWidget* w, gpointer data) {
	RolesPayload* p = data;
	if (g_roles_active == p)
		g_roles_active = NULL;
	g_free(p->space_id);
	g_free(p->role_id);
	g_free(p);
}

static void BuildRolesPage(GtkWidget* page, const char* space_id) {
	YampSpace* space = GetSpaceObject(space_id);
	if (!space)
		return;

	RolesPayload* p = g_new0(RolesPayload, 1);
	p->space_id = g_strdup(space_id);

	PageMargins(page);

	GtkWidget* content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_widget_set_hexpand(content, TRUE);
	gtk_widget_set_vexpand(content, TRUE);

	// PANEL HOLDER
	GtkWidget* panelbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
	gtk_widget_set_hexpand(panelbox, TRUE);
	gtk_widget_set_vexpand(panelbox, TRUE);


	// LEFT (ROLE LIST) PANEL

	GtkWidget* rolepanel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_size_request(rolepanel, 220, -1);
	gtk_widget_set_vexpand(rolepanel, TRUE);

	p->create_btn = gtk_button_new_with_label("Create a role");
	g_signal_connect(p->create_btn, "clicked", G_CALLBACK(OnCreateRoleClicked),
					 p);
	gtk_box_append(GTK_BOX(rolepanel), p->create_btn);

	GtkWidget* list_scroll = gtk_scrolled_window_new();
	gtk_widget_set_vexpand(list_scroll, TRUE);
	p->list = gtk_list_box_new();
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(p->list),
									GTK_SELECTION_SINGLE);
	g_signal_connect(p->list, "row-selected", G_CALLBACK(OnRoleSelected), p);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(list_scroll), p->list);
	gtk_box_append(GTK_BOX(rolepanel), list_scroll);


	// RIGHT PANEL
	GtkWidget* right_panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_widget_set_hexpand(right_panel, TRUE);
	gtk_widget_set_vexpand(right_panel, TRUE);
	GtkWidget* right_panel_stack = gtk_stack_new();
	GtkWidget* r_p_switcher = gtk_stack_switcher_new();
	gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(r_p_switcher), GTK_STACK(right_panel_stack));

	gtk_box_append(GTK_BOX(right_panel),r_p_switcher);
	gtk_box_append(GTK_BOX(right_panel),right_panel_stack);

	// APPEARANCE TAB (RIGHT PANEL)
	GtkWidget* apprpanel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_widget_set_margin_top(apprpanel,10);
	gtk_stack_add_titled(GTK_STACK(right_panel_stack), apprpanel, "appr", "Appearance");

	gtk_widget_set_hexpand(apprpanel, TRUE);
	gtk_widget_set_vexpand(apprpanel, TRUE);

	p->name_entry = gtk_entry_new();
	gtk_entry_set_placeholder_text(GTK_ENTRY(p->name_entry), "Role name");
	g_signal_connect(p->name_entry, "changed", G_CALLBACK(SpaceSettings_OnRoleNameChanged),
					 p);
	gtk_box_append(GTK_BOX(apprpanel), p->name_entry);

	// PERMISSIONS TAB (RIGHT PANEL)
	GtkWidget* permpanel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
	gtk_widget_set_margin_top(permpanel,10);
	gtk_stack_add_titled(GTK_STACK(right_panel_stack), permpanel, "perm", "Permissions");

	gtk_widget_set_hexpand(permpanel, TRUE);
	gtk_widget_set_vexpand(permpanel, TRUE);

	GtkWidget* perm_scroll = gtk_scrolled_window_new();
	gtk_widget_set_hexpand(perm_scroll, TRUE);
	gtk_widget_set_vexpand(perm_scroll, TRUE);
	GtkWidget* perm_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
	gtk_widget_set_hexpand(perm_list, TRUE);
	gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(perm_scroll), perm_list);
	gtk_box_append(GTK_BOX(permpanel), perm_scroll);

	const char* last_cat = NULL;
	for (size_t i = 0; i < YAMP_PERMISSION_COUNT; i++) {
		const YampPermInfo* info = &YAMP_PermissionsInfo[i];
		if (!last_cat || strcmp(last_cat, info->category) != 0) {
			GtkWidget* h = gtk_label_new(info->category);
			gtk_widget_add_css_class(h, "h2");
			gtk_widget_set_halign(h, GTK_ALIGN_CENTER);
			gtk_box_append(GTK_BOX(perm_list), h);
			last_cat = info->category;
		}
		GtkWidget* perm_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
		GtkWidget* title_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
		GtkWidget* sw = gtk_switch_new();
		GtkWidget* ptitle = gtk_label_new(info->name);
		gtk_widget_add_css_class(ptitle, "bold");
		GtkWidget* desc = gtk_label_new(info->description);
		gtk_widget_set_halign(desc, GTK_ALIGN_START);
		gtk_label_set_wrap(GTK_LABEL(desc), TRUE);
		gtk_label_set_xalign(GTK_LABEL(desc), 0.0f);
		gtk_box_append(GTK_BOX(title_box), sw);
		gtk_box_append(GTK_BOX(title_box), ptitle);
		gtk_box_append(GTK_BOX(perm_box),
					   gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
		gtk_box_append(GTK_BOX(perm_box), title_box);
		gtk_box_append(GTK_BOX(perm_box), desc);
		gtk_box_append(GTK_BOX(perm_list), perm_box);

		p->switches[i] = sw;
		g_object_set_data(G_OBJECT(sw), "perm-idx", GINT_TO_POINTER((int)i));
		g_signal_connect(sw, "state-set", G_CALLBACK(OnPermToggled), p);
	}


	GtkWidget* btnbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
	gtk_widget_set_halign(btnbox, GTK_ALIGN_END);
	p->delete_btn = gtk_button_new_with_label("Delete role");
	gtk_widget_add_css_class(p->delete_btn, "destructive-action");
	g_signal_connect(p->delete_btn, "clicked", G_CALLBACK(OnRoleDelete), p);
	p->save_btn = gtk_button_new_with_label("Save");
	gtk_widget_add_css_class(p->save_btn, "suggested-action");
	gtk_widget_set_sensitive(p->save_btn, FALSE);
	g_signal_connect(p->save_btn, "clicked", G_CALLBACK(OnRoleSave), p);
	gtk_box_append(GTK_BOX(btnbox), p->delete_btn);
	gtk_box_append(GTK_BOX(btnbox), p->save_btn);
	gtk_box_append(GTK_BOX(right_panel), btnbox);

	gtk_box_append(GTK_BOX(panelbox), rolepanel);
	gtk_box_append(GTK_BOX(panelbox), right_panel);
	gtk_box_append(GTK_BOX(content), PageTitle("Roles"));
	gtk_box_append(GTK_BOX(content), panelbox);
	gtk_box_append(GTK_BOX(page), content);

	g_signal_connect(page, "destroy", G_CALLBACK(RolesFree), p);
	g_roles_active = p;
	RolesRebuild(p);
}

static void BuildPlaceholderPage(GtkWidget* page, const char* title,
								 const char* text) {
	PageMargins(page);
	gtk_box_append(GTK_BOX(page), PageTitle(title));
	GtkWidget* lbl = gtk_label_new(text);
	gtk_widget_set_halign(lbl, GTK_ALIGN_START);
	gtk_label_set_wrap(GTK_LABEL(lbl), TRUE);
	gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
	gtk_widget_add_css_class(lbl, "dim-label");
	gtk_box_append(GTK_BOX(page), lbl);
}

void LaunchSpaceSettings(char* space_id) {
	if (!GetSpaceObject(space_id))
		return;

	GtkWidget* wnd = gtk_application_window_new(global_app);
	gtk_window_set_default_size(GTK_WINDOW(wnd), 800, 500);
	gtk_window_set_title(GTK_WINDOW(wnd), "Space Settings");

	GtkWidget* pages[5];
	for (int i = 0; i < 5; i++) {
		pages[i] = gtk_box_new(GTK_ORIENTATION_VERTICAL, 5);
		gtk_widget_set_hexpand(pages[i], TRUE);
		gtk_widget_set_vexpand(pages[i], TRUE);
	}
	BuildCustomizationPage(pages[0], space_id);
	BuildPlaceholderPage(pages[1], "Configuration",
						 "Space configuration isn't available yet.");
	BuildRolesPage(pages[2], space_id);
	BuildPlaceholderPage(pages[3], "Invites",
						 "Invite management isn't available yet.");
	BuildPlaceholderPage(pages[4], "Ownership",
						 "Ownership transfer isn't available yet.");

	GtkWidget* stack = gtk_stack_new();
	gtk_stack_add_titled(GTK_STACK(stack), pages[0], "0", "Customization");
	gtk_stack_add_titled(GTK_STACK(stack), pages[1], "1", "Configuration");
	gtk_stack_add_titled(GTK_STACK(stack), pages[2], "2", "Roles");
	gtk_stack_add_titled(GTK_STACK(stack), pages[3], "3", "Invites");
	gtk_stack_add_titled(GTK_STACK(stack), pages[4], "4", "Ownership");

	GtkWidget* sw = gtk_stack_switcher_new();
	gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(sw), GTK_STACK(stack));
	gtk_orientable_set_orientation(GTK_ORIENTABLE(sw),
								   GTK_ORIENTATION_VERTICAL);

	GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_box_append(GTK_BOX(box), sw);
	gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_VERTICAL));
	gtk_box_append(GTK_BOX(box), stack);

	gtk_window_set_child(GTK_WINDOW(wnd), box);
	gtk_window_present(GTK_WINDOW(wnd));
}