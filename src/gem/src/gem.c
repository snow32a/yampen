// gem should be a lib later this is so nice to use
#include <gem.h>

GemMenu gem_context_menu_new(GtkWidget* wdg){
	GtkWidget* popover = gtk_popover_new();
	gtk_popover_set_has_arrow(GTK_POPOVER(popover), 0);
	gtk_widget_set_parent(popover,wdg);
	gtk_widget_add_css_class(popover, "gem");
}
void gem_insert_item(GemMenu* menu, GemMenuItem* item) {
	switch (item->type) {
	case GEM_ITEM_NORMAL: {
		GtkWidget* row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

		if (item->icon) {
			GtkWidget* icon = gtk_image_new_from_icon_name(item->icon);
			gtk_image_set_pixel_size(GTK_IMAGE(icon), 16);
			gtk_box_append(GTK_BOX(row), icon);
		} else {
			GtkWidget* spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
			gtk_widget_set_size_request(spacer, 16, -1);
			gtk_box_append(GTK_BOX(row), spacer);
		}
		GtkWidget* lbl = gtk_label_new(item->lbl);
		gtk_label_set_xalign(GTK_LABEL(lbl), 0.0);
		gtk_box_append(GTK_BOX(row), lbl);
		gtk_list_box_append(GTK_LIST_BOX(menu->lbox), row);
		gtk_widget_add_css_class(gtk_widget_get_parent(row), "menu_listboxrow");
		g_object_set_data(G_OBJECT(gtk_widget_get_parent(row)), "idx",
						  item->idx);
		break;
	}
	case GEM_ITEM_SEPARATOR: {
		GtkWidget* hr = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
		gtk_list_box_append(GTK_LIST_BOX(menu->lbox), hr);
		gtk_widget_set_can_target(gtk_widget_get_parent(hr), FALSE);
		gtk_list_box_row_set_selectable(
			GTK_LIST_BOX_ROW(gtk_widget_get_parent(hr)), FALSE);
		gtk_list_box_row_set_activatable(
			GTK_LIST_BOX_ROW(gtk_widget_get_parent(hr)), FALSE);
		break;
	}
	}
}
