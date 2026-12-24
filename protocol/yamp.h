#pragma once
#include <glib.h>
#define YAMP_DM 0
#define YAMP_GC 1

#define YAMP_FAMILY_SPACE (1 << 8)
#define YAMP_FAMILY_MASK 0xFF00
#define YAMP_SUBTYPE_MASK 0x00FF

#define YAMP_SPACE_TEXT (YAMP_FAMILY_SPACE | 0)
#define YAMP_SPACE_CATEGORY (YAMP_FAMILY_SPACE | 1)
#define YAMP_SPACE_ANNOUNCEMENT (YAMP_FAMILY_SPACE | 2)
#define YAMP_SPACE_INDEX (YAMP_FAMILY_SPACE | 3)

#define YAMP_IS_SPACE_TYPE(t) (((t) & YAMP_FAMILY_MASK) == YAMP_FAMILY_SPACE)



typedef uint64_t YampPerms;

#define YAMP_PERM_NONE 0ULL
/* General */
// owner should use administrator no matter what btw
#define YAMP_PERM_VIEW_CHANNEL (1ULL << 0)
#define YAMP_PERM_MANAGE_SPACE (1ULL << 1)
#define YAMP_PERM_MANAGE_CHANNELS (1ULL << 2)
#define YAMP_PERM_MANAGE_ROLES (1ULL << 3)
#define YAMP_PERM_CREATE_INVITE (1ULL << 4)
#define YAMP_PERM_MANAGE_INVITES (1ULL << 5)
#define YAMP_PERM_INVITE_BOTS (1ULL << 6)

/* Members */
#define YAMP_PERM_KICK_MEMBERS (1ULL << 7)
#define YAMP_PERM_BAN_MEMBERS (1ULL << 8)
#define YAMP_PERM_TIMEOUT_MEMBERS (1ULL << 9)
#define YAMP_PERM_CHANGE_NICKNAME (1ULL << 10)
#define YAMP_PERM_MANAGE_NICKNAMES (1ULL << 11)

/* Text */
#define YAMP_PERM_SEND_MESSAGES (1ULL << 12)
#define YAMP_PERM_ATTACH_FILES (1ULL << 13)
#define YAMP_PERM_EMBED_LINKS (1ULL << 14)
#define YAMP_PERM_ADD_REACTIONS (1ULL << 15)
#define YAMP_PERM_READ_HISTORY (1ULL << 16)
#define YAMP_PERM_MENTION_EVERYONE (1ULL << 17)
#define YAMP_PERM_MANAGE_MESSAGES (1ULL << 18)
#define YAMP_PERM_PIN_MESSAGES (1ULL << 19)

/* Announcement channels */
#define YAMP_PERM_POST_ANNOUNCEMENTS (1ULL << 20)

#define YAMP_PERMS_MEMBER_DEFAULT                                              \
	(YAMP_PERM_VIEW_CHANNEL | YAMP_PERM_SEND_MESSAGES |                        \
	 YAMP_PERM_ATTACH_FILES | YAMP_PERM_EMBED_LINKS |                          \
	 YAMP_PERM_ADD_REACTIONS | YAMP_PERM_READ_HISTORY |                        \
	 YAMP_PERM_CREATE_INVITE | YAMP_PERM_CHANGE_NICKNAME)

#define YAMP_PERM_ADMINISTRATOR (1ULL << 63)
#define YAMP_PERM_ALL ((1ULL << 22) - 1)

// check helper
#define YAMP_HAS_PERM(mask, p)                                                 \
	((((mask) & YAMP_PERM_ADMINISTRATOR) != 0) || (((mask) & (p)) == (p)))

typedef struct {
	YampPerms flag;
	const char* name;
	const char* description;
	const char* category;
} YampPermInfo;

