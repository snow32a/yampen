#pragma once
#include <gtk-4.0/gtk/gtk.h>
#include <yamp.h>
#include <markdown.h>
extern GListStore* chat_store;
void PushUIMessage(GtkWidget* chatscroll, GtkWidget* chatarea, YampMessage* msg,
				   int silhouette, int mentioned, int nonce);
void PushUISystemRow(const char* markup);
int ChatView_ResolveSilhouette(int nonce, YampMessage* msg, int mentioned);
void ChatView_Setup(GtkSignalListItemFactory* f, GtkListItem* li, gpointer d);
void ChatView_Bind(GtkSignalListItemFactory* f, GtkListItem* li, gpointer d);
void OnChatStoreChanged(GListModel* m, guint pos, guint removed,
							   guint added, gpointer d);
void ChatAreaSizeChanged(GtkWidget* widget, GParamSpec* pspec, gpointer data);
unsigned int GetDefaultPfp(const char *id);
void DeleteUIMessage(GtkWidget* chatscroll, GtkWidget* chatarea, char* id);
void PushChannelBanner(GtkWidget* chatarea, YampChannel* channel);
void ChatView_AdjustmentChanged(GObject* object, GParamSpec* pspec,
								gpointer data);
char* GetUTF8Codepoints(char* input);
GtkWidget* MdInsertMention(GtkTextView* vw, const char* name, const char* userid);