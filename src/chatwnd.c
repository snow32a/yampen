#include "gdk-pixbuf/gdk-pixbuf.h"
#include "gio/gmenu.h"
#include "glib-object.h"
#include "glib.h"
#include <globals.h>
#include "gtk/gtk.h"
#include <hashtables.h>
#include <yamp.h>
#include <markdown.h>
#include <curl/curl.h>
#include <chatwnd.h>
#include <imwnd.h>
#include <imwnd_parts.h>
#include <pthread.h>
#include <chat_msg_object.h>
#include <gem.h>

GListStore* chat_store;
typedef struct {
	char* where;
	GtkWidget* EntryArea;
	GtkWidget* ChatView;
} send_im_obj;
char* linkTo;
// it returns a heap str do not forget
char* GetUTF8Codepoints(char* input) {
	char* str = NULL;
	for (char* i = input; *i; i = g_utf8_next_char(i)) {
		gunichar c = g_utf8_get_char(i);
		if (str) {
			str = realloc(str, strlen(str) + 1 + 5 + 1);
			sprintf(str + strlen(str), "-%x", c);
		} else {
			str = malloc(5 + 1);
			sprintf(str, "%x", c);
		}
	}
	return str;
}

#define QUOTE_BAR "<span alpha=\"60%\">\xe2\x96\x8e </span>"

typedef struct {
	char* data;
	size_t size;
} DynBuffer;

size_t WriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
	size_t realsize = size * nmemb;
	DynBuffer* mem = userp;

	char* ptr = realloc(mem->data, mem->size + realsize + 1);
	if (!ptr) {
		return 0;
	}

	mem->data = ptr;
	memcpy(mem->data + mem->size, contents, realsize);
	mem->size += realsize;
	mem->data[mem->size] = '\0';

	return realsize;
}
int IsImageContentType(const char* ct) {
	if (!ct)
		return FALSE;
	return strncmp(ct, "image/gif", 9) == 0 ||
		   strncmp(ct, "image/png", 9) == 0 ||
		   strncmp(ct, "image/jpeg", 10) == 0;
}
typedef struct {
	char* url;
	GtkWidget* pic;
	DynBuffer buf;
} AttachFetch;

gboolean AttachFetchDone(gpointer data) {
	AttachFetch* f = data;
	if (f->buf.data) {
		GBytes* bytes = g_bytes_new_with_free_func(f->buf.data, f->buf.size,
												   free, f->buf.data);
		GdkTexture* tex = gdk_texture_new_from_bytes(bytes, NULL);
		g_bytes_unref(bytes);
		if (tex) {
			int w = gdk_texture_get_width(tex);
			int h = gdk_texture_get_height(tex);
			double scale = MIN(1.0, MIN(400.0 / w, 300.0 / h));
			gtk_picture_set_paintable(GTK_PICTURE(f->pic), GDK_PAINTABLE(tex));
			gtk_widget_set_size_request(f->pic, w * scale, h * scale);
			g_object_unref(tex);
		}
	}
	g_object_unref(f->pic);
	free(f->url);
	free(f);
	return G_SOURCE_REMOVE;
}

gpointer AttachFetchThread(gpointer data) {
	AttachFetch* f = data;
	CURL* c = curl_easy_init();
	curl_easy_setopt(c, CURLOPT_URL, f->url);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, WriteCallback);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &f->buf);
	curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, 30L);
	curl_easy_perform(c);
	curl_easy_cleanup(c);
	g_idle_add(AttachFetchDone, f);
	return NULL;
}
void FreeAttachmentURLData(gpointer data, GClosure* closure) {
	(void)closure;
	free(data);
}


typedef struct {
	char* url;
	char* path;
	GtkWidget* btn;	   /* ref'd */
	GtkWindow* parent; /* weak-tracked, may become NULL */
	CURLcode rc;
	long http;
} DownloadJob;

static void FreeJob(DownloadJob* j) {
	if (j->parent)
		g_object_remove_weak_pointer(G_OBJECT(j->parent),
									 (gpointer*)&j->parent);
	g_object_unref(j->btn);
	g_free(j->url);
	g_free(j->path);
	g_free(j);
}

size_t WriteCb(void* p, size_t sz, size_t n, void* ud) {
	return fwrite(p, sz, n, (FILE*)ud);
}

char* FilenameFromUrl(const char* url) {
	char* tmp = g_strdup(url);
	char* cut = strpbrk(tmp, "?#");
	if (cut)
		*cut = '\0';

	const char* slash = strrchr(tmp, '/');
	const char* base = (slash && slash[1]) ? slash + 1 : "attachment";
	char* name = g_uri_unescape_string(base, NULL);
	g_free(tmp);
	return name ? name : g_strdup("attachment");
}

gboolean DownloadDone(gpointer data) {
	DownloadJob* j = data;

	gtk_widget_set_sensitive(j->btn, TRUE);

	if (j->rc != CURLE_OK || j->http >= 400) {
		remove(j->path);

		GtkAlertDialog* a = gtk_alert_dialog_new("Download failed");
		if (j->rc != CURLE_OK)
			gtk_alert_dialog_set_detail(a, curl_easy_strerror(j->rc));
		else {
			char* msg = g_strdup_printf("Server returned HTTP %i", j->http);
			gtk_alert_dialog_set_detail(a, msg);
			g_free(msg);
		}
		gtk_alert_dialog_show(a, j->parent);
		g_object_unref(a);
	}

	FreeJob(j);
	return G_SOURCE_REMOVE;
}

void* DownloadThread(void* data) {
	DownloadJob* j = data;

	FILE* f = fopen(j->path, "wb");
	if (!f) {
		j->rc = CURLE_WRITE_ERROR;
	} else {
		CURL* c = curl_easy_init();
		curl_easy_setopt(c, CURLOPT_URL, j->url);
		curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
		curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, WriteCb);
		curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
		curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);

		j->rc = curl_easy_perform(c);
		curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &j->http);
		curl_easy_cleanup(c);
		fclose(f);
	}

	g_idle_add(DownloadDone, j);
	return NULL;
}

