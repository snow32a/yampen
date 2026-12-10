#pragma once
#include <yamp.h>
#include <gtk/gtk.h>
char* JoinUsernames(YampUser** people, int n);
void SetSpaceInitials(GtkWidget* lbl, const char* dpyname);