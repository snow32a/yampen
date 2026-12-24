#include "cjson/cJSON.h"
#include "glib.h"
#include "glibconfig.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <openssl/ssl.h>
#include "yamp.h"

#ifdef _WIN32
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <curl/curl.h>
typedef SOCKET socket_fd;
#else
#include <sys/socket.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netdb.h>
#include <curl/curl.h>
#endif
#define YAMP_PORT 5225

char* YampHTTPAddress;
static int MaxGCMembers;
typedef void (*YampFriendsListedCb)(YampUser** friends, int nfriends);
typedef void (*YampLoginResultCb)(char* token, int success);
typedef void (*YampRegisterResultCb)(char* token, int success);
typedef void (*YampAuthCb)(YampLoginData* payload);
typedef void (*YampChannelsFetchedCb)(YampChannel** channels, int n);
typedef void (*YampMessageHistoryCb)(YampMessage** msgs, int nmsgs, int hasmore,
									 int error);
typedef void (*YampFriendReqSentCb)(int success);
typedef void (*YampFriendReqResolvedCb)(char* username, int success);
typedef void (*YampFileUploaded)(char* filename, int success, void* userdata);
typedef void (*YampInviteCreatedCb)(char* code, int success, void* userdata);
typedef void (*YampGCEditCb)(int success, int err, void* userdata);

typedef struct {
	char* mime;
	unsigned char* file;
	int len;
	void* userdata;
} UploadFilePayload;

typedef struct {
	UploadFilePayload* payload;
	YampFileUploaded done;
	char* url;
} UploadJob;

typedef struct CallbackStackEntry {
	void(*callback);
	int reqid;
	struct CallbackStackEntry* before;
	struct CallbackStackEntry* after;
	char* endpoint;
	void* data;
} CallbackStackEntry;

static pthread_mutex_t CallbackLock = PTHREAD_MUTEX_INITIALIZER;
static int last_reqid = 0;

typedef struct SendItem {
	SSL* fd;
	int reqid;
	unsigned char* buf; // Fully framed complete payload to send
	uint32_t total;
	struct SendItem* next;
} SendItem;

static SendItem *SendHead = NULL, *SendTail = NULL;
static pthread_mutex_t SendLock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t SendCond = PTHREAD_COND_INITIALIZER;
static pthread_once_t SendOnce = PTHREAD_ONCE_INIT;


CallbackStackEntry* CallbackStack = NULL;
YampEventListener* EventListeners = NULL;
int ParseChannelArray(const cJSON* arr, YampChannel*** out);
int ParseRoleArray(const cJSON* arr, YampRole*** out);
YampRole** DupRoleArray(YampRole* const* a, int n);
void FreeRoleArray(YampRole** arr, int n);



#define container_of(ptr, type, member)                                        \
	((type*)((char*)(ptr) - offsetof(type, member)))

static char* dup0(const char* s) { return s ? strdup(s) : NULL; }
static void CopyID(char* dst, size_t cap, const char* src) {
	strncpy(dst, src ? src : "", cap);
}

static void AddOptionalString(cJSON* obj, const char* key, const char* val) {
	if (val == YAMP_UNCHANGED)
		return;
	if (val)
		cJSON_AddStringToObject(obj, key, val);
	else
		cJSON_AddNullToObject(obj, key); // explicit clear
}
static void AddOptionalInt(cJSON* obj, const char* key, int val) {
	if (val == (int)YAMP_UNCHANGED)
		return;
	if (val)
		cJSON_AddNumberToObject(obj, key, val);
	else
		cJSON_AddNullToObject(obj, key); // explicit clear
}


char* MakeDMChannel(const char* a, const char* b) {
	if (strcmp(a, b) < 0)
		return g_strdup_printf("%s|%s", a, b);
	else
		return g_strdup_printf("%s|%s", b, a);
}

int TLSYAMPSend(SSL* fd, void* payload, uint32_t size) {
	uint32_t NlSize = htonl(size);
	SSL_write(fd, &NlSize, 4);
	return SSL_write(fd, payload, size);
}
int TLSYAMPRecv(SSL* fd, char** payload, uint32_t* len) {
	if (SSL_read(fd, len, 4) > 0) {
		*len = ntohl(*len);
		*payload = malloc(*len + 1);
		int totalread = 0;
		while (totalread < *len) {
			int r = SSL_read(fd, *payload + totalread, *len - totalread);
			totalread += r;
		}
		(*payload)[*len] = '\0';
		return 1;
	}
	return 0;
}

static char* JsonStrOrNull(cJSON* obj, const char* key) {
	cJSON* item = cJSON_GetObjectItem(obj, key);
	return cJSON_IsString(item) ? item->valuestring : NULL;
}

YampSpace* ParseSpaceObject(cJSON* raw) {
	YampSpace sp = {0};

	char* id = JsonStrOrNull(raw, "id");
	if (id)
		CopyID(sp.id, sizeof sp.id, id);

	sp.name = JsonStrOrNull(raw, "name");
	sp.displayname = JsonStrOrNull(raw, "display_name");
	sp.description = JsonStrOrNull(raw, "description");
	sp.banner = JsonStrOrNull(raw, "banner");
	sp.icon = JsonStrOrNull(raw, "icon");
	sp.owner = JsonStrOrNull(raw, "owner");

	cJSON* type = cJSON_GetObjectItem(raw, "type");
	sp.type = cJSON_IsNumber(type) ? type->valueint : 0;

	YampSpace* out = DupSpaceObject(&sp);
	out->nRoles = ParseRoleArray(cJSON_GetObjectItem(raw, "roles"), &out->roles);
	out->nOwnRoles =
		ParseRoleArray(cJSON_GetObjectItem(raw, "own_roles"), &out->ownRoles);
	out->nChannels =
		ParseChannelArray(cJSON_GetObjectItem(raw, "channels"), &out->channels);

	return out;
}




cJSON* CreateStatusJSON(YampStatus* status) {
	cJSON* stat = cJSON_CreateObject();
	cJSON_AddStringToObject(stat, "status", status->status);
	cJSON_AddStringToObject(stat, "rpc_desc", status->RPCDesc);
	cJSON_AddStringToObject(stat, "rpc_icon", status->RPCIcon);
	cJSON_AddStringToObject(stat, "rpc_name", status->RPCName);
	return stat;
}
YampStatus* ParseStatusJSON(cJSON* status) {
	YampStatus* stat = malloc(sizeof(*stat));
	stat->status =
		dup0(cJSON_GetStringValue(cJSON_GetObjectItem(status, "status")));
	stat->RPCDesc =
		dup0(cJSON_GetStringValue(cJSON_GetObjectItem(status, "rpc_desc")));
	stat->RPCIcon =
		dup0(cJSON_GetStringValue(cJSON_GetObjectItem(status, "rpc_icon")));
	stat->RPCName =
		dup0(cJSON_GetStringValue(cJSON_GetObjectItem(status, "rpc_name")));
	return stat;
}
void FreeStatusFields(YampStatus* stat) {
	if (!stat) {
		return;
	}
	free(stat->status);
	free(stat->RPCDesc);
	free(stat->RPCIcon);
	free(stat->RPCName);
}
void FreeStatusObject(YampStatus* stat) {
	if (!stat) {
		return;
	}
	FreeStatusFields(stat);
	free(stat);
}
YampStatus* DupStatusObject(YampStatus* stat) {
	if (!stat) {
		return NULL;
	}
	YampStatus* heapstat = malloc(sizeof(*heapstat));
	heapstat->status = dup0(stat->status);
	heapstat->RPCDesc = dup0(stat->RPCDesc);
	heapstat->RPCIcon = dup0(stat->RPCIcon);
	heapstat->RPCName = dup0(stat->RPCName);
	return heapstat;
}
void FreeUserFields(YampUser* u) {
	free(u->username);
	free(u->displayname);
	free(u->pfp);
	free(u->description);
	FreeStatusObject(u->status);
}
void FreeUserObject(YampUser* u) {
	if (!u)
		return;
	FreeUserFields(u);
	free(u);
}

