#pragma once
#include <gtk/gtk.h>
typedef struct {
	GtkTextView* tv;
	GtkTextBuffer* buf;
	GtkWidget* popover;
	GtkWidget* box;
	GtkTextMark* mark;
	GtkWidget* btns[8];
	unsigned int count; // if this is 0 the thing isn't there
	unsigned int sel;
} MentionPayload;
void MentionPopoverClose(MentionPayload* payload);
void MentionPopoverHide(MentionPayload* payload);
void MentionPopoverInit(MentionPayload* payload, GtkTextView* tv);
void MentionPopoverSelect(MentionPayload* payload, guint i);
void MentionPopoverInsert(MentionPayload* payload, const char* id);