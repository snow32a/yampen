#include <gtk-4.0/gtk/gtk.h>
#include <yamp.h>
extern GListStore* chat_store;
void PushUIMessage(GtkWidget* chatscroll, GtkWidget* chatarea, YampMessage* msg,
				   int silhouette, int nonce);
void PushUISystemRow(const char* markup);
int ChatView_ResolveSilhouette(int nonce, YampMessage* msg);
void ChatView_Setup(GtkSignalListItemFactory* f, GtkListItem* li, gpointer d);
void ChatView_Bind(GtkSignalListItemFactory* f, GtkListItem* li, gpointer d);
void OnChatStoreChanged(GListModel* m, guint pos, guint removed,
							   guint added, gpointer d);
void ChatAreaSizeChanged(GtkWidget* widget, GParamSpec* pspec, gpointer data);
unsigned int GetDefaultPfp(const char *id);
void DeleteUIMessage(GtkWidget* chatscroll, GtkWidget* chatarea, char* id);
void PushChannelBanner(GtkWidget* chatarea, YampChannel* channel);

void OnChatValueChanged(GtkAdjustment* adj, gpointer d);
void OnChatWndGeoChanged(GObject* adj_obj, GParamSpec* p, gpointer d);
int ChatWndIsPinned(void);
void ScrollChatToBottom(void);
void OnClockLayout(GdkFrameClock* fc, gpointer d);