cJSON* CreateUserJSON(YampUser* user) {
	cJSON* obj = cJSON_CreateObject();

	cJSON_AddStringToObject(obj, "id", user->id);
	cJSON_AddStringToObject(obj, "name", user->username);
	AddOptionalString(obj, "display_name", user->displayname);
	AddOptionalString(obj, "description", user->description);
	AddOptionalString(obj, "banner", user->banner);
	AddOptionalString(obj, "avatar", user->pfp);

	if (user->status) {
		cJSON* status_obj = CreateStatusJSON(user->status);
		cJSON_AddItemToObject(obj, "status", status_obj);
	}

	return obj;
}

YampUser* DupUserObject(YampUser* usr) {
	YampUser* heapusr = malloc(sizeof(*heapusr));
	*heapusr = *usr;
	heapusr->username = dup0(usr->username);
	heapusr->displayname = dup0(usr->displayname);
	heapusr->description = dup0(usr->description);
	heapusr->pfp = dup0(usr->pfp);

	heapusr->status = DupStatusObject(usr->status);
	return heapusr;
}

YampUser* ParseUserJSON(cJSON* rawusr) {
	YampUser usr = {0};
	strncpy(usr.id, cJSON_GetObjectItem(rawusr, "id")->valuestring, 17);
	usr.username = (cJSON_GetObjectItem(rawusr, "name")->valuestring);
	cJSON* rawdisp = cJSON_GetObjectItem(rawusr, "display_name");
	if (rawdisp) {
		usr.displayname = (rawdisp->valuestring);
	} else {
		usr.displayname = NULL;
	}
	cJSON* rawdesc = cJSON_GetObjectItem(rawusr, "description");
	if (rawdesc) {
		usr.description = (rawdesc->valuestring);
	} else {
		usr.description = NULL;
	}
	cJSON* rawpfp = cJSON_GetObjectItem(rawusr, "avatar");
	if (rawpfp) {
		usr.pfp = (rawpfp->valuestring);
	} else {
		usr.pfp = NULL;
	}
	cJSON* rawbanner = cJSON_GetObjectItem(rawusr, "banner");
	if (rawbanner) {
		usr.banner = (rawbanner->valuestring);
	} else {
		usr.banner = NULL;
	}
	cJSON* rawstatus = cJSON_GetObjectItem(rawusr, "status");
	usr.status = NULL;
	if (rawstatus) {
		usr.status = ParseStatusJSON(rawstatus);
	}

	return DupUserObject(&usr);
}


cJSON* CreateSpaceJSON(YampSpace* in) {
	if (!in) {
		return NULL;
	}
	cJSON* out = cJSON_CreateObject();
	AddOptionalString(out, "id", in->id);
	AddOptionalString(out, "name", in->name);
	AddOptionalString(out, "display_name", in->displayname);
	AddOptionalString(out, "icon", in->icon);
	AddOptionalString(out, "banner", in->banner);
	AddOptionalString(out, "description", in->description);
	AddOptionalString(out, "owner", in->owner);
	AddOptionalInt(out, "type", in->type);
	return out;
}
YampSpace* DupSpaceObject(YampSpace* in) {
	YampSpace* heapspace = calloc(1, sizeof(*heapspace));
	strncpy(heapspace->id, in->id, 17);
	heapspace->name = dup0(in->name);
	heapspace->displayname = dup0(in->displayname);
	heapspace->icon = dup0(in->icon);
	heapspace->banner = dup0(in->banner);
	heapspace->description = dup0(in->description);
	heapspace->owner = dup0(in->owner);
	heapspace->type = in->type;

	if (in->roles && in->nRoles > 0) {
		heapspace->roles = DupRoleArray(in->roles, in->nRoles);
		heapspace->nRoles = heapspace->roles ? in->nRoles : 0;
	}
	if (in->ownRoles && in->nOwnRoles > 0) {
		heapspace->ownRoles = DupRoleArray(in->ownRoles, in->nOwnRoles);
		heapspace->nOwnRoles = heapspace->ownRoles ? in->nOwnRoles : 0;
	}
	if (in->channels && in->nChannels > 0) {
		heapspace->channels = DupChannelArray(in->channels, in->nChannels);
		heapspace->nChannels = heapspace->channels ? in->nChannels : 0;
	}
	return heapspace;
}

void FreeSpaceObject(YampSpace* in) {
	if (!in)
		return;
	FreeRoleArray(in->roles, in->nRoles);
	FreeRoleArray(in->ownRoles, in->nOwnRoles);
	for (int i = 0; i < in->nChannels; i++)
		FreeChannelObject(in->channels[i]);
	free(in->channels);
	free(in->name);
	free(in->displayname);
	free(in->icon);
	free(in->banner);
	free(in->description);
	free(in->owner);
	free(in);
}
YampSpace** DupSpaceArray(const YampSpace** a, int n) {
	YampSpace** r = malloc(sizeof(YampSpace*) * (n ? n : 1));
	for (int i = 0; i < n; i++)
		r[i] = DupSpaceObject(a[i]);
	return r;
}
void FreeSpaceArray(YampSpace** a, int n) {
	if (!a)
		return;
	for (int i = 0; i < n; i++)
		FreeSpaceObject(a[i]);
	free(a);
}


YampChannel* RecursiveParseChannel(const cJSON* raw) {
	if (!cJSON_IsObject(raw))
		return NULL;

	YampChannel* ret = calloc(1, sizeof *ret);
	if (!ret)
		return NULL;

	const cJSON* pos = cJSON_GetObjectItem(raw, "position");
	ret->pos = cJSON_IsNumber(pos) ? pos->valueint : 0;

	const cJSON* type = cJSON_GetObjectItem(raw, "type");
	if (!cJSON_IsNumber(type)) {
		free(ret);
		return NULL;
	}
	ret->type = type->valueint;

	const cJSON* id = cJSON_GetObjectItem(raw, "id");
	if (!cJSON_IsString(id) || !id->valuestring) {
		free(ret);
		return NULL;
	}
	snprintf(ret->id, sizeof ret->id, "%s", id->valuestring);

	const cJSON* name = cJSON_GetObjectItem(raw, "name");
	const cJSON* icon = cJSON_GetObjectItem(raw, "icon");
	const cJSON* parent = cJSON_GetObjectItem(raw, "parent");
	const cJSON* owner = cJSON_GetObjectItem(raw, "owner");
	const cJSON* space = cJSON_GetObjectItem(raw, "space");

	ret->name = cJSON_IsString(name) ? dup0(name->valuestring) : NULL;
	ret->icon = cJSON_IsString(icon) ? dup0(icon->valuestring) : NULL;
	ret->parent = cJSON_IsString(parent) ? dup0(parent->valuestring) : NULL;
	ret->owner = cJSON_IsString(owner) ? dup0(owner->valuestring) : NULL;
	ret->space = cJSON_IsString(space) ? dup0(space->valuestring) : NULL;

	const cJSON* children = cJSON_GetObjectItem(raw, "children");
	if (cJSON_IsArray(children)) {
		int n = cJSON_GetArraySize(children);
		if (n > 0) {
			ret->children = calloc(n, sizeof *ret->children);
			if (ret->children) {
				int i = 0;
				const cJSON* child;
				cJSON_ArrayForEach(child, children) {
					YampChannel* c = RecursiveParseChannel(child);
					if (c)
						ret->children[i++] = c;
				}
				ret->nchildren = i;
			}
		}
	}

	const cJSON* members = cJSON_GetObjectItem(raw, "members");
	if (cJSON_IsArray(members)) {
		int n = cJSON_GetArraySize(members);
		if (n > 0) {
			ret->people = calloc(n, sizeof *ret->people);
			if (ret->people) {
				int i = 0;
				const cJSON* m;
				cJSON_ArrayForEach(m, members) ret->people[i++] =
					ParseUserJSON(m);
				ret->npeople = i;
			}
		}
	}

	return ret;
}
YampChannel DupChannelObjectFields(const YampChannel* s) {
	YampChannel c = *s;

	c.name = dup0(s->name);
	c.icon = dup0(s->icon);
	c.parent = dup0(s->parent);
	c.owner = dup0(s->owner);
	c.space = dup0(s->space);

	c.children = NULL;
	c.nchildren = 0;
	if (s->nchildren && s->children) {
		c.children = malloc(s->nchildren * sizeof *c.children);
		for (int i = 0; i < s->nchildren; i++)
			c.children[i] = DupChannelObject(s->children[i]);
		c.nchildren = s->nchildren;
	}

	c.people = NULL;
	c.npeople = 0;
	if (s->npeople && s->people) {
		c.people = malloc(s->npeople * sizeof *c.people);
		for (int i = 0; i < s->npeople; i++)
			c.people[i] = DupUserObject(s->people[i]);
		c.npeople = s->npeople;
	}

	return c;
}
YampChannel* DupChannelObject(const YampChannel* s) {
	YampChannel* c = malloc(sizeof(YampChannel));
	*c = DupChannelObjectFields(s);
	return c;
}
YampChannel** DupChannelArray(YampChannel** arr, int narr) {
	YampChannel** c = malloc(sizeof(YampChannel*) * narr);
	for (int i = 0; i < narr; i++) {
		c[i] = DupChannelObject(arr[i]);
	}
	return c;
}
void FreeChannelObject(YampChannel* ch) {
	if (!ch) {
		return;
	}
	free(ch->name);
	free(ch->parent);
	free(ch->icon);
	free(ch->space);
	free(ch->owner);
	for (int i = 0; i < ch->npeople; i++) {
		FreeUserObject(ch->people[i]);
	}
	free(ch->people);
	for (int i = 0; i < ch->nchildren; i++) {
		FreeChannelObject(ch->children[i]); // TODO make these YampChannel**
											// later, like for people are
	}
	free(ch->children);
	free(ch);
}
void FreeChannelArray(YampChannel** ch, int n) {
	for (int i = 0; i < n; i++) {
		FreeChannelObject(ch[i]);
	}
}