void OnSaveChosen(GObject* src, GAsyncResult* res, gpointer data) {
	DownloadJob* j = data;
	GError* err = NULL;

	GFile* file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, &err);
	if (!file) {
		g_clear_error(&err);
		FreeJob(j);
		return;
	}

	j->path = g_file_get_path(file);
	g_object_unref(file);

	if (!j->path) {
		GtkAlertDialog* a =
			gtk_alert_dialog_new("Please choose a local folder");
		gtk_alert_dialog_show(a, j->parent);
		g_object_unref(a);
		FreeJob(j);
		return;
	}

	gtk_widget_set_sensitive(j->btn, FALSE);
	pthread_t thread;
	pthread_create(&thread, NULL, DownloadThread, j);
}

gboolean OnAttachmentDownload(GtkButton* btn, char* url) {
	GtkRoot* root = gtk_widget_get_root(GTK_WIDGET(btn));
	GtkWindow* parent = root ? GTK_WINDOW(root) : NULL;

	DownloadJob* j = malloc(sizeof(*j));
	*j = (DownloadJob){0};
	j->url = strdup(url);
	j->btn = GTK_WIDGET(g_object_ref(btn));
	j->parent = parent;
	if (parent)
		g_object_add_weak_pointer(G_OBJECT(parent), (gpointer*)&j->parent);

	char* name = FilenameFromUrl(url);

	GtkFileDialog* dlg = gtk_file_dialog_new();
	gtk_file_dialog_set_title(dlg, "Save Attachment");
	gtk_file_dialog_set_initial_name(dlg, name);
	g_free(name);

	gtk_file_dialog_save(dlg, parent, NULL, OnSaveChosen, j);
	g_object_unref(dlg);
	return TRUE;
}
gboolean OnAttachmentFillerCB(GtkLinkButton* btn, gpointer user_data) {
	return TRUE;
}
void PushAttachments(GtkWidget* msgvbox, YampMessage* msg) {
	for (int i = 0; i < msg->nAttachments; i++) {
		char* url = ProcessAttachmentURL(msg->attachments[i]->url);
		if (!url)
			continue;

		if (IsImageContentType(msg->attachments[i]->mime)) {
			GtkWidget* pic = gtk_picture_new();
			gtk_picture_set_content_fit(GTK_PICTURE(pic),
										GTK_CONTENT_FIT_CONTAIN);
			gtk_widget_set_halign(pic, GTK_ALIGN_START);
			gtk_widget_set_size_request(pic, 256, 256);
			gtk_widget_add_css_class(pic, "attachment");
			gtk_widget_set_overflow(pic, GTK_OVERFLOW_HIDDEN);
			gtk_box_append(GTK_BOX(msgvbox), pic);

			AttachFetch* f = calloc(1, sizeof(AttachFetch));
			f->url = url;
			f->pic = g_object_ref(pic);
			g_thread_unref(g_thread_new("attach", AttachFetchThread, f));
		} else {
			char* name = msg->attachments[i]->filename
							 ? strdup(msg->attachments[i]->filename)
							 : g_path_get_basename(msg->attachments[i]->url);
			char* q = strchr(name, '?');
			if (q)
				*q = '\0';
			GtkWidget* icon_wdg = gtk_image_new();
			GIcon* icon = g_content_type_get_icon(msg->attachments[i]->mime);

			gtk_image_set_from_gicon(GTK_IMAGE(icon_wdg), icon);
			gtk_image_set_pixel_size(GTK_IMAGE(icon_wdg), 48);

			g_object_unref(icon);

			GtkWidget* download_btn = gtk_button_new();
			GtkWidget* download_icon =
				gtk_image_new_from_icon_name("document-save-symbolic");
			gtk_widget_add_css_class(download_btn, "flat");
			gtk_widget_add_css_class(download_btn, "circular");
			gtk_button_set_child(GTK_BUTTON(download_btn), download_icon);
			gtk_widget_set_tooltip_text(download_btn, "Download attachment");

			GtkWidget* attachmentbox =
				gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
			gtk_widget_add_css_class(attachmentbox, "attachment-box");
			GtkWidget* btn = gtk_link_button_new_with_label(url, name);
			g_signal_connect_data(btn, "clicked",
								  G_CALLBACK(OnAttachmentDownload), strdup(url),
								  FreeAttachmentURLData, 0);
			g_signal_connect_data(download_btn, "clicked",
								  G_CALLBACK(OnAttachmentDownload), strdup(url),
								  FreeAttachmentURLData, 0);
			g_signal_connect(btn, "activate-link",
							 G_CALLBACK(OnAttachmentFillerCB), NULL);

			gtk_widget_set_halign(btn, GTK_ALIGN_FILL);
			gtk_box_append(GTK_BOX(attachmentbox), icon_wdg);
			gtk_box_append(GTK_BOX(attachmentbox), btn);
			gtk_box_append(GTK_BOX(attachmentbox), download_btn);
			gtk_box_append(GTK_BOX(msgvbox), attachmentbox);
			g_free(name);
		}
	}
}
gboolean ChatView_ScrollBottom(gpointer data) {
	gtk_list_view_scroll_to(GTK_LIST_VIEW(data),
							g_list_model_get_n_items(G_LIST_MODEL(chat_store)) -
								1,
							GTK_LIST_SCROLL_FOCUS, NULL);
	return G_SOURCE_REMOVE;
}
void PushChannelBanner(GtkWidget* chatarea, YampChannel* channel) {
	char* title = NULL;
	char* body = NULL;

	if (YAMP_IS_SPACE_TYPE(channel->type)) {
		title = g_strdup_printf("Welcome to #%s", channel->name);
		body = g_strdup_printf("This is the start of #%s.", channel->name);
	} else if (channel->type == YAMP_GC) {
		if (channel->name) {
			title = g_strdup_printf("Welcome to %s!", channel->name);
		} else {
			title = g_strdup("Welcome to the group!");
		}
		body = g_strdup("Enjoy the group chat!");
	} else if (channel->type == YAMP_DM) {
		title = g_strdup("Welcome!");
		char* other_guy;
		if (strcmp(curUserID, channel->people[0]->id) == 0) {
			other_guy = channel->people[1]->displayname
							? channel->people[1]->displayname
							: channel->people[1]->username;
		} else {
			other_guy = channel->people[0]->displayname
							? channel->people[0]->displayname
							: channel->people[0]->username;
		}
		body = g_strdup_printf(
			"This is the start of your conversation with <b>%s</b>!",
			other_guy);
	} else {
		return;
	}

	YampenChatMsgObject* o = yampen_chat_msg_object_new_banner(title, body);
	g_list_store_append(chat_store, o);
	g_object_unref(o);
	g_free(title);
	g_free(body);
}
typedef struct {
	GtkTextBuffer* buf;
	GtkWidget* view;
} MdCtx;

