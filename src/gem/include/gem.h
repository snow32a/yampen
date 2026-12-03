#include <gtk/gtk.h>
#define GEM_ITEM_NORMAL 0
#define GEM_ITEM_SEPARATOR 1
typedef struct {
	void* idx;
	char* icon;
	char* lbl;
	int type;
} GemMenuItem;
typedef struct {
	GtkListBox* lbox;
} GemMenu;

GemMenu gem_context_menu_new(GtkWidget* wdg);
void gem_insert_item(GemMenu* menu, GemMenuItem* item);