void FreeRoleObject(YampRole* r) {
	if (!r)
		return;
	free(r->name);
	free(r);
}
void FreeRoleArray(YampRole** arr, int n) {
	if (!arr)
		return;
	for (int i = 0; i < n; i++)
		FreeRoleObject(arr[i]);
	free(arr);
}
YampRole* DupRoleObject(const YampRole* in) {
	if (!in)
		return NULL;
	YampRole* r = malloc(sizeof *r);
	if (!r)
		return NULL;
	*r = *in;
	r->name = dup0(in->name);
	return r;
}
YampRole** DupRoleArray(YampRole* const* a, int n) {
	YampRole** r = calloc(n ? n : 1, sizeof *r);
	if (!r)
		return NULL;
	for (int i = 0; i < n; i++)
		r[i] = DupRoleObject(a[i]);
	return r;
}

// server sends perms as a decimal string, since a full uint64 doesn't fit in
// a JSON double
YampRole* ParseRoleJSON(const cJSON* raw) {
	if (!cJSON_IsObject(raw))
		return NULL;
	const cJSON* id = cJSON_GetObjectItem(raw, "id");
	if (!cJSON_IsString(id) || !id->valuestring)
		return NULL;

	YampRole* r = calloc(1, sizeof *r);
	if (!r)
		return NULL;
	snprintf(r->id, sizeof r->id, "%s", id->valuestring);

	const cJSON* name = cJSON_GetObjectItem(raw, "name");
	const cJSON* idx = cJSON_GetObjectItem(raw, "index");
	const cJSON* perms = cJSON_GetObjectItem(raw, "perms");

	r->name = cJSON_IsString(name) ? dup0(name->valuestring) : NULL;
	r->idx = cJSON_IsNumber(idx) ? idx->valueint : 0;
	r->perms = (YampPerms)strtoull(perms->valuestring, NULL, 10);
	return r;
}

// Returns the count, *out is NULL when there are none
// Invalid entries are skipped, so the array stays compact.
int ParseRoleArray(const cJSON* arr, YampRole*** out) {
	*out = NULL;
	if (!cJSON_IsArray(arr))
		return 0;
	int n = cJSON_GetArraySize(arr);
	if (n <= 0)
		return 0;
	YampRole** v = calloc(n, sizeof *v);
	if (!v)
		return 0;
	int k = 0;
	const cJSON* it;
	cJSON_ArrayForEach(it, arr) {
		YampRole* r = ParseRoleJSON(it);
		if (r)
			v[k++] = r;
	}
	if (!k) {
		free(v);
		return 0;
	}
	*out = v;
	return k;
}

int ParseChannelArray(const cJSON* arr, YampChannel*** out) {
	*out = NULL;
	if (!cJSON_IsArray(arr))
		return 0;
	int n = cJSON_GetArraySize(arr);
	if (n <= 0)
		return 0;
	YampChannel** v = calloc(n, sizeof *v);
	if (!v)
		return 0;
	int k = 0;
	const cJSON* it;
	cJSON_ArrayForEach(it, arr) {
		YampChannel* c = RecursiveParseChannel(it);
		if (c)
			v[k++] = c;
	}
	if (!k) {
		free(v);
		return 0;
	}
	*out = v;
	return k;
}
void FreeMessageFields(YampMessage* msg) {
	if (!msg)
		return;
	FreeUserObject(msg->author);
	free(msg->content);
	msg->content = NULL;
	if (msg->reply) {
		FreeMessageObject(msg->reply);
		msg->reply = NULL;
	}
	for (int i = 0; i < msg->nAttachments; i++) {
		FreeAttachmentObject(msg->attachments[i]);
	}
	free(msg->attachments);
	msg->attachments = NULL;
	msg->nAttachments = 0;
}

void FreeMessageObject(YampMessage* msg) {
	if (!msg)
		return;
	FreeMessageFields(msg);
	free(msg);
}
void FreeMessageArray(YampMessage** msg, int n) {
	for (int i = 0; i < n; i++) {
		FreeMessageObject(msg[i]);
	}
}
cJSON* CreateAttachmentJSON(YampAttachment* attachment) {
	cJSON* obj = cJSON_CreateObject();
	cJSON_AddStringToObject(obj, "url", attachment->url);
	cJSON_AddStringToObject(obj, "mime", attachment->mime);
	cJSON_AddStringToObject(obj, "filename", attachment->filename);
	return obj; // very meowsome
}
YampAttachment* AllocAttachmentType(YampAttachment* attachment) {
	YampAttachment* ret = malloc(sizeof(*ret));
	*ret = *attachment;
	ret->url = dup0(attachment->url);
	ret->mime = dup0(attachment->mime);
	ret->filename = dup0(attachment->filename);
	return ret;
}

YampAttachment* DupAttachmentObject(YampAttachment* attachment) {
	if (!attachment) {
		return NULL;
	}
	YampAttachment* ret = malloc(sizeof(*ret));
	*ret = *attachment;
	ret->url = dup0(attachment->url);
	ret->mime = dup0(attachment->mime);
	ret->filename = dup0(attachment->filename);
	return ret;
}

void FreeAttachmentTypeFields(YampAttachment* attach) {
	free(attach->url);
	free(attach->mime);
	free(attach->filename);
}
void FreeAttachmentObject(YampAttachment* attach) {
	FreeAttachmentTypeFields(attach);
	free(attach);
}
void FreeAttachmentObjectFieldless(YampAttachment* attach) { free(attach); }
YampAttachment* ParseAttachmentJSON(cJSON* json) {
	YampAttachment attachment = {0};
	attachment.mime = cJSON_GetStringValue(cJSON_GetObjectItem(json, "mime"));
	attachment.url = cJSON_GetStringValue(cJSON_GetObjectItem(json, "url"));
	attachment.filename =
		cJSON_GetStringValue(cJSON_GetObjectItem(json, "filename"));
	attachment.filename = attachment.filename
							  ? attachment.filename
							  : attachment.url; // Substitute it for the url
	return AllocAttachmentType(&attachment);
}
char* ProcessAttachmentURL(char* input) {
	char* url;
	char* enc;
	size_t len;
	if (strstr(input, "://")) {
		enc = g_uri_escape_string(input, NULL, FALSE);
		len = strlen(YampHTTPAddress) + strlen(enc) + 16;
		url = malloc(len);
		snprintf(url, len, "%s/cdn/proxy?url=%s", YampHTTPAddress, enc);
	} else {
		enc = g_uri_escape_string(input, NULL, FALSE);
		len = strlen(YampHTTPAddress) + strlen(enc) + 14;
		url = malloc(len);
		snprintf(url, len, "%s/cdn/content/%s", YampHTTPAddress, enc);
	}
	g_free(enc);
	return url;
}
void FreeMentionObject(YampMention* m) { free(m); }