static void MdSetupTags(GtkTextBuffer* b) {
	gtk_text_buffer_create_tag(b, "bold", "weight", PANGO_WEIGHT_BOLD, NULL);
	gtk_text_buffer_create_tag(b, "italic", "style", PANGO_STYLE_ITALIC, NULL);
	gtk_text_buffer_create_tag(b, "underline", "underline",
							   PANGO_UNDERLINE_SINGLE, NULL);
	gtk_text_buffer_create_tag(b, "strike", "strikethrough", TRUE, NULL);
	gtk_text_buffer_create_tag(b, "h1", "scale", 2.0, "weight",
							   PANGO_WEIGHT_BOLD, NULL);
	gtk_text_buffer_create_tag(b, "h2", "scale", 1.5, "weight",
							   PANGO_WEIGHT_BOLD, NULL);
	gtk_text_buffer_create_tag(b, "h3", "scale", 1.37, "weight",
							   PANGO_WEIGHT_BOLD, NULL);
	gtk_text_buffer_create_tag(b, "code", "family", "monospace", "background",
							   "#2b2b2b", NULL);
	gtk_text_buffer_create_tag(b, "codeblock", "family", "monospace",
							   "paragraph-background", "#2b2b2b", "left-margin",
							   8, "right-margin", 8, NULL);
	gtk_text_buffer_create_tag(b, "spoiler", "foreground", "#444", "background",
							   "#444", NULL);
	gtk_text_buffer_create_tag(b, "emoji", "rise", 0, NULL);
	gtk_text_buffer_create_tag(b, "link", "underline", PANGO_UNDERLINE_SINGLE,
							   "foreground", "#2277d3", NULL);
}

static void MdApply(GtkTextBuffer* b, const char* tag, int start_off) {
	GtkTextIter s, e;
	gtk_text_buffer_get_iter_at_offset(b, &s, start_off);
	gtk_text_buffer_get_end_iter(b, &e);
	gtk_text_buffer_apply_tag_by_name(b, tag, &s, &e);
}

static void MdAppend(GtkTextBuffer* b, const char* s) {
	GtkTextIter e;
	gtk_text_buffer_get_end_iter(b, &e);
	gtk_text_buffer_insert(b, &e, s, -1);
}
static void MdPositionMention(GtkTextView* vw, GtkWidget* pill, int off) {
	int h;
	GtkTextBuffer* buf = gtk_text_view_get_buffer(vw);
	gtk_widget_measure(pill, GTK_ORIENTATION_VERTICAL, -1, NULL, &h, NULL, NULL);

	PangoContext* pc = gtk_widget_get_pango_context(GTK_WIDGET(buf));
	PangoFontMetrics* m = pango_context_get_metrics(pc, NULL, NULL);
	int asc = pango_font_metrics_get_ascent(m);
	int desc = pango_font_metrics_get_descent(m);
	pango_font_metrics_unref(m);

	int rise = (asc - desc) / 2 - (h * PANGO_SCALE) / 2;

	GtkTextTag* tag = gtk_text_buffer_create_tag(buf, NULL, "rise", rise, NULL);
	GtkTextIter s, e;
	gtk_text_buffer_get_iter_at_offset(buf, &s, off);
	gtk_text_buffer_get_iter_at_offset(buf, &e, off + 1);
	gtk_text_buffer_apply_tag(buf, tag, &s, &e);
}
GtkWidget* MdInsertMention(GtkTextView* vw, const char* name, const char* userid) {
	GtkTextIter it;
	GtkTextBuffer* buf = gtk_text_view_get_buffer(vw);
	gtk_text_buffer_get_end_iter(buf, &it);
	int off = gtk_text_iter_get_offset(&it);
	GtkTextChildAnchor* a = gtk_text_buffer_create_child_anchor(buf, &it);

	char* t = g_strdup_printf("@%s", name);
	GtkWidget* pill = gtk_label_new(t);
	g_object_set_data_full(G_OBJECT(a), "user_id", dup0(userid), free);
	g_object_set_data_full(G_OBJECT(pill), "user_id", dup0(userid), free);
	g_free(t);
	gtk_widget_add_css_class(pill, "mention");

	if (userid) {
		GtkGesture* g = gtk_gesture_click_new();
		gtk_widget_add_controller(pill, GTK_EVENT_CONTROLLER(g));
		gtk_widget_set_cursor_from_name(pill, "pointer");
	}
	gtk_text_view_add_child_at_anchor(GTK_TEXT_VIEW(vw), pill, a);
	MdPositionMention(vw,pill,off);

	return pill;
}

