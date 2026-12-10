#include <gtk/gtk.h>
#define GEM_ITEM_NORMAL 0
#define GEM_ITEM_SEPARATOR 1
typedef struct {
	int idx;
	char* icon;
	char* lbl;
	int type;
	void* data;
} GemMenuItem;
typedef struct GemMenu GemMenu;
typedef void (*GemMenuClickCB)(GemMenu* menu, GemMenuItem* item);
struct GemMenu{
	GtkPopover* popover;
	GtkListBox* lbox;
	GemMenuClickCB cb;
};

GemMenu* gem_context_menu_new(GtkWidget* wdg, GemMenuClickCB cb);
void gem_insert_item(GemMenu* menu, GemMenuItem* item);
void gem_context_menu_popup(GemMenu* menu, double x, double y);