YampMention* DupMentionObject(const YampMention* m) {
	if (!m)
		return NULL;
	YampMention* r = malloc(sizeof(*r));
	*r = *m;
	return r;
}

YampMention* ParseMentionJSON(cJSON* json) {
	const char* uid = JsonStrOrNull(json, "user_id");
	const char* mid = JsonStrOrNull(json, "message_id");
	if (!uid)
		return NULL;
	YampMention* m = calloc(1, sizeof(*m));
	if (!m)
		return NULL;
	CopyID(m->uid, sizeof(m->uid) - 1, uid);
	CopyID(m->mid, sizeof(m->mid) - 1, mid);
	return m;
}

cJSON* CreateMentionJSON(const YampMention* m) {
	cJSON* obj = cJSON_CreateObject();
	cJSON_AddStringToObject(obj, "user_id", m->uid);
	return obj;
}
YampMessage* ParseMessageObject(cJSON* object) {
	YampMessage* msg = malloc(sizeof(YampMessage));
	*msg = (YampMessage){0};
	msg->author = ParseUserJSON(cJSON_GetObjectItem(object, "author"));
	msg->content = strdup(cJSON_GetObjectItem(object, "content")->valuestring);
	strncpy(msg->channel, cJSON_GetObjectItem(object, "channel")->valuestring,
			34);
	if (cJSON_GetObjectItem(object, "reply")) {
		msg->reply = ParseMessageObject(cJSON_GetObjectItem(object, "reply"));
	}
	strncpy(msg->id, cJSON_GetObjectItem(object, "id")->valuestring, 17);
	msg->timestamp = cJSON_GetObjectItem(object, "timestamp")->valueint;
	msg->type = cJSON_GetObjectItem(object, "type")->valueint;
	cJSON* attarr = cJSON_GetObjectItem(object, "attachments");
	if (attarr) {
		for (int i = 0; i < cJSON_GetArraySize(attarr); i++) {
			YampAttachment* attach =
				ParseAttachmentJSON(cJSON_GetArrayItem(attarr, i));
			if (attach) {
				msg->attachments =
					realloc(msg->attachments,
							(msg->nAttachments + 1) * sizeof(YampAttachment*));
				msg->attachments[msg->nAttachments] = attach;
				msg->nAttachments++;
			}
		}
	}
	cJSON* mentarr = cJSON_GetObjectItem(object, "mentions");
	if (cJSON_IsArray(mentarr)) {
		int n = cJSON_GetArraySize(mentarr);
		if (n > 0) {
			msg->mentions = calloc(n, sizeof(YampMention*));
			if (msg->mentions) {
				for (int i = 0; i < n; i++) {
					YampMention* m =
						ParseMentionJSON(cJSON_GetArrayItem(mentarr, i));
					if (m)
						msg->mentions[msg->nMentions++] = m;
				}
			}
		}
	}
	return msg;
}
YampMessage* DupMessageObject(YampMessage* msg) {
	YampMessage* heapmsg = malloc(sizeof(YampMessage));
	*heapmsg = *msg;
	heapmsg->content = strdup(msg->content);
	heapmsg->author = DupUserObject(heapmsg->author);
	if (msg->reply) {
		heapmsg->reply = DupMessageObject(msg->reply);
	}
	if (msg->attachments) {
		heapmsg->attachments =
			malloc(sizeof(YampAttachment*) * (heapmsg->nAttachments));
		for (int i = 0; i < heapmsg->nAttachments; i++) {
			heapmsg->attachments[i] = DupAttachmentObject(msg->attachments[i]);
		}
	}
	heapmsg->mentions = NULL;
	if (msg->mentions && msg->nMentions) {
		heapmsg->mentions = malloc(sizeof(YampMention*) * msg->nMentions);
		for (int i = 0; i < msg->nMentions; i++)
			heapmsg->mentions[i] = DupMentionObject(msg->mentions[i]);
	}
	return heapmsg;
}
YampMessage** DupMessageArray(YampMessage** msg, int n) {
	YampMessage** heaparr = malloc(sizeof(YampMessage*) * n);
	for (int i = 0; i < n; i++) {
		heaparr[i] = DupMessageObject(msg[i]);
	}
	return heaparr;
}

typedef struct {
	unsigned char* buf;
	int len;
} curl_buffer;
size_t curl_buffer_write(char* ptr, size_t size, size_t nmemb, void* userdata) {
	curl_buffer* buf = userdata;
	buf->buf = realloc(buf->buf, buf->len + nmemb);
	memcpy(buf->buf + buf->len, ptr, nmemb);
	buf->len += nmemb;
	return nmemb;
}