static void OnTextViewCopy(GtkTextView* tv, gpointer data) {
	GtkTextBuffer* b = gtk_text_view_get_buffer(tv);
	GtkTextIter s, e;
	if (!gtk_text_buffer_get_selection_bounds(b, &s, &e))
		return;

	GString* out = g_string_new(NULL);
	for (GtkTextIter i = s; !gtk_text_iter_equal(&i, &e);
		 gtk_text_iter_forward_char(&i)) {
		GdkPaintable* p = gtk_text_iter_get_paintable(&i);
		if (p) {
			const char* t = g_object_get_data(G_OBJECT(p), "emoji-text");
			if (t)
				g_string_append(out, t);
		} else if (gtk_text_iter_get_child_anchor(&i)) {
			const char* t = g_object_get_data(G_OBJECT(gtk_text_iter_get_child_anchor(&i)), "user_id");
			if (t) {
				g_string_append(out, "<@");
				g_string_append(out, t);
				g_string_append(out, ">");
			}
		} else {
			g_string_append_unichar(out, gtk_text_iter_get_char(&i));
		}
	}

	gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(tv)), out->str);
	g_string_free(out, TRUE);
	g_signal_stop_emission_by_name(tv, "copy-clipboard");
}
void FillContentBox(MdCtx* ctx, MarkdownElement* tree, int inheritedStyle) {
	GtkTextBuffer* b = ctx->buf;
	for (int i = 0; i < tree->nChildren; i++) {
		MarkdownElement* child = tree->children[i];
		int own_block =
			(child->type == MARKDOWN_H1 || child->type == MARKDOWN_H2 ||
			 child->type == MARKDOWN_H3);

		if (child->type == MARKDOWN_EMOJI) {
			char* cp = GetUTF8Codepoints(child->content);
			char path[44 + strlen(cp) + 1];
			sprintf(path, "/org/yampen/assets/twemoji/assets/72x72/%s.png", cp);
			free(cp);
			int px = tree->nChildren - 1 ? 22 : 48;
			GdkPixbuf* pb =
				gdk_pixbuf_new_from_resource_at_scale(path, px, px, TRUE, NULL);
			if (pb) {
				GdkTexture* tex = gdk_texture_new_for_pixbuf(pb);
				g_object_set_data_full(G_OBJECT(tex), "emoji-text",
									   g_strdup(child->content), g_free);
				GtkTextIter e;
				gtk_text_buffer_get_end_iter(b, &e);
				int off = gtk_text_iter_get_offset(&e);

				gtk_text_buffer_insert_paintable(b, &e, GDK_PAINTABLE(tex));

				GtkTextTag* tag = gtk_text_tag_table_lookup(
					gtk_text_buffer_get_tag_table(b), "emoji");
				g_object_set(tag, "rise", -(int)(px * 0.3 * PANGO_SCALE), NULL);

				GtkTextIter s, e2;
				gtk_text_buffer_get_iter_at_offset(b, &s, off);
				gtk_text_buffer_get_iter_at_offset(b, &e2, off + 1);
				gtk_text_buffer_apply_tag(b, tag, &s, &e2);

				g_object_unref(tex);
				g_object_unref(pb);
			}
			continue;
		}

		if (child->type == MARKDOWN_CODEBLOCK) {
			int start = gtk_text_buffer_get_char_count(b);
			MdAppend(b, "\n");
			start = gtk_text_buffer_get_char_count(b);
			MdAppend(b, child->content);
			MdAppend(b, "\n");
			MdApply(b, "codeblock", start);
			continue;
		}
		if (child->type == MARKDOWN_MENTION) {
			YampUser* usr = GetUserObject(child->content);
			char* dpyname =
				usr ? (usr->displayname ? usr->displayname : usr->username)
					: "Unmapped User";
			GtkWidget* wdg = MdInsertMention(GTK_TEXT_VIEW(ctx->view), dpyname, usr ? usr->id : NULL);
			continue;
		}

		int style = inheritedStyle | child->type;
		int start = gtk_text_buffer_get_char_count(b);
		if ((child->type != MARKDOWN_LINK)) {
			MdAppend(b, child->content);
		}

		if (style & MARKDOWN_BOLD)
			MdApply(b, "bold", start);
		if (style & MARKDOWN_ITALIC)
			MdApply(b, "italic", start);
		if (style & MARKDOWN_UNDERLINE)
			MdApply(b, "underline", start);
		if (style & MARKDOWN_STRIKE)
			MdApply(b, "strike", start);
		if (style & MARKDOWN_SPOILER)
			MdApply(b, "spoiler", start);
		if (style & MARKDOWN_CODE)
			MdApply(b, "code", start);
		if (style & MARKDOWN_LINK)
			MdApply(b, "link", start);
		int block = 0;
		if (style & MARKDOWN_H1) {
			MdApply(b, "h1", start);
			block = 1;
		}
		if (style & MARKDOWN_H2) {
			MdApply(b, "h2", start);
			block = 1;
		}
		if (style & MARKDOWN_H3) {
			MdApply(b, "h3", start);
			block = 1;
		}

		if (child->nChildren)
			FillContentBox(ctx, child, style);
		if (own_block)
			MdAppend(b, "\n");
	}
}
void BuildMarkdownMessageWidget(MdCtx* ctx, const char* content) {
	MarkdownElement* tree = ParseMarkdownStr(content);
	FillContentBox(ctx, tree, MARKDOWN_TEXT);
	FreeMarkdownTree(tree);

	GtkTextIter s, e;
	gtk_text_buffer_get_end_iter(ctx->buf, &e);
	s = e;
	if (gtk_text_iter_backward_char(&s) && gtk_text_iter_get_char(&s) == '\n')
		gtk_text_buffer_delete(ctx->buf, &s, &e);
}