static const YampPermInfo YAMP_PermissionsInfo[] = {
	/* General */
	{YAMP_PERM_VIEW_CHANNEL, "View Channels", "View channels in this space",
	 "General"},
	{YAMP_PERM_MANAGE_SPACE, "Manage Space", "Manage space settings",
	 "General"},
	{YAMP_PERM_MANAGE_CHANNELS, "Manage Channels", "Create and manage channels",
	 "General"},
	{YAMP_PERM_MANAGE_ROLES, "Manage Roles", "Create and manage roles",
	 "General"},
	{YAMP_PERM_CREATE_INVITE, "Create Invite", "Create invites", "General"},
	{YAMP_PERM_MANAGE_INVITES, "Manage Invites", "Manage existing invites",
	 "General"},
	{YAMP_PERM_INVITE_BOTS, "Invite Bots", "Invite bots to the space",
	 "General"},

	/* Members */
	{YAMP_PERM_KICK_MEMBERS, "Kick Members", "Remove members from the space",
	 "Members"},
	{YAMP_PERM_BAN_MEMBERS, "Ban Members", "Banning members from the space",
	 "Members"},
	{YAMP_PERM_TIMEOUT_MEMBERS, "Timeout Members",
	 "Timing out members from the space", "Members"},
	{YAMP_PERM_CHANGE_NICKNAME, "Change Nickname",
	 "Lets an user change their own nickname", "Members"},
	{YAMP_PERM_MANAGE_NICKNAMES, "Manage Nicknames", "Manage member nicknames",
	 "Members"},

	/* Text */
	{YAMP_PERM_SEND_MESSAGES, "Send Messages", "Send messages in channels",
	 "Text"},
	{YAMP_PERM_ATTACH_FILES, "Attach Files", "Attach files to messages",
	 "Text"},
	{YAMP_PERM_EMBED_LINKS, "Embed Links", "Embed links in messages", "Text"},
	{YAMP_PERM_ADD_REACTIONS, "Add Reactions", "Add reactions to messages",
	 "Text"},
	{YAMP_PERM_READ_HISTORY, "Read History", "View previous messages", "Text"},
	{YAMP_PERM_MENTION_EVERYONE, "Mention Everyone",
	 "Mention everyone in a space", "Text"},
	{YAMP_PERM_MANAGE_MESSAGES, "Manage Messages", "Delete or manage messages",
	 "Text"},
	{YAMP_PERM_PIN_MESSAGES, "Pin Messages", "Pin messages in a channel",
	 "Text"},

	/* Announcement channels */
	{YAMP_PERM_POST_ANNOUNCEMENTS, "Post Announcements",
	 "Publish announcements.", "Announcement Channels"},

	/* Cautious */
	{YAMP_PERM_ADMINISTRATOR, "Administrator", "Grants every permission and bypasses all checks! Be careful A LOT!",
	 "Cautious"},
};

#define YAMP_PERMISSION_COUNT                                                  \
	(sizeof(YAMP_PermissionsInfo) / sizeof(YAMP_PermissionsInfo[0]))



#ifdef _WIN32
#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET socket_fd;
#else
typedef int socket_fd;
#endif

// Attempt to sync these with the server time as much as you can!
#define YAMP_UNCHANGED ((char*)-1)

typedef struct {
	char* status;
	char* RPCName;
	char* RPCDesc;
	char* RPCIcon;
} YampStatus;

typedef struct {
	char id[17];
	char* username;
	char* displayname;
	char* description;
	char* banner;
	char* pfp;
	YampStatus* status;
} YampUser;

typedef struct YampChannel {
	int type;
	char id[16 + 1 + 16 + 1];
	char* name;
	char* icon;	 // Only used for GCs
	char* owner; // Only used for GCs and threads
	char* space; // Only used for channels and threads
	struct YampChannel** children;
	int nchildren;
	int pos;
	char* parent;
	int npeople;
	YampUser** people;
} YampChannel;

typedef struct {
	char id[17];
	char* name;
	int idx;
	YampPerms perms;
} YampRole;

typedef struct {
	char id[17];
	char* owner;
	char* name;
	char* displayname;
	char* icon;
	char* banner;
	char* description;
	int type;
	YampChannel** channels; // optional
	int nChannels;			// optional
	YampRole** roles;		// optional
	YampRole** ownRoles;	// optional
	int nRoles;				// optional
	int nOwnRoles;			// optional
} YampSpace;