static void* UploadWorker(void* arg) {
	UploadJob* job = arg;
	UploadFilePayload* payload = job->payload;

	size_t mlen = strlen(payload->mime) + 32;
	char* mime = malloc(mlen);
	snprintf(mime, mlen, "Content-Type: %s", payload->mime);

	struct curl_slist* headers = NULL;
	headers = curl_slist_append(headers, mime);
	headers = curl_slist_append(headers, "Expect:");

	curl_buffer respbuf = {0};
	CURL* curl = curl_easy_init();
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
	curl_easy_setopt(curl, CURLOPT_URL, job->url);
	curl_easy_setopt(curl, CURLOPT_POST, 1L);
	curl_easy_setopt(curl, CURLOPT_POSTFIELDS, payload->file);
	curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE,
					 (curl_off_t)payload->len);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_buffer_write);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &respbuf);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL,
					 1L); // required for threaded curl on POSIX

	char* filename_out = NULL;
	CURLcode rc = curl_easy_perform(curl);
	long http_code = 0;
	if (rc == CURLE_OK) {
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
		if ((http_code == 200 || http_code == 201) && respbuf.buf) {
			cJSON* resp =
				cJSON_ParseWithLength((char*)respbuf.buf, respbuf.len);
			cJSON* fn = resp ? cJSON_GetObjectItem(resp, "filename") : NULL;
			if (cJSON_IsString(fn))
				filename_out = strdup(fn->valuestring);
			cJSON_Delete(resp);
		} else {
			printf("file upload returned %ld\n", http_code);
		}
	}
	if (job->done) // NOTE: runs on this worker thread
		job->done(filename_out, filename_out != NULL, payload->userdata);

	free(filename_out);
	free(respbuf.buf);
	curl_slist_free_all(headers);
	curl_easy_cleanup(curl);
	free(mime);
	free(job->url);
	free(payload->mime);
	free(payload->file);
	free(payload);
	free(job);
	return NULL;
}
void HandleResponse(cJSON* srvr, CallbackStackEntry* callback_entry,
					int success, int err) {
	cJSON* response = cJSON_GetObjectItem(srvr, "response");
	const char* ep = callback_entry->endpoint;
	void* cb = callback_entry->callback;
	void* dat = callback_entry->data;

	if (strcmp(ep, "ListFriends") == 0) {
		if (!cb)
			return;
		cJSON* rawfriends = cJSON_GetObjectItem(response, "friends");
		int n = cJSON_IsArray(rawfriends) ? cJSON_GetArraySize(rawfriends) : 0;
		YampUser** friends = malloc(sizeof(YampUser*) * (n ? n : 1));
		for (int i = 0; i < n; i++) {
			friends[i] = ParseUserJSON(cJSON_GetArrayItem(rawfriends, i));
		}
		((YampFriendsListedCb)cb)(friends, n);

	} else if (strcmp(ep, "login") == 0) {
		if (!cb)
			return;
		char* tok = NULL;
		if (success) {
			tok = cJSON_GetObjectItem(response, "token")->valuestring;
		}
		((YampLoginResultCb)cb)(tok, success);

	} else if (strcmp(ep, "register") == 0) {
		if (!cb)
			return;
		char* tok = NULL;
		if (success) {
			tok = cJSON_GetObjectItem(response, "token")->valuestring;
		}
		((YampRegisterResultCb)cb)(tok, success);

	} else if (strcmp(ep, "auth") == 0) {
		if (!success) {
			((YampAuthCb)cb)(NULL); // an error happened
			return;
		}
		cJSON* http = cJSON_GetObjectItem(response, "yamp-http");
		cJSON* maxgcmem = cJSON_GetObjectItem(response, "max_gc_members");
		free(YampHTTPAddress);
		YampHTTPAddress =
			cJSON_IsString(http) ? strdup(http->valuestring) : NULL;
		MaxGCMembers = maxgcmem ? maxgcmem->valueint : -1;
		if (!cb)
			return;

		cJSON* raw_incoming_fq = cJSON_GetObjectItem(response, "incoming_fq");
		cJSON* raw_outgoing_fq = cJSON_GetObjectItem(response, "outgoing_fq");
		cJSON* rawspaces = cJSON_GetObjectItem(response, "spaces");
		cJSON* rawconvs = cJSON_GetObjectItem(response, "conversations");
		cJSON* rawfriends = cJSON_GetObjectItem(response, "friends");

		int nincfq = cJSON_IsArray(raw_incoming_fq)
						 ? cJSON_GetArraySize(raw_incoming_fq)
						 : 0;
		int noutfq = cJSON_IsArray(raw_outgoing_fq)
						 ? cJSON_GetArraySize(raw_outgoing_fq)
						 : 0;
		int nspaces =
			cJSON_IsArray(rawspaces) ? cJSON_GetArraySize(rawspaces) : 0;
		int nconvs = cJSON_IsArray(rawconvs) ? cJSON_GetArraySize(rawconvs) : 0;
		int nfriends =
			cJSON_IsArray(rawfriends) ? cJSON_GetArraySize(rawfriends) : 0;

		YampUser** incoming_fq =
			malloc(sizeof(YampUser*) * (nincfq ? nincfq : 1));
		YampUser** outgoing_fq =
			malloc(sizeof(YampUser*) * (noutfq ? noutfq : 1));
		YampSpace** spaces = malloc(sizeof(YampSpace*) * (nspaces ? nspaces : 1));
		YampChannel** convs =
			malloc(sizeof(YampChannel) * (nconvs ? nconvs : 1));
		YampUser** friends =
			malloc(sizeof(YampUser*) * (nfriends ? nfriends : 1));

		for (int i = 0; i < nincfq; i++)
			incoming_fq[i] =
				ParseUserJSON(cJSON_GetArrayItem(raw_incoming_fq, i));
		for (int i = 0; i < noutfq; i++)
			outgoing_fq[i] =
				ParseUserJSON(cJSON_GetArrayItem(raw_outgoing_fq, i));
		for (int i = 0; i < nspaces; i++)
			spaces[i] = ParseSpaceObject(cJSON_GetArrayItem(rawspaces, i));
		for (int i = 0; i < nconvs; i++)
			convs[i] = RecursiveParseChannel(cJSON_GetArrayItem(rawconvs, i));
		for (int i = 0; i < nfriends; i++)
			friends[i] = ParseUserJSON(cJSON_GetArrayItem(rawfriends, i));

		YampLoginData* heapdat = malloc(sizeof(YampLoginData));
		heapdat->usr = ParseUserJSON(cJSON_GetObjectItem(response, "user"));
		heapdat->conversations = convs;
		heapdat->nconversations = nconvs;
		heapdat->friends = friends;
		heapdat->nfriends = nfriends;
		heapdat->spaces = spaces;
		heapdat->nspaces = nspaces;
		heapdat->incfq = incoming_fq;
		heapdat->fqcount = nincfq;
		heapdat->outfq = outgoing_fq;
		heapdat->outfqcount = noutfq;
		((YampAuthCb)cb)(heapdat);

	} else if (strcmp(ep, "GetChannels") == 0) {
		if (!cb)
			return;
		cJSON* channelarr = cJSON_GetObjectItem(response, "channels");
		int n = cJSON_IsArray(channelarr) ? cJSON_GetArraySize(channelarr) : 0;
		YampChannel** charr = malloc(sizeof(YampChannel*) * (n ? n : 1));
		for (int i = 0; i < n; i++) {
			charr[i] = RecursiveParseChannel(cJSON_GetArrayItem(channelarr, i));
		}
		((YampChannelsFetchedCb)cb)(charr, n);

	} else if (strcmp(ep, "GetMessageHistory") == 0) {
		if (!success) {
			return;
		}
		if (!cb)
			return;
		cJSON* msgarr = cJSON_GetObjectItem(response, "messages");
		int n = cJSON_IsArray(msgarr) ? cJSON_GetArraySize(msgarr) : 0;
		YampMessage** msgs = malloc(sizeof(YampMessage*) * (n ? n : 1));
		for (int i = 0; i < n; i++) {
			msgs[i] = ParseMessageObject(cJSON_GetArrayItem(msgarr, i));
		}
		((YampMessageHistoryCb)cb)(
			msgs, n, cJSON_GetObjectItem(response, "has_more")->valueint, err);
		for (int i = 0; i < n; i++) {
			FreeMessageObject(msgs[i]);
		}
		free(msgs);

	} else if (strcmp(ep, "SendFriendReq") == 0) {
		if (cb)
			((YampFriendReqSentCb)cb)(success);

	} else if (strcmp(ep, "AcceptFriendReq") == 0 ||
			   strcmp(ep, "DenyFriendReq") == 0) {
		if (cb)
			((YampFriendReqResolvedCb)cb)(callback_entry->data, success);
		free(callback_entry->data);
	} else if (strcmp(ep, "UploadFile") == 0) {
		UploadFilePayload* payload = dat;
		YampFileUploaded done = (YampFileUploaded)cb;
		cJSON* tokitem = cJSON_GetObjectItem(response, "upload_token");

		if (!success || !cJSON_IsString(tokitem) || !YampHTTPAddress) {
			if (done)
				done(NULL, 0, payload->userdata);
			free(payload->mime);
			free(payload->file);
			free(payload);
			return;
		}

		UploadJob* job = malloc(sizeof(*job));
		size_t ulen =
			strlen(YampHTTPAddress) + strlen(tokitem->valuestring) + 32;
		job->url = malloc(ulen);
		snprintf(job->url, ulen, "%s/cdn/upload/%s", YampHTTPAddress,
				 tokitem->valuestring);
		job->payload = payload;
		job->done = done;

		pthread_t t;
		if (pthread_create(&t, NULL, UploadWorker, job) == 0) {
			pthread_detach(t);
		} else {
			UploadWorker(job); // fall back to running inline
		}
	} else if (strcmp(ep, "JoinSpace") == 0) {
		// add a listener later
	} else if (strcmp(ep, "CreateSpaceInvite") == 0) {
		if (!cb)
			return;
		cJSON* code =
			success ? cJSON_GetObjectItem(response, "invite_code") : NULL;
		char* codestr = cJSON_IsString(code) ? code->valuestring : NULL;
		((YampInviteCreatedCb)cb)(codestr, codestr != NULL, dat);
	}
}
void YAMP_Init() { curl_global_init(CURL_GLOBAL_DEFAULT); }
void YAMPRegisterEventListener(YampEventListener* listener) {
	if (!listener)
		return;

	for (YampEventListener* cur = EventListeners; cur; cur = cur->next) {
		if (cur == listener)
			return;
	}

	listener->next = NULL;

	if (!EventListeners) {
		EventListeners = listener;
		return;
	}

	YampEventListener* last = EventListeners;
	while (last->next)
		last = last->next;

	last->next = listener;
}

static CallbackStackEntry* TakeCallback(int reqid) {
	pthread_mutex_lock(&CallbackLock);
	CallbackStackEntry* e = CallbackStack;
	for (; e; e = e->after) {
		if (e->reqid == reqid) {
			if (e->before)
				e->before->after = e->after;
			else
				CallbackStack = e->after;
			if (e->after)
				e->after->before = e->before;
			break;
		}
	}
	pthread_mutex_unlock(&CallbackLock);
	return e;
}