void ChatAreaSizeChanged(GtkWidget* widget, GParamSpec* pspec, gpointer data) {
	GtkScrolledWindow* scroll = GTK_SCROLLED_WINDOW(data);

	GtkAdjustment* adj = gtk_scrolled_window_get_vadjustment(scroll);

	double bottom =
		gtk_adjustment_get_upper(adj) - gtk_adjustment_get_page_size(adj);

	gtk_adjustment_set_value(adj, MAX(0.0, bottom));
}



void ClearReply(void) {
	if (!ReplyingToMsg) {
		return;
	}
	FreeMessageObject(ReplyingToMsg);
	isReplying = 0;
	if (replyindicator)
		gtk_widget_set_visible(replyindicator, 0);
	ReplyingToMsg = NULL;
}
void MsgContextMenuCB(GtkListBox* lbox, GtkListBoxRow* lrow, void* data) {
	void* idx = g_object_get_data(G_OBJECT(lrow), "idx");
	GtkPopover* popover = g_object_get_data(G_OBJECT(lbox), "popover");
	GObject* row = g_object_get_data(G_OBJECT(lbox), "msg_row");
	YampMessage* msg = g_object_get_data(row, "msg_obj");
	if (!msg) {
		gtk_popover_popdown(popover);
		return;
	}

	switch (GPOINTER_TO_INT(idx)) {
	case 0: { // Reply
		ClearReply();
		ReplyingToMsg = DupMessageObject(msg);
		isReplying = 1;

		const char* who = ReplyingToMsg->author->displayname
							  ? ReplyingToMsg->author->displayname
							  : ReplyingToMsg->author->username;
		char* lbltext = g_markup_printf_escaped("Reply to <b>%s</b>", who);
		gtk_label_set_markup(GTK_LABEL(replyindicator), lbltext);
		g_free(lbltext);
		gtk_widget_set_visible(replyindicator, 1);
		break;
	}
	case 1: // Copy Text
		gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(lbox)),
							   msg->content ? msg->content : "");
		break;
	case 2: // Edit Message
		// TODO
		break;
	case 3: // Delete Message
		YAMPDeleteMessage(mainsock, msg->id, NULL);
		break;
	case 4: // Copy ID
		gdk_clipboard_set_text(gtk_widget_get_clipboard(GTK_WIDGET(lbox)),
							   msg->id);
		break;
	}
	gtk_popover_popdown(popover);
}
void HandleMsgContextMenu(GtkGestureClick* gesture, int n_press, double x,
						  double y, gpointer user_data) {
	GtkWidget* row =
		gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
	GtkPopover* pop;
	int own = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "own"));
	pop = GTK_POPOVER(gtk_popover_new());


	GtkWidget* list = gtk_list_box_new();
	g_object_set_data(G_OBJECT(list), "msg_row", row);
	g_object_set_data(G_OBJECT(list), "popover", pop);
	g_signal_connect(list, "row-activated", G_CALLBACK(MsgContextMenuCB), NULL);
	gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
	gtk_list_box_set_activate_on_single_click(GTK_LIST_BOX(list), TRUE);

	GemMenu menu = {.lbox = GTK_LIST_BOX(list)};
	gem_insert_item(&menu, &(GemMenuItem){.idx = (void*)0,
										  .icon = "mail-reply-sender-symbolic",
										  .lbl = "Reply",
										  .type = GEM_ITEM_NORMAL});
	gem_insert_item(&menu, &(GemMenuItem){.idx = (void*)1,
										  .icon = "text-x-generic-symbolic",
										  .lbl = "Copy Text",
										  .type = GEM_ITEM_NORMAL});
	if (own) {
		gem_insert_item(&menu, &(GemMenuItem){.idx = (void*)2,
											  .icon = "document-edit-symbolic",
											  .lbl = "Edit Message",
											  .type = GEM_ITEM_NORMAL});
		gem_insert_item(&menu, &(GemMenuItem){.type = GEM_ITEM_SEPARATOR});
		gem_insert_item(&menu, &(GemMenuItem){.idx = (void*)3,
											  .icon = "edit-delete-symbolic",
											  .lbl = "Delete Message",
											  .type = GEM_ITEM_NORMAL});
	}
	gem_insert_item(&menu, &(GemMenuItem){.type = GEM_ITEM_SEPARATOR});
	gem_insert_item(&menu, &(GemMenuItem){.idx = (void*)4,
										  .icon = "text-x-generic-symbolic",
										  .lbl = "Copy ID",
										  .type = GEM_ITEM_NORMAL});

	gtk_popover_set_child(GTK_POPOVER(pop), list);

	gtk_popover_set_has_arrow(pop, FALSE);
	gtk_widget_set_parent(GTK_WIDGET(pop), row);
	g_signal_connect_swapped(row, "destroy", G_CALLBACK(gtk_widget_unparent),
							 pop);


	GdkRectangle rect = {.x = (int)x, .y = (int)y, .width = 1, .height = 1};

	gtk_popover_set_pointing_to(pop, &rect);
	gtk_popover_set_position(pop, GTK_POS_BOTTOM);
	gtk_widget_set_halign(GTK_WIDGET(pop), GTK_ALIGN_START);
	gtk_popover_popup(pop);
}