typedef struct YampMessage YampMessage;
typedef struct {
	char* url;
	char* mime;
	char* filename;
} YampAttachment;
typedef struct {
	char msg_id[17];
	YampUser* user;
	char* codepoint;
} YampReaction;
typedef struct {
	char uid[17];
	char mid[17];
} YampMention;
struct YampMessage {
	char id[16 + 1];
	YampUser* author;
	int type; // for later use
	uint64_t timestamp;
	char channel[16 + 1 + 16 + 1];
	char* content;
	struct YampMessage* reply;
	YampReaction** reactions;
	int nReactions;
	YampAttachment** attachments; // damn
	int nAttachments;
	YampMention** mentions;
	int nMentions;
};

typedef struct {
	YampUser* usr;
	YampChannel** conversations;
	int nconversations;
	YampUser** friends;
	int nfriends;
	YampSpace** spaces;
	int nspaces;
	YampUser** incfq;
	int fqcount;
	YampUser** outfq;
	int outfqcount;
} YampLoginData;




typedef void YAMPNewSpaceFn(YampSpace* spaces);
typedef void YAMPNewFriendFn(YampUser* friend);
typedef void YAMPNewChannelFn(YampChannel* channel);
typedef void YAMPChannelUpdatedFn(YampChannel* ch);
typedef void YAMPChannelDeletedFn(char* id);

typedef void YAMPDisconnectedFn(void);
typedef void YAMPStatusUpdateFn(char* name, YampStatus* stat);
typedef void YAMPFriendRequestReceivedFn(YampUser* user);
typedef void YAMPFriendReqSentFn(int success);
typedef void YAMPFriendReqResolvedFn(char* username, int success);
typedef void YAMPReceiveIMFn(YampMessage* msg, int nonce);
typedef void YAMPTypingFn(YampUser* user, char* channelid);
typedef void YAMPMessageDeletedFn(char* message_id);
typedef void YAMPChannelJoinedFn(YampUser* user, char* channel_id);
typedef void YAMPChannelLeaveFn(YampUser* user, char* channel_id);
typedef void YAMPProfileUpdatedFn(YampUser* new_profile);
typedef void YAMPSpaceUpdatedFn(YampSpace* new_space);
typedef void YAMPMemberJoinedFn(YampUser* member, char* gc);
typedef void YAMPMemberLeftFn(YampUser* member, char* gc);

typedef struct YampEventListener {
	YAMPNewSpaceFn* onNewSpace;
	YAMPNewFriendFn* onNewFriend;
	YAMPNewChannelFn* onNewChannel;
	YAMPChannelUpdatedFn* onChannelUpdated;
	YAMPChannelDeletedFn* onChannelDeleted;

	YAMPDisconnectedFn* onDisconnected;
	YAMPStatusUpdateFn* onStatusUpdate;
	YAMPFriendRequestReceivedFn* onFriendRequestReceived;
	YAMPFriendReqSentFn* onFriendReqSent;
	YAMPFriendReqResolvedFn* onFriendReqResolved;
	YAMPReceiveIMFn* onReceiveIM;
	YAMPTypingFn* onTyping;
	YAMPMessageDeletedFn* onMessageDeleted;
	YAMPChannelJoinedFn* onChannelJoined;
	YAMPChannelLeaveFn* onChannelLeave;

	YAMPProfileUpdatedFn* onProfileUpdated;
	YAMPSpaceUpdatedFn* onSpaceUpdated;

	YAMPMemberJoinedFn* onMemberJoined;
	YAMPMemberLeftFn* onMemberLeft;

	struct YampEventListener* next;
} YampEventListener;

#include <openssl/ssl.h>
// library stuff
void YAMPRegisterEventListener(YampEventListener* listener);

// connection / addressing
int YAMPConnect(const char* server, int* fd_out, SSL** socket_out);
int SplitAddress(char* address, char** username, char** server);

// auth
int YAMPAuth(SSL* fd, char* token, void* callback);
int YAMPLogin(SSL* fd, char* email, char* password, char* device,
			  int devicetype, void* callback);
int YAMPRegister(SSL* fd, char* email, char* username, char* password,
				 char* device, int devicetype, void* callback);

// friends / profile
int YAMPListBuddies(SSL* fd, void* callback);
int YAMPSendFriendReq(SSL* fd, char* to, void* callback);
int YAMPAcceptFriendReq(SSL* fd, char* user, void* callback);
int YAMPDenyFriendReq(SSL* fd, char* user, void* callback);
int YAMPSetStatus(SSL* fd, YampStatus* status, void* callback);
int YAMPUpdateUserProfile(SSL* fd, YampUser* usr, void* callback);

// conversations / DMs / group chats
int YAMPListConversations(SSL* fd, void* callback);
int YAMPStartDM(SSL* fd, char* targetusr, void* callback);
int YAMPCreateGC(SSL* fd, char** init_members, int ninitmem, void* callback);
int YAMPAddMemberToGC(SSL* fd, char* user_id, char* gc_id, void* callback);
char* MakeDMChannel(const char* a, const char* b);
int YAMPLeaveGC(SSL* fd, char* gc_id, void* callback);
int YAMPGCKick(SSL* fd, char* user_id, char* gc_id, void* callback);
int YAMPGCTransferOwnership(SSL* fd, char* user_id, char* gc_id,
							void* callback);
int YAMPGCEdit(SSL* fd, char* gc_id, char* name, char* icon, void* callback,
			   void* userdata);

// messages
int YAMPSendMessage(SSL* fd, char* where, YampMessage* msg, int MentionReply,
					int nonce, void* callback);
int YAMPGetMessageHistory(SSL* fd, char* channel, int limit, char* before,
						  void* callback);
int YAMPDeleteMessage(SSL* fd, char* msg_id, void* callback);
int YAMPTyping(SSL* fd, char* channel, void* callback);

// spaces / channels
int YAMPInsertSpace(SSL* fd, char* name, char* display_name, int type,
					char* description, char* banner, char* pfp, void* callback);
int YAMPListSpaceChannels(SSL* fd, char* space, void* callback);
int YAMPListSpaceMembers(SSL* fd, char* space, void* callback);
int YAMPCreateChannel(SSL* fd, char* space, char* name, int pos, int type,
					  char* parent, void* callback);
int YAMPDeleteChannel(SSL* fd, char* channel, void* callback);
int YAMPJoinChannel(SSL* fd, char* channel, void* callback);
int YAMPLeaveChannel(SSL* fd, char* channel, void* callback);
int YAMPJoinSpace(SSL* fd, char* code, void* callback);
int YAMPUpdateSpace(SSL* fd, YampSpace* space, void* callback);

// roles
int YAMPCreateRole(SSL* fd, char* space, char* name, int idx, YampPerms perms,
				   void* callback, void* userdata);
int YAMPDeleteRole(SSL* fd, char* space, char* role, void* callback,
				   void* userdata);
int YAMPUpdateRole(SSL* fd, char* space, char* role, char* name, int idx,
				   const YampPerms* perms, void* callback, void* userdata);

// yamp-http
extern char* YampHTTPAddress;
char* YAMPGetHTTPBaseURI();
int YAMPQueryYAMPHTTP();
int YAMPUploadFile(SSL* fd, char* MIME, unsigned char* file, int len,
				   void* callback, void* data);

// message object helpers
YampMessage* DupMessageObject(YampMessage* msg);
YampMessage** DupMessageArray(YampMessage** msg, int n);
void FreeMessageObject(YampMessage* msg);
void FreeMessageArray(YampMessage** msg, int n);

// attachment object helpers
YampAttachment* DupAttachmentObject(YampAttachment* attachment);
void FreeAttachmentTypeFields(YampAttachment* attach);
void FreeAttachmentObject(YampAttachment* attach);

// user object helpers
void FreeUserObject(YampUser* u);
YampUser* DupUserObject(YampUser* usr);

// space object helpers
YampSpace* DupSpaceObject(YampSpace* s);
YampSpace** DupSpaceArray(const YampSpace** a, int n);
void FreeSpaceObject(YampSpace* in);
void FreeSpaceArray(YampSpace** a, int n);

// channel object helpers
YampChannel* DupChannelObject(const YampChannel* s);
YampChannel** DupChannelArray(YampChannel** arr, int narr);
void FreeChannelObject(YampChannel* ch);
void FreeChannelArray(YampChannel** ch, int n);

// status object helpers
void FreeStatusObject(YampStatus* stat);
YampStatus* DupStatusObject(YampStatus* stat);



void YAMP_Init(); // SOLELY required due to curl

char* ProcessAttachmentURL(char* input);

int YAMPCreateSpaceInvite(SSL* fd, char* space, int uses, void* callback,
						  void* userdata);

int YAMPGetMaxGCMembers();