// A send that never made it onto the wire completes its callback with failure
static void FailRequest(int reqid) {
	CallbackStackEntry* e = TakeCallback(reqid);
	if (e) {
		HandleResponse(NULL, e, 0, -1);
		free(e);
	}
}

void* YAMPRecvLoop(void* fd) {
	uint32_t len;
	char* payload;
	while (1) {
		if (TLSYAMPRecv(fd, &payload, &len)) {
#ifdef YAMP_DEBUG_NET
			printf("[YAMP/net/srv_response] %s\n", payload);
#endif
			cJSON* srvr = cJSON_Parse(payload);
			cJSON* type = cJSON_GetObjectItem(srvr, "type");
			int reqid =
				cJSON_GetNumberValue(cJSON_GetObjectItem(srvr, "request_id"));
			int success = cJSON_IsTrue(cJSON_GetObjectItem(srvr, "success"));
			cJSON* errorobj = cJSON_GetObjectItem(srvr, "error");
			int error = 0;
			if (errorobj) {
				cJSON* errcode = cJSON_GetObjectItem(errorobj, "code");
				error = errcode->valueint;
			}
			if (!cJSON_IsString(type)) {
				goto cleanup; // bogus server
			}
			if (strcmp(type->valuestring, "response") == 0) {
				CallbackStackEntry* callback = TakeCallback(reqid);
				if (callback) {
					HandleResponse(srvr, callback, success, error);
					free(callback);
				}
			} else if (strcmp(type->valuestring, "event") == 0) {
				cJSON* event = cJSON_GetObjectItem(srvr, "event");
				cJSON* eventdata = cJSON_GetObjectItem(srvr, "data");

				if (!cJSON_IsString(event))
					goto event_done;

				const char* eventname = event->valuestring;

				if (strcmp(eventname, "MessageCreated") == 0) {
					cJSON* cnonce = cJSON_GetObjectItem(eventdata, "nonce");
					int nonce = cJSON_IsNumber(cnonce)
									? cJSON_GetNumberValue(cnonce)
									: -1;

					YampMessage* msg = ParseMessageObject(
						cJSON_GetObjectItem(eventdata, "message"));

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onReceiveIM)
							l->onReceiveIM(msg, nonce);
					}

					FreeMessageObject(msg);

				} else if (strcmp(eventname, "StatusUpdated") == 0) {
					char* user = JsonStrOrNull(eventdata, "user");
					YampStatus* status = ParseStatusJSON(
						cJSON_GetObjectItem(eventdata, "status"));

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onStatusUpdate)
							l->onStatusUpdate(user, status);
					}

					FreeStatusObject(status);

				} else if (strcmp(eventname, "FriendRequestReceived") == 0) {
					cJSON* from = cJSON_GetObjectItem(eventdata, "user");
					if (from) {
						YampUser* user = ParseUserJSON(from);
						if (user) {
							for (YampEventListener* l = EventListeners; l;
								 l = l->next) {
								if (l->onFriendRequestReceived)
									l->onFriendRequestReceived(user);
							}
							FreeUserObject(user);
						}
					}

				} else if (strcmp(eventname, "SpaceCreated") == 0) {
					YampSpace* space = ParseSpaceObject(eventdata);

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onNewSpace)
							l->onNewSpace(space);
					}

					FreeSpaceObject(space);
				} else if (strcmp(eventname, "FriendCreated") == 0) {
					YampUser* user = ParseUserJSON(eventdata);

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onNewFriend)
							l->onNewFriend(user);
					}

					FreeUserObject(user);

				} else if (strcmp(eventname, "ChannelCreated") == 0) {
					YampChannel* conversation = RecursiveParseChannel(
						cJSON_GetObjectItem(eventdata, "channel"));

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onNewChannel)
							l->onNewChannel(conversation);
					}

					FreeChannelObject(conversation);

				} else if (strcmp(eventname, "ChannelUpdated") == 0) {
					YampChannel* conversation = RecursiveParseChannel(
						cJSON_GetObjectItem(eventdata, "channel"));

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onChannelUpdated)
							l->onChannelUpdated(conversation);
					}

					FreeChannelObject(conversation);
				} else if (strcmp(eventname, "ChannelDeleted") == 0) {
					char* id = cJSON_GetStringValue(
						cJSON_GetObjectItem(eventdata, "channel"));
					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onChannelDeleted)
							l->onChannelDeleted(id);
					}
				} else if (strcmp(eventname, "TypingStarted") == 0) {
					YampUser* user =
						ParseUserJSON(cJSON_GetObjectItem(eventdata, "user"));

					char* channel = JsonStrOrNull(eventdata, "channel_id");

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onTyping)
							l->onTyping(user, channel);
					}

					FreeUserObject(user);

				} else if (strcmp(eventname, "MessageDeleted") == 0) {
					char* message_id = JsonStrOrNull(eventdata, "message_id");

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onMessageDeleted)
							l->onMessageDeleted(message_id);
					}

				} else if (strcmp(eventname, "ChannelJoined") == 0) {
					char* channel_id = JsonStrOrNull(eventdata, "channel_id");

					YampUser* user =
						ParseUserJSON(cJSON_GetObjectItem(eventdata, "user"));

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onChannelJoined)
							l->onChannelJoined(user, channel_id);
					}

					FreeUserObject(user);

				} else if (strcmp(eventname, "ChannelLeft") == 0) {
					char* channel_id = JsonStrOrNull(eventdata, "channel_id");

					YampUser* user =
						ParseUserJSON(cJSON_GetObjectItem(eventdata, "user"));

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onChannelLeave)
							l->onChannelLeave(user, channel_id);
					}

					FreeUserObject(user);
				} else if (strcmp(eventname, "ProfileUpdated") == 0) {
					YampUser* user = ParseUserJSON(eventdata);

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onProfileUpdated)
							l->onProfileUpdated(user);
					}

					FreeUserObject(user);
				} else if (strcmp(eventname, "SpaceUpdated") == 0) {
					YampSpace* space = ParseSpaceObject(eventdata);

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onSpaceUpdated)
							l->onSpaceUpdated(space);
					}

					FreeSpaceObject(space);
				} else if (strcmp(eventname, "MemberJoined") == 0) {
					char* channel = cJSON_GetObjectItem(eventdata, "channel_id")
										->valuestring;
					printf("%s\n", channel);
					YampUser* user =
						ParseUserJSON(cJSON_GetObjectItem(eventdata, "member"));

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onMemberJoined)
							l->onMemberJoined(user, channel);
					}

					FreeUserObject(user);
				} else if (strcmp(eventname, "MemberLeft") == 0) {
					char* channel = cJSON_GetObjectItem(eventdata, "channel_id")
										->valuestring;
					YampUser* user =
						ParseUserJSON(cJSON_GetObjectItem(eventdata, "member"));

					for (YampEventListener* l = EventListeners; l;
						 l = l->next) {
						if (l->onMemberLeft)
							l->onMemberLeft(user, channel);
					}

					FreeUserObject(user);
				}

			event_done:;
			}
		cleanup:
			cJSON_Delete(srvr);
			free(payload);
		} else {
			for (YampEventListener* l = EventListeners; l; l = l->next) {
				if (l->onDisconnected)
					l->onDisconnected();
			}
			return 0;
		}
	}
	return 0;
}
int YAMPConnect(const char* server, int* fd_out, SSL** socket_out) {
	struct addrinfo hints = {0}, *res = NULL;
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_protocol = IPPROTO_TCP;

	char port_str[8];
	snprintf(port_str, sizeof(port_str), "%d", YAMP_PORT);

	int err = getaddrinfo(server, port_str, &hints, &res);
	if (err != 0) {
		return -1;
	}

	int sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
	if (sock < 0) {
		freeaddrinfo(res);
		return -1;
	}

	if (connect(sock, res->ai_addr, res->ai_addrlen) < 0) {
		freeaddrinfo(res);
#ifdef _WIN32
		closesocket(sock);
#else
		close(sock);
#endif
		return -1;
	}

	freeaddrinfo(res);

	*fd_out = sock;
	SSL_CTX* ctx = SSL_CTX_new(TLS_client_method());
	SSL* sslsock = SSL_new(ctx);
	SSL_set_fd(sslsock, sock);
	int ret = SSL_connect(sslsock);
	if (ret != 1) {
		int sslerr = SSL_get_error(sslsock, ret);
		fprintf(stderr, "SSL_connect failed, SSL_get_error=%d\n", sslerr);
		SSL_free(sslsock);
		SSL_CTX_free(ctx);
#ifdef _WIN32
		closesocket(sock);
#else
		close(sock);
#endif
		return -1;
	}
	*socket_out = sslsock;
	pthread_t* recvthread = malloc(sizeof(pthread_t));
	pthread_create(recvthread, NULL, YAMPRecvLoop, sslsock);

	return 0;
}

