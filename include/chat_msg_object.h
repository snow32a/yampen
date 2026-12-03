#pragma once

#include <glib-object.h>
#include <yamp.h>

G_BEGIN_DECLS

typedef enum {
	YAMPEN_ROW_MESSAGE,
	YAMPEN_ROW_SYSTEM,
	YAMPEN_ROW_BANNER,
} YampenRowKind;

#define YAMPEN_TYPE_CHAT_MSG_OBJECT (yampen_chat_msg_object_get_type())
G_DECLARE_FINAL_TYPE(YampenChatMsgObject, yampen_chat_msg_object, YAMPEN, CHAT_MSG_OBJECT, GObject)

YampenChatMsgObject *yampen_chat_msg_object_new(YampMessage* msg, int isSilhouette, int mentioned, int nonce);
YampenChatMsgObject* yampen_chat_msg_object_new_system(const char* markup);
YampenChatMsgObject* yampen_chat_msg_object_new_banner(const char* title,
                                                       const char* body_markup);
YampenRowKind yampen_chat_msg_object_get_kind(YampenChatMsgObject* o);
const char*   yampen_chat_msg_object_get_title(YampenChatMsgObject* o);
const char*   yampen_chat_msg_object_get_text(YampenChatMsgObject* o);

void yampen_chat_msg_object_set_nonce(YampenChatMsgObject* obj, YampMessage* msg);
YampMessage* yampen_chat_msg_object_get_msg(YampenChatMsgObject* obj);
int yampen_chat_msg_object_is_silhouette(YampenChatMsgObject* obj);
int yampen_chat_msg_object_get_nonce(YampenChatMsgObject* obj);
int yampen_chat_msg_object_is_mentioned(YampenChatMsgObject* obj);

G_END_DECLS