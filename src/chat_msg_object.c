#include <glib-object.h>
#include <chat_msg_object.h>
#include <yamp.h>

struct _YampenChatMsgObject {
    GObject parent_instance;
    YampMessage* msg;
    int isSilhouette;
    int mentioned;
    int nonce;
    YampenRowKind kind;
    char* title;
    char* text;
};

G_DEFINE_TYPE(YampenChatMsgObject, yampen_chat_msg_object, G_TYPE_OBJECT)

static void yampen_chat_msg_object_finalize(GObject* obj) {
    YampenChatMsgObject* self = YAMPEN_CHAT_MSG_OBJECT(obj);

    if (self->msg) {
        FreeMessageObject(self->msg);
        self->msg = NULL;
    }
    g_free(self->title);
    g_free(self->text);

    G_OBJECT_CLASS(yampen_chat_msg_object_parent_class)->finalize(obj);
}
static void yampen_chat_msg_object_class_init(YampenChatMsgObjectClass* klass) {
	G_OBJECT_CLASS(klass)->finalize = yampen_chat_msg_object_finalize;
}

static void yampen_chat_msg_object_init(YampenChatMsgObject* self) {}

YampenChatMsgObject* yampen_chat_msg_object_new(YampMessage* msg,
												int isSilhouette, int mentioned, int nonce) {
	YampenChatMsgObject* ret = g_object_new(YAMPEN_TYPE_CHAT_MSG_OBJECT, NULL);
	ret->isSilhouette = isSilhouette;
    ret->nonce = nonce;
    ret->mentioned = mentioned;
	ret->msg = DupMessageObject(msg);
	return ret;
}
void yampen_chat_msg_object_set_msg(YampenChatMsgObject* obj, YampMessage* msg) {
	YampMessage* copy = DupMessageObject(msg);
	FreeMessageObject(obj->msg);
	obj->msg = copy;
}
YampMessage* yampen_chat_msg_object_get_msg(YampenChatMsgObject* obj) {
    return obj->msg;
}
int yampen_chat_msg_object_is_silhouette(YampenChatMsgObject* obj) {
    return obj->isSilhouette;
}
int yampen_chat_msg_object_get_nonce(YampenChatMsgObject* obj) {
    return obj->nonce;
}
int yampen_chat_msg_object_is_mentioned(YampenChatMsgObject* obj) {
    return obj->mentioned;
}

YampenChatMsgObject* yampen_chat_msg_object_new_system(const char* markup) {
    YampenChatMsgObject* ret = g_object_new(YAMPEN_TYPE_CHAT_MSG_OBJECT, NULL);
    ret->kind = YAMPEN_ROW_SYSTEM;
    ret->nonce = -1;
    ret->text = g_strdup(markup);
    return ret;
}
YampenChatMsgObject* yampen_chat_msg_object_new_banner(const char* title,
                                                       const char* body_markup) {
    YampenChatMsgObject* ret = g_object_new(YAMPEN_TYPE_CHAT_MSG_OBJECT, NULL);
    ret->kind = YAMPEN_ROW_BANNER;
    ret->nonce = -1;
    ret->title = g_strdup(title);
    ret->text = g_strdup(body_markup);
    return ret;
}
YampenRowKind yampen_chat_msg_object_get_kind(YampenChatMsgObject* obj) {
    return obj->kind;
}
const char* yampen_chat_msg_object_get_title(YampenChatMsgObject* obj) {
    return obj->title;
}
const char* yampen_chat_msg_object_get_text(YampenChatMsgObject* obj) {
    return obj->text;
}