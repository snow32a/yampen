#include <gtk/gtk.h>
#include "emojipopover.h"
#include <mention_popover.h>
typedef struct {
	GtkWidget* EntryArea;
	GtkWidget* ChatView;
    EmojiPayload* emoji;
    MentionPayload* mention_payload;
} EKeyPayload;
void OnReplyCloseClicked(GtkButton* btn, void* dat);
int EntryKeyHandler(GtkEventControllerKey *controller, guint keyval,
                    guint keycode, GdkModifierType state,
                    gpointer user_data);

extern int LastTypedAt;