void DeleteCallback(GSimpleAction* action, GVariant* parameter,
					gpointer user_data) {
	YAMPDeleteMessage(mainsock, g_object_get_data(user_data, "msgid"), NULL);
}
void JumpToReplyTarget(GtkGestureClick* g, int n_press, double x, double y,
					   gpointer user_data) {
	GtkWidget* box = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(g));
	const char* target = g_object_get_data(G_OBJECT(box), "target-id");
	if (!target)
		return;

	guint n = g_list_model_get_n_items(G_LIST_MODEL(chat_store));
	for (guint i = 0; i < n; i++) {
		YampenChatMsgObject* o =
			g_list_model_get_item(G_LIST_MODEL(chat_store), i);
		YampMessage* m = yampen_chat_msg_object_get_msg(o);
		gboolean hit = m && m->id && strcmp(m->id, target) == 0;
		g_object_unref(o);
		if (hit) {
			gtk_list_view_scroll_to(GTK_LIST_VIEW(chatarea), i,
									GTK_LIST_SCROLL_FOCUS, NULL);
			return;
		}
	}
}
void DrawReplyCurve(GtkDrawingArea* area, cairo_t* cr, int width, int height,
					gpointer data) {
	cairo_set_source_rgba(cr, 0.6, 0.6, 0.6, 0.7);
	cairo_set_line_width(cr, 2.0);

	cairo_move_to(cr, width - 5, height / 2);

	cairo_curve_to(cr, width - 5, height / 2, width / 2, height / 2, width / 2,
				   height - 5);

	cairo_stroke(cr);
}
void OnChatStoreChanged(GListModel* m, guint pos, guint removed, guint added,
						gpointer d) {}

void DeleteUIMessage(GtkWidget* chatscroll_, GtkWidget* chatarea_, char* id) {
	guint n = g_list_model_get_n_items(G_LIST_MODEL(chat_store));
	for (guint i = 0; i < n; i++) {
		YampenChatMsgObject* o =
			g_list_model_get_item(G_LIST_MODEL(chat_store), i);
		YampMessage* m = yampen_chat_msg_object_get_msg(o);
		gboolean hit = m && strcmp(m->id, id) == 0;
		g_object_unref(o);
		if (hit) {
			g_list_store_remove(chat_store, i);
			return;
		}
	}
}
void PushUISystemRow(const char* markup) {
	YampenChatMsgObject* o = yampen_chat_msg_object_new_system(markup);
	g_list_store_append(chat_store, o);
	g_object_unref(o);
}
void ChatView_AdjustmentChanged(GObject* object, GParamSpec* pspec,
								gpointer data) {
	g_idle_add_full(G_PRIORITY_LOW, G_SOURCE_FUNC(ChatView_ScrollBottom),
					chatarea, NULL);
}
void PushUIMessage(GtkWidget* chatscroll, GtkWidget* chatarea, YampMessage* msg,
				   int silhouette, int mentioned, int nonce) {
	YampenChatMsgObject* o =
		yampen_chat_msg_object_new(msg, silhouette, mentioned, nonce);
	g_list_store_append(chat_store, o);
	g_object_unref(o);
}
typedef struct {
	GtkWidget* outer_vbox;
	GtkWidget* avatar;	// GtkImage
	GtkWidget* header;	// authorrow box (name + time), hidden when grouped
	GtkWidget* name;	// GtkLabel
	GtkWidget* time;	// GtkLabel
	GtkWidget* body;	// vbox, message content + attachments go in here
	GtkWidget* content; // textview
	MdCtx ctx;
	GtkWidget* spacer; // 42px box shown instead of avatar when grouped

	GtkWidget* reply_curve;
	GtkWidget* reply_box;
	GtkWidget* reply_avatar;
	GtkWidget* reply_name;
	GtkWidget* reply_content;
	GtkWidget* msgbox;
	GtkWidget* sys_label;
	GtkWidget* banner_box;
	GtkWidget* banner_title;
	GtkWidget* banner_body;
	char* msgid; // which message this row currently shows
} RowWidgets;