int SplitAddress(char* address, char** username, char** server) {
	char* newAddr = strdup(address);
	char* at = strchr(newAddr, '@');
	if (!at) {
		free(newAddr);
		return 0; // get gud get @
	}
	*at = '\0';
	*username = newAddr;
	*server = at + 1;
	return 1;
}

static void* SendWorker(void* arg) {
	(void)arg;
	for (;;) {
		pthread_mutex_lock(&SendLock);
		while (!SendHead)
			pthread_cond_wait(&SendCond, &SendLock);
		SendItem* it = SendHead;
		SendHead = it->next;
		if (!SendHead)
			SendTail = NULL;
		pthread_mutex_unlock(&SendLock);

		uint32_t off = 0;
		int ok = 1;
		while (off < it->total) {
			int w = SSL_write(it->fd, it->buf + off, (int)(it->total - off));
			if (w <= 0) {
				ok = 0;
				break;
			}
			off += w;
		}
		if (!ok)
			FailRequest(it->reqid);
		free(it->buf);
		free(it);
	}
	return NULL;
}

static void StartSendWorker(void) {
	pthread_t t;
	if (pthread_create(&t, NULL, SendWorker, NULL) == 0)
		pthread_detach(t);
}

static int TLS_YAMPSend_Async(SSL* fd, int reqid, const char* payload,
							  uint32_t size) {
	pthread_once(&SendOnce, StartSendWorker);

	SendItem* it = malloc(sizeof(*it));
	if (!it)
		return 0;
	it->buf = malloc(4 + (size_t)size);
	if (!it->buf) {
		free(it);
		return 0;
	}
	uint32_t nl = htonl(size);
	memcpy(it->buf, &nl, 4);
	memcpy(it->buf + 4, payload, size);
	it->total = size + 4;
	it->fd = fd;
	it->reqid = reqid;
	it->next = NULL;

	pthread_mutex_lock(&SendLock);
	if (SendTail)
		SendTail->next = it;
	else
		SendHead = it;
	SendTail = it;
	pthread_cond_signal(&SendCond);
	pthread_mutex_unlock(&SendLock);
	return 1;
}
void YAMPPushCallback(int reqid, char* endpoint, void* callback, void* data) {
	CallbackStackEntry* entry = malloc(sizeof(*entry));
	if (!entry)
		return;
	entry->callback = callback;
	entry->reqid = reqid;
	entry->endpoint = endpoint;
	entry->data = data;
	entry->after = NULL;

	pthread_mutex_lock(&CallbackLock);
	CallbackStackEntry* last = CallbackStack;
	while (last && last->after)
		last = last->after;
	entry->before = last;
	if (last)
		last->after = entry;
	else
		CallbackStack = entry;
	pthread_mutex_unlock(&CallbackLock);
}

int YAMPSendRequest(SSL* fd, const char* endpoint, cJSON* data, void* callback,
					void* userdata) {
	pthread_mutex_lock(&CallbackLock);
	int reqid = last_reqid++;
	pthread_mutex_unlock(&CallbackLock);

	YAMPPushCallback(reqid, (char*)endpoint, callback, userdata);

	cJSON* root = cJSON_CreateObject();
	cJSON_AddNumberToObject(root, "request_id", reqid);
	cJSON_AddStringToObject(root, "type", "request");
	cJSON_AddStringToObject(root, "endpoint", endpoint);
	cJSON_AddItemToObject(root, "payload", data);
	char* finalPayload = cJSON_PrintUnformatted(root);
	cJSON_Delete(root);

	int ok = finalPayload && TLS_YAMPSend_Async(fd, reqid, finalPayload,
												(uint32_t)strlen(finalPayload));
	cJSON_free(finalPayload);
	if (!ok)
		FailRequest(reqid);
	return 1;
}

int YAMPAuth(SSL* fd, char* token, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "token", token);
	YAMPSendRequest(fd, "auth", data, callback, NULL);
	return 0;
}
int YAMPLogin(SSL* fd, char* email, char* password, char* device,
			  int devicetype, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "email", email);
	cJSON_AddStringToObject(data, "password", password);
	cJSON_AddStringToObject(data, "device", device);
	cJSON_AddNumberToObject(data, "device_type", devicetype);
	YAMPSendRequest(fd, "login", data, callback, NULL);
	return 0;
}
int YAMPRegister(SSL* fd, char* email, char* username, char* password,
				 char* device, int devicetype, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "username", username);
	cJSON_AddStringToObject(data, "email", email);
	cJSON_AddStringToObject(data, "password", password);
	cJSON_AddStringToObject(data, "device", device);
	cJSON_AddNumberToObject(data, "device_type", devicetype);
	YAMPSendRequest(fd, "register", data, callback, NULL);
	return 0;
}

int YAMPListBuddies(SSL* fd, void* callback) {
	YAMPSendRequest(fd, "ListFriends", cJSON_CreateObject(), callback, NULL);
	return 0;
}

int YAMPListConversations(SSL* fd, void* callback) {
	YAMPSendRequest(fd, "ListConversations", cJSON_CreateObject(), callback,
					NULL);
	return 0;
}
// the message type here is slimmed, only relevant fields are used, you dont
// have to fill most of the fields
int YAMPSendMessage(SSL* fd, char* where, YampMessage* msg, int MentionReply,
					int nonce, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "channel", where);
	cJSON_AddStringToObject(data, "content", msg->content);
	if (msg->reply)
		cJSON_AddStringToObject(data, "reply_id", msg->reply->id);
	cJSON* attachments = msg->nAttachments ? cJSON_CreateArray() : NULL;
	for (int i = 0; i < msg->nAttachments; i++) {
		cJSON* attachment = CreateAttachmentJSON(msg->attachments[i]);
		cJSON_AddItemToArray(attachments, attachment);
	}
	if (msg->attachments && msg->nAttachments)
		cJSON_AddItemToObject(data, "attachments", attachments);

	if (msg->mentions && msg->nMentions) {
		cJSON* mentions = cJSON_CreateArray();
		for (int i = 0; i < msg->nMentions; i++)
			cJSON_AddItemToArray(mentions, CreateMentionJSON(msg->mentions[i]));
		cJSON_AddItemToObject(data, "mentions", mentions);
	}
	if (MentionReply) {
		cJSON_AddBoolToObject(data, "mention_reply", MentionReply);
	}
	cJSON_AddNumberToObject(data, "nonce", nonce);
	YAMPSendRequest(fd, "SendMessage", data, callback, NULL);
	return 0;
}

int YAMPListSpaceChannels(SSL* fd, char* space, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "space", space);
	YAMPSendRequest(fd, "GetChannels", data, callback, NULL);
	return 1;
}
int YAMPListSpaceMembers(SSL* fd, char* space, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "space", space);
	YAMPSendRequest(fd, "ListSpaceMembers", data, callback, NULL);
	return 1;
}

int YAMPGetMessageHistory(SSL* fd, char* channel, int limit, char* before,
						  void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "channel", channel);
	cJSON_AddNumberToObject(data, "limit", limit);
	if (before) {
		cJSON_AddStringToObject(data, "before", before);
	}
	YAMPSendRequest(fd, "GetMessageHistory", data, callback, NULL);
	return 1;
}

