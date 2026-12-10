#include <gem.h>
#include <gtk/gtk.h>
#include <stdlib.h>
#include <string.h>

#define GEM_DEFAULT_CSS                                                        \
	"popover.gem list row.menu_listboxrow { padding: 4px; }"                   \
	"popover.gem list row.menu_listboxrow:hover {"                             \
	"  background-color: @theme_selected_bg_color;"                            \
	"  color: @theme_selected_fg_color; }"

static void gem_install_css(void) {
	static gsize once = 0;
	if (g_once_init_enter(&once)) {
		GtkCssProvider* p = gtk_css_provider_new();
		gtk_css_provider_load_from_string(p, GEM_DEFAULT_CSS);
		gtk_style_context_add_provider_for_display(
			gdk_display_get_default(), GTK_STYLE_PROVIDER(p),
			GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
		g_object_unref(p); // display holds its own ref
		g_once_init_leave(&once, 1);
	}
}

GemMenuItem* gem_dup_menu_item(const GemMenuItem* item) {
	GemMenuItem* h = g_new0(GemMenuItem, 1);
	*h = *item; // copies idx/type/data
	h->icon = g_strdup(item->icon);
	h->lbl = g_strdup(item->lbl);
	return h;
}

static void gem_popover_destroyed(gpointer data, GObject* object) {
	GemMenu* menu = data;
	g_free(menu);
}

void gem_free_menu_item(GemMenuItem* item) {
	if (!item)
		return;
	g_free(item->icon);
	g_free(item->lbl);
	g_free(item);
}

static void gem_context_menu_cb(GtkListBox* lbox, GtkListBoxRow* row,
								GemMenu* menu) {
	GemMenuItem* item = g_object_get_data(G_OBJECT(row), "gem_item_obj");
	if (item && menu->cb)
		menu->cb(menu, item);
	gtk_popover_popdown(menu->popover);
}

GemMenu* gem_context_menu_new(GtkWidget* parent, GemMenuClickCB cb) {
	gem_install_css();
	GemMenu* menu = g_new0(GemMenu, 1);
	menu->cb = cb;

	GtkWidget* popover = gtk_popover_new();
	gtk_popover_set_has_arrow(GTK_POPOVER(popover), FALSE);
	gtk_widget_set_halign(popover,
						  GTK_ALIGN_START); // so it opens right/below the point
	gtk_widget_add_css_class(popover, "gem");
	gtk_widget_set_parent(popover, parent);
	menu->popover = GTK_POPOVER(popover);

	g_object_weak_ref(G_OBJECT(popover), gem_popover_destroyed, menu);

	GtkWidget* list = gtk_list_box_new();

	gtk_widget_set_focusable(list, FALSE);
	gtk_widget_set_can_focus(list, FALSE);
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(list), TRUE);
	g_signal_connect(list, "row-activated", G_CALLBACK(gem_context_menu_cb),
					 menu);
	gtk_popover_set_child(GTK_POPOVER(popover), list);
	menu->lbox = GTK_LIST_BOX(list);
	return menu;
}

void gem_context_menu_free(GemMenu* menu) {
	gtk_widget_unparent(GTK_WIDGET(menu->popover));
}

void gem_context_menu_popup(GemMenu* menu, double x, double y) {
	GdkRectangle r = {(int)x, (int)y, 1, 1};
	gtk_popover_set_pointing_to(menu->popover, &r);
	gtk_popover_popup(menu->popover);
}

void gem_insert_item(GemMenu* menu, GemMenuItem* item) {
	GtkWidget* row = gtk_list_box_row_new();

	switch (item->type) {
	case GEM_ITEM_NORMAL: {
		GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
		GtkWidget* icon = item->icon ? gtk_image_new_from_icon_name(item->icon)
									 : gtk_image_new();
		gtk_image_set_pixel_size(GTK_IMAGE(icon), 16); // blank image = spacer
		gtk_box_append(GTK_BOX(box), icon);

		GtkWidget* lbl = gtk_label_new(item->lbl);
		gtk_label_set_xalign(GTK_LABEL(lbl), 0.0);
		gtk_box_append(GTK_BOX(box), lbl);

		gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
		gtk_widget_add_css_class(row, "menu_listboxrow");
		g_object_set_data_full(G_OBJECT(row), "gem_item_obj",
							   gem_dup_menu_item(item),
							   (GDestroyNotify)gem_free_menu_item);
		break;
	}
	case GEM_ITEM_SEPARATOR:
		gtk_list_box_row_set_child(
			GTK_LIST_BOX_ROW(row),
			gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
		gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
		gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), FALSE);
		break;
	}
	gtk_widget_set_focusable(row, FALSE);
	gtk_widget_set_can_focus(row, FALSE);
	gtk_list_box_append(menu->lbox, row);
}