void ChatView_Setup(GtkSignalListItemFactory* f, GtkListItem* li, gpointer d) {
	RowWidgets* rw = g_new0(RowWidgets, 1);

	rw->outer_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_widget_add_css_class(rw->outer_vbox, "message_row");

	rw->reply_curve = gtk_drawing_area_new();

	gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(rw->reply_curve), 42);
	gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(rw->reply_curve), 20);

	gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(rw->reply_curve),
								   DrawReplyCurve, NULL, NULL);

	rw->reply_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
	gtk_widget_set_opacity(rw->reply_box, 0.8f);
	GtkGesture* jump = gtk_gesture_click_new();
	g_signal_connect(jump, "pressed", G_CALLBACK(JumpToReplyTarget), NULL);
	gtk_widget_add_controller(rw->reply_box, GTK_EVENT_CONTROLLER(jump));
	gtk_widget_set_cursor_from_name(rw->reply_box, "pointer");

	rw->reply_name = gtk_label_new(NULL);
	gtk_label_set_xalign(GTK_LABEL(rw->reply_name), 0.0f);
	gtk_widget_add_css_class(rw->reply_name, "bold");

	rw->reply_content = gtk_label_new(NULL);
	gtk_label_set_xalign(GTK_LABEL(rw->reply_content), 0.0f);

	gtk_widget_set_halign(rw->reply_box, GTK_ALIGN_START);

	gtk_box_append(GTK_BOX(rw->reply_box), rw->reply_curve);
	gtk_box_append(GTK_BOX(rw->reply_box), rw->reply_name);
	gtk_box_append(GTK_BOX(rw->reply_box), rw->reply_content);

	gtk_box_append(GTK_BOX(rw->outer_vbox), rw->reply_box);




	rw->msgbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
	rw->avatar = gtk_image_new();
	gtk_image_set_pixel_size(GTK_IMAGE(rw->avatar), 42);
	gtk_widget_add_css_class(rw->avatar, "avatar");
	gtk_widget_set_overflow(rw->avatar, GTK_OVERFLOW_HIDDEN);
	gtk_widget_set_valign(rw->avatar, GTK_ALIGN_START);
	rw->spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
	gtk_widget_set_size_request(rw->spacer, 42, -1);

	GtkWidget* col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	rw->header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 5);
	rw->name = gtk_label_new(NULL);
	gtk_widget_add_css_class(rw->name, "bold");
	rw->time = gtk_label_new(NULL);
	gtk_widget_set_opacity(rw->time, 0.5);
	gtk_box_append(GTK_BOX(rw->header), rw->name);
	gtk_box_append(GTK_BOX(rw->header), rw->time);

	rw->body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
	gtk_box_append(GTK_BOX(col), rw->header);
	gtk_box_append(GTK_BOX(col), rw->body);

	rw->content = gtk_text_view_new();
	g_signal_connect(rw->content, "copy-clipboard", G_CALLBACK(OnTextViewCopy),
					 NULL);
	gtk_text_view_set_editable(GTK_TEXT_VIEW(rw->content), FALSE);
	gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(rw->content), FALSE);
	gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(rw->content), GTK_WRAP_NONE);
	rw->ctx = (MdCtx){gtk_text_view_get_buffer(GTK_TEXT_VIEW(rw->content)),
					  rw->content};
	MdSetupTags(rw->ctx.buf);
	gtk_widget_add_css_class(rw->content, "section");
	gtk_box_append(GTK_BOX(rw->body), rw->content);
	gtk_widget_set_hexpand(col, TRUE);
	gtk_widget_set_hexpand(rw->body, TRUE);
	gtk_widget_set_hexpand(rw->content, TRUE);
	gtk_widget_set_halign(rw->content, GTK_ALIGN_START);



	gtk_box_append(GTK_BOX(rw->msgbox), rw->avatar);
	gtk_box_append(GTK_BOX(rw->msgbox), rw->spacer);
	gtk_box_append(GTK_BOX(rw->msgbox), col);

	gtk_box_append(GTK_BOX(rw->outer_vbox), rw->msgbox);

	rw->sys_label = gtk_label_new(NULL);
	gtk_label_set_xalign(GTK_LABEL(rw->sys_label), 0.0);
	gtk_label_set_wrap(GTK_LABEL(rw->sys_label), TRUE);
	gtk_widget_set_margin_start(rw->sys_label, 6);
	gtk_widget_set_margin_end(rw->sys_label, 6);
	gtk_widget_set_margin_top(rw->sys_label, 2);
	gtk_widget_set_margin_bottom(rw->sys_label, 2);
	gtk_box_append(GTK_BOX(rw->outer_vbox), rw->sys_label);

	rw->banner_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_widget_set_margin_top(rw->banner_box, 16);
	gtk_widget_set_margin_bottom(rw->banner_box, 16);
	gtk_widget_set_margin_start(rw->banner_box, 16);
	gtk_widget_set_margin_end(rw->banner_box, 16);
	rw->banner_title = gtk_label_new(NULL);
	gtk_widget_add_css_class(rw->banner_title, "h1");
	gtk_label_set_xalign(GTK_LABEL(rw->banner_title), 0.0);
	gtk_label_set_wrap(GTK_LABEL(rw->banner_title), TRUE);
	rw->banner_body = gtk_label_new(NULL);
	gtk_widget_add_css_class(rw->banner_body, "banner-text");
	gtk_label_set_xalign(GTK_LABEL(rw->banner_body), 0.0);
	gtk_label_set_wrap(GTK_LABEL(rw->banner_body), TRUE);
	gtk_box_append(GTK_BOX(rw->banner_box), rw->banner_title);
	gtk_box_append(GTK_BOX(rw->banner_box), rw->banner_body);
	gtk_box_append(GTK_BOX(rw->outer_vbox), rw->banner_box);

	g_object_set_data_full(G_OBJECT(rw->outer_vbox), "rw", rw, g_free);
	gtk_list_item_set_child(li, rw->outer_vbox);
	gtk_list_item_set_focusable(li, FALSE);
	GtkGesture* gesture = gtk_gesture_click_new();

	gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(gesture), 3);
	g_signal_connect(gesture, "pressed", G_CALLBACK(HandleMsgContextMenu),
					 NULL);
	gtk_widget_add_controller(GTK_WIDGET(rw->outer_vbox),
							  GTK_EVENT_CONTROLLER(gesture));
}
int ChatView_ResolveSilhouette(int nonce, YampMessage* msg, int mentioned) {
	guint n = g_list_model_get_n_items(G_LIST_MODEL(chat_store));
	for (guint i = 0; i < n; i++) {
		YampenChatMsgObject* obj =
			g_list_model_get_item(G_LIST_MODEL(chat_store), i);
		int match = yampen_chat_msg_object_get_nonce(obj) == nonce;
		g_object_unref(obj);
		if (match) {
			YampenChatMsgObject* repl =
				yampen_chat_msg_object_new(msg, 0, mentioned, nonce);
			g_list_store_splice(chat_store, i, 1, (gpointer*)&repl, 1);
			g_object_unref(repl);
			return 1;
		}
	}
	return 0;
}
void ChatView_SizeTextView(GtkWidget* tv, int maxw) {
	GtkTextView* view = GTK_TEXT_VIEW(tv);
	GtkTextBuffer* buf = gtk_text_view_get_buffer(view);

	gtk_text_view_set_wrap_mode(view, GTK_WRAP_NONE);
	gtk_widget_set_size_request(tv, -1, -1);

	int content_w = 0;
	GtkTextIter it;
	gtk_text_buffer_get_start_iter(buf, &it);
	do {
		if (!gtk_text_iter_ends_line(&it))
			gtk_text_iter_forward_to_line_end(&it);
		GdkRectangle r;
		gtk_text_view_get_iter_location(view, &it, &r);
		content_w = MAX(content_w, r.x + r.width);
	} while (gtk_text_iter_forward_line(&it));

	GtkStyleContext* sc = gtk_widget_get_style_context(tv);
	GtkBorder pad, bor;
	gtk_style_context_get_padding(sc, &pad);
	gtk_style_context_get_border(sc, &bor);

	int w = content_w + gtk_text_view_get_left_margin(view) +
			gtk_text_view_get_right_margin(view) + pad.left + pad.right +
			bor.left + bor.right + 2;

	if (w > maxw) {
		gtk_text_view_set_wrap_mode(view, GTK_WRAP_WORD_CHAR);
		w = maxw;
	}
	gtk_widget_set_size_request(tv, w, -1);
}
void ChatView_Bind(GtkSignalListItemFactory* f, GtkListItem* li, gpointer d) {
	GtkWidget* root = gtk_list_item_get_child(li);

	YampenChatMsgObject* obj = gtk_list_item_get_item(li);
	YampMessage* msg = yampen_chat_msg_object_get_msg(obj);
	RowWidgets* rw = g_object_get_data(G_OBJECT(root), "rw");
	YampenRowKind kind = yampen_chat_msg_object_get_kind(obj);
	int mentioned = yampen_chat_msg_object_is_mentioned(obj);

	if (mentioned) {
		gtk_widget_add_css_class(rw->outer_vbox, "mentioned");
	} else {
		gtk_widget_remove_css_class(rw->outer_vbox, "mentioned");
	}
	gtk_widget_set_visible(rw->msgbox, kind == YAMPEN_ROW_MESSAGE);
	gtk_widget_set_visible(rw->sys_label, kind == YAMPEN_ROW_SYSTEM);
	gtk_widget_set_visible(rw->banner_box, kind == YAMPEN_ROW_BANNER);

	if (kind != YAMPEN_ROW_MESSAGE) {
		gtk_widget_set_visible(rw->reply_box, FALSE);
		free(rw->msgid);
		rw->msgid = NULL;
		g_object_set_data(G_OBJECT(root), "msg_obj",
						  NULL); // stale pointer otherwise
		g_object_set_data(G_OBJECT(root), "own", (void*)0);
		if (kind == YAMPEN_ROW_SYSTEM) {
			gtk_label_set_markup(GTK_LABEL(rw->sys_label),
								 yampen_chat_msg_object_get_text(obj));
		} else {
			gtk_label_set_text(GTK_LABEL(rw->banner_title),
							   yampen_chat_msg_object_get_title(obj));
			gtk_label_set_markup(GTK_LABEL(rw->banner_body),
								 yampen_chat_msg_object_get_text(obj));
		}
		return;
	}

	int pending = yampen_chat_msg_object_is_silhouette(obj);
	guint pos = gtk_list_item_get_position(li);

	// grouped = previous item has the same author
	gboolean grouped = FALSE;
	if (pos > 0) {
		YampenChatMsgObject* prev =
			g_list_model_get_item(G_LIST_MODEL(chat_store), pos - 1);
		YampMessage* pm = yampen_chat_msg_object_get_msg(prev);
		grouped =
			pm && strcmp(pm->author->id, msg->author->id) == 0 && !msg->reply;
		g_object_unref(prev); // get_item returns a new ref
	}
	gtk_widget_set_visible(rw->avatar, !grouped);
	gtk_widget_set_visible(rw->spacer, grouped);
	gtk_widget_set_visible(rw->header, !grouped);


	const char* cached = GetPfpPath(msg->author->id);
	if (cached && g_file_test(cached, G_FILE_TEST_IS_REGULAR)) {
		gtk_image_set_from_file(GTK_IMAGE(rw->avatar), cached);
	} else {
		char defaultpfppath[64];
		snprintf(defaultpfppath, sizeof(defaultpfppath),
				 "/org/yampen/assets/pfps/default%i.png",
				 GetDefaultPfp(msg->author->id));
		gtk_image_set_from_resource(GTK_IMAGE(rw->avatar), defaultpfppath);
	}

	char* display_name = msg->author->displayname ? msg->author->displayname
												  : msg->author->username;
	gtk_label_set_text(GTK_LABEL(rw->name), display_name);


	if (msg->reply) {
		char* author_display_name = msg->reply->author->displayname
										? msg->reply->author->displayname
										: msg->reply->author->username;
		gtk_label_set_text(GTK_LABEL(rw->reply_name), author_display_name);
		gtk_label_set_text(GTK_LABEL(rw->reply_content), msg->reply->content);
		gtk_widget_set_visible(rw->reply_box, 1);
	} else {
		gtk_widget_set_visible(rw->reply_box, 0);
	}

	struct tm tm;
#ifdef _WIN32
	localtime_s(&tm, &msg->timestamp);
#else
	localtime_r(&msg->timestamp, &tm);
#endif
	char timestamp_buf[6];
	strftime(timestamp_buf, sizeof timestamp_buf, "%H:%M", &tm);
	gtk_label_set_text(GTK_LABEL(rw->time), timestamp_buf);

	GtkWidget* c = gtk_widget_get_first_child(rw->body);
	while (c) {
		GtkWidget* next = gtk_widget_get_next_sibling(c);
		if (c != rw->content)
			gtk_box_remove(GTK_BOX(rw->body), c);
		c = next;
	}
	gtk_text_buffer_set_text(rw->ctx.buf, "", 0);
	BuildMarkdownMessageWidget(&rw->ctx, msg->content ? msg->content : "");
	int maxw =
		MAX(200, gtk_widget_get_width(chatarea) - 42 - 40); // avatar + margins
	ChatView_SizeTextView(rw->content, maxw);
	gtk_widget_set_opacity(rw->content, pending ? 0.5 : 1.0);
	if (msg->content && strlen(msg->content)) {
		gtk_widget_set_visible(rw->body, 1);
	} else {
		gtk_widget_set_visible(rw->body, 0);
	}
	PushAttachments(rw->body, msg);

	free(rw->msgid);
	rw->msgid = dup0(msg->id);
	if (strcmp(msg->author->id, curUserID) == 0) {
		g_object_set_data(G_OBJECT(rw->outer_vbox), "own", (void*)1);
	} else {
		g_object_set_data(G_OBJECT(rw->outer_vbox), "own", (void*)0);
	}
	g_object_set_data(G_OBJECT(rw->outer_vbox), "msg_obj",
					  yampen_chat_msg_object_get_msg(obj));
}