int YAMPInsertSpace(SSL* fd, char* name, char* display_name, int type,
					char* description, char* banner, char* pfp,
					void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "name", name);
	cJSON_AddStringToObject(data, "display_name", display_name);
	if (description) {
		cJSON_AddStringToObject(data, "description", description);
	}
	if (banner) {
		cJSON_AddStringToObject(data, "banner", banner);
	}
	if (pfp) {
		cJSON_AddStringToObject(data, "icon", pfp);
	}
	cJSON_AddNumberToObject(data, "space_type", type);
	YAMPSendRequest(fd, "CreateSpace", data, callback, NULL);
	return 1;
}

int YAMPSendFriendReq(SSL* fd, char* to, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "to", to);
	YAMPSendRequest(fd, "SendFriendReq", data, callback, NULL);
	return 1;
}

int YAMPAcceptFriendReq(SSL* fd, char* userid, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "user", userid);
	YAMPSendRequest(fd, "AcceptFriendReq", data, callback, strdup(userid));
	return 1;
}

int YAMPDenyFriendReq(SSL* fd, char* user, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "user", user);
	YAMPSendRequest(fd, "DenyFriendReq", data, callback, strdup(user));
	return 1;
}

int YAMPCreateChannel(SSL* fd, char* space, char* name, int pos, int type,
					  char* parent, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "space", space);
	cJSON_AddStringToObject(data, "name", name);
	if (pos >= 0) {
		cJSON_AddNumberToObject(data, "position", pos);
	}
	cJSON_AddNumberToObject(data, "type", type);
	if (parent) {
		cJSON_AddStringToObject(data, "parent", parent);
	} else {
		cJSON_AddNullToObject(data, "parent");
	}
	YAMPSendRequest(fd, "CreateChannel", data, callback, NULL);
	return 1;
}
int YAMPDeleteChannel(SSL* fd, char* channel, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "channel", channel);
	YAMPSendRequest(fd, "DeleteChannel", data, callback, NULL);
	return 1;
}


int YAMPSetStatus(SSL* fd, YampStatus* status, void* callback) {
	cJSON* body = cJSON_CreateObject();
	cJSON_AddItemToObject(body, "status", CreateStatusJSON(status));
	YAMPSendRequest(fd, "SetStatus", body, callback, NULL);
	return 0;
}
int YAMPUpdateUserProfile(SSL* fd, YampUser* usr, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddItemToObject(data, "profile", CreateUserJSON(usr));
	YAMPSendRequest(fd, "UpdateUserProfile", data, callback, NULL);
	return 1;
}
int YAMPUpdateSpace(SSL* fd, YampSpace* space, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddItemToObject(data, "space", CreateSpaceJSON(space));
	YAMPSendRequest(fd, "UpdateSpace", data, callback, NULL);
	return 1;
}
int YAMPStartDM(SSL* fd, char* targetusr, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "recipient", targetusr);
	YAMPSendRequest(fd, "StartDM", data, callback, NULL);
	return 1;
}
int YAMPCreateGC(SSL* fd, char** init_members, int ninitmem, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON* memarr = cJSON_CreateArray();
	for (int i = 0; i < ninitmem; i++) {
		cJSON_AddItemToArray(memarr, cJSON_CreateString(init_members[i]));
	}
	cJSON_AddItemToObject(data, "members", memarr);
	YAMPSendRequest(fd, "CreateGC", data, callback, NULL);
	return 1;
}
int YAMPJoinChannel(SSL* fd, char* channel, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "channel", channel);
	YAMPSendRequest(fd, "JoinChannel", data, callback, NULL);
	return 1;
}
int YAMPLeaveChannel(SSL* fd, char* channel, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "channel", channel);
	YAMPSendRequest(fd, "LeaveChannel", data, callback, NULL);
	return 1;
}
int YAMPTyping(SSL* fd, char* channel, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "channel", channel);
	YAMPSendRequest(fd, "Typing", data, callback, NULL);
	return 1;
}
int YAMPDeleteMessage(SSL* fd, char* msg_id, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "message_id", msg_id);
	YAMPSendRequest(fd, "DeleteMessage", data, callback, NULL);
	return 1;
}
int YAMPJoinSpace(SSL* fd, char* code, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "code", code);
	YAMPSendRequest(fd, "JoinSpace", data, callback, NULL);
	return 1;
}
int YAMPCreateSpaceInvite(SSL* fd, char* space, int uses, void* callback,
						  void* userdata) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "space", space);
	cJSON_AddNumberToObject(data, "uses", uses);
	YAMPSendRequest(fd, "CreateSpaceInvite", data, callback, userdata);
	return 1;
}
int YAMPLeaveGC(SSL* fd, char* gc_id, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "gc", gc_id);
	YAMPSendRequest(fd, "LeaveGC", data, callback, NULL);
	return 1;
}
int YAMPAddMemberToGC(SSL* fd, char* user_id, char* gc_id, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "gc", gc_id);
	cJSON_AddStringToObject(data, "user", user_id);
	YAMPSendRequest(fd, "GC_AddMember", data, callback, NULL);
	return 1;
}
int YAMPGCKick(SSL* fd, char* user_id, char* gc_id, void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "user", user_id);
	cJSON_AddStringToObject(data, "gc", gc_id);
	YAMPSendRequest(fd, "GC_KickMember", data, callback, NULL);
	return 1;
}
int YAMPGCTransferOwnership(SSL* fd, char* user_id, char* gc_id,
							void* callback) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "user", user_id);
	cJSON_AddStringToObject(data, "gc", gc_id);
	YAMPSendRequest(fd, "GC_TransferOwnership", data, callback, NULL);
	return 1;
}
int YAMPGCEdit(SSL* fd, char* gc_id, char* name, char* icon, void* callback,
			   void* userdata) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "gc", gc_id);
	AddOptionalString(data, "name", name);
	AddOptionalString(data, "icon", icon);
	YAMPSendRequest(fd, "GC_Edit", data, callback, userdata);
	return 1;
}
int YAMPCreateRole(SSL* fd, char* space, char* name, int idx, YampPerms perms, void* callback,
			   void* userdata) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "name", name);
	cJSON_AddStringToObject(data, "space", space);
	char permstr[80];
	sprintf(permstr,"%llu",perms);
	cJSON_AddStringToObject(data, "perms", permstr);
	if(idx != -1)
		cJSON_AddNumberToObject(data, "index", idx);
	YAMPSendRequest(fd, "CreateRole", data, callback, userdata);
	return 1;
}
int YAMPDeleteRole(SSL* fd, char* space, char* role, void* callback,
			   void* userdata) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "space", space);
	cJSON_AddStringToObject(data, "role", role);
	YAMPSendRequest(fd, "DeleteRole", data, callback, userdata);
	return 1;
}
int YAMPUpdateRole(SSL* fd, char* space, char* role, char* name, int idx,
				   const YampPerms* perms, void* callback, void* userdata) {
	cJSON* data = cJSON_CreateObject();
	cJSON_AddStringToObject(data, "space", space);
	cJSON_AddStringToObject(data, "role", role);
	if (name && name != YAMP_UNCHANGED) // role names can't be cleared
		cJSON_AddStringToObject(data, "name", name);
	if (idx >= 0)
		cJSON_AddNumberToObject(data, "index", idx);
	if (perms) {
		char permstr[24];
		snprintf(permstr, sizeof permstr, "%" PRIu64, (uint64_t)*perms);
		cJSON_AddStringToObject(data, "perms", permstr);
	}
	YAMPSendRequest(fd, "UpdateRole", data, callback, userdata);
	return 1;
}

char* YAMPGetHTTPBaseURI() { return YampHTTPAddress; }
int YAMPGetMaxGCMembers() { return MaxGCMembers; }
int YAMPQueryYAMPHTTP() { return YampHTTPAddress ? 1 : 0; }
int YAMPUploadFile(SSL* fd, char* MIME, unsigned char* file, int len,
				   void* callback, void* userdata) {
	UploadFilePayload* payload = malloc(sizeof(*payload));
	payload->mime = strdup(MIME);
	payload->file = malloc(len);
	memcpy(payload->file, file, len);
	payload->len = len;
	payload->userdata = userdata;

	cJSON* data = cJSON_CreateObject();
	YAMPSendRequest(fd, "UploadFile", data, callback, payload);
	return 1;
}