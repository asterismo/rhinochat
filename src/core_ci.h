/*
 * RhinoChat - core_ci.h: implementaciones internas del núcleo, que
 * trabajan sobre la cuenta activa. La UI usa las de core.h (core_api.c).
 */
#ifndef RHINO_CORE_CI_H
#define RHINO_CORE_CI_H

void ci_init(const CoreCallbacks *cb, gboolean debug);
void ci_shutdown(void);
gboolean ci_connect(const CoreAccount *acc, PresenceShow show, const char *status);
void ci_disconnect(void);
CoreState ci_get_state(void);
void ci_check_connection(void);
gboolean ci_auth_failed(void);
const char *ci_own_bare(void);
void ci_set_presence(PresenceShow show, const char *status);
gboolean ci_send_retract(const char *to_bare, gboolean groupchat, const char *target_id);
gboolean ci_send_reactions(const char *to_bare, gboolean groupchat,
                           const char *target_id, const char *emojis);
gboolean ci_block(const char *jid);
gboolean ci_unblock(const char *jid);
gboolean ci_is_blocked(const char *jid);
GList *ci_blocked_list(void);
const char *ci_send_message(const char *to_bare, const char *body, const char *replace_id);
void ci_omemo_send(const char *to, const char **jids, const char *body, gboolean groupchat, const char *replace_id, OmemoSentFn fn, gpointer ud);
gboolean ci_omemo_ready(void);
gboolean ci_omemo_supported(const char *jid);
void ci_omemo_refresh(const char *jid);
void ci_omemo_flush(const char *jid);
gboolean ci_mam_older(const char *peer, gboolean room, gint64 before);
void ci_omemo_build_sessions(const char *jid);
char **ci_muc_real_jids(const char *room);
gint64 ci_upload_max(void);
void ci_upload_slot(const char *filename, gint64 size, const char *ctype, UploadSlotFn fn, gpointer ud);
const char *ci_send_file(const char *to, const char *url, gboolean groupchat);
void ci_send_displayed(const char *to_bare, const char *id);
void ci_roster_add(const char *bare, const char *name, const char *group);
void ci_roster_remove(const char *bare);
void ci_subscription_answer(const char *bare, gboolean accept);
PresenceShow ci_best_presence(const char *bare, const char **status);
const char *ci_show_label(PresenceShow s);
const char *ci_subscription(const char *bare);
GList *ci_resources(const char *bare);
PresenceShow ci_resource_presence(const char *bare, const char *resource, const char **status);
void ci_fetch_vcard(const char *bare);
void ci_fetch_avatar_meta(const char *bare);
void ci_fetch_avatar_pep(const char *bare, const char *hash);
void ci_fetch_version(const char *full_jid);
void ci_vcard_free(CoreVCard *v);
void ci_muc_join(const char *room, const char *nick, const char *password);
void ci_muc_leave(const char *room);
void ci_muc_forget(const char *room);
const char *ci_muc_send(const char *room, const char *body, const char *replace_id);
gboolean ci_muc_joined(const char *room);
gboolean ci_is_room(const char *bare);
const char *ci_muc_nick(const char *room);
const char *ci_muc_subject(const char *room);
int ci_muc_count(const char *room);
const char *ci_muc_real_jid(const char *room, const char *nick);
void ci_muc_foreach(const char *room, MucOccFn fn, gpointer ud);
const char *ci_muc_own_role(const char *room);
const char *ci_muc_own_affil(const char *room);
const char *ci_muc_role(const char *room, const char *nick);
const char *ci_muc_affil(const char *room, const char *nick);
void ci_muc_set_role(const char *room, const char *nick, const char *role, const char *reason, MucAdminFn fn, gpointer ud);
void ci_muc_set_affil(const char *room, const char *jid, const char *affil, const char *reason, MucAdminFn fn, gpointer ud);
void ci_muc_get_list(const char *room, const char *affil, MucListFn fn, gpointer ud);
void ci_muc_set_subject(const char *room, const char *subject);
void ci_muc_destroy(const char *room, const char *reason, MucAdminFn fn, gpointer ud);
void ci_bookmark_set(const char *room, const char *name, const char *nick, gboolean autojoin);
void ci_bookmark_remove(const char *room);

#endif
