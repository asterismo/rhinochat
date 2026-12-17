/*
 * RhinoChat - core_api.c: la API pública del núcleo (core.h) con varias
 * cuentas. Cada función elige la cuenta (la de la dirección que recibe o
 * la elegida en la UI), la activa, llama a la implementación ci_* (que
 * trabaja sobre una sola cuenta) y vuelve a la que estaba activa. Así se
 * puede llamar sin peligro también desde un callback de otra cuenta.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include "core_priv.h"

/* id del último mensaje enviado (copia: el original es de la cuenta) */
static char sent_id[sizeof(((CoreCtx *)0)->last_id)];

gboolean core_connect(const CoreAccount *acc, PresenceShow show, const char *status)
{
    int a = core_account_selected(), prev = core_account_enter(a);
    gboolean r = ci_connect(acc, show, status);
    core_account_leave(prev);
    return r;
}

gboolean core_auth_failed(void)
{
    int a = core_account_selected(), prev = core_account_enter(a);
    gboolean r = ci_auth_failed();
    core_account_leave(prev);
    return r;
}

const char *core_own_bare(void)
{
    int a = core_account_selected(), prev = core_account_enter(a);
    const char *r = ci_own_bare();
    core_account_leave(prev);
    return r;
}

gboolean core_send_retract(const char *to_bare, gboolean groupchat, const char *target_id)
{
    int a = core_account_for(to_bare), prev = core_account_enter(a);
    core_account_bind(to_bare, a);
    gboolean r = ci_send_retract(to_bare, groupchat, target_id);
    core_account_leave(prev);
    return r;
}

gboolean core_send_reactions(const char *to_bare, gboolean groupchat,
                             const char *target_id, const char *emojis)
{
    int a = core_account_for(to_bare), prev = core_account_enter(a);
    gboolean r;
    core_account_bind(to_bare, a);
    r = ci_send_reactions(to_bare, groupchat, target_id, emojis);
    core_account_leave(prev);
    return r;
}

gboolean core_block(const char *jid)
{
    int a = core_account_for(jid), prev = core_account_enter(a);
    gboolean r = ci_block(jid);
    core_account_leave(prev);
    return r;
}

gboolean core_unblock(const char *jid)
{
    int a = core_account_for(jid), prev = core_account_enter(a);
    gboolean r = ci_unblock(jid);
    core_account_leave(prev);
    return r;
}

gboolean core_is_blocked(const char *jid)
{
    int a = core_account_for(jid), prev = core_account_enter(a);
    gboolean r = ci_is_blocked(jid);
    core_account_leave(prev);
    return r;
}

const char *core_send_message(const char *to_bare, const char *body, const char *replace_id)
{
    int a = core_account_for(to_bare), prev = core_account_enter(a);
    core_account_bind(to_bare, a);
    const char *r = ci_send_message(to_bare, body, replace_id);
    /* r apunta a C.last_id, que cambia al volver a la otra cuenta */
    if (r)
        g_strlcpy(sent_id, r, sizeof sent_id);
    core_account_leave(prev);
    return r ? sent_id : NULL;
}

void core_omemo_send(const char *to, const char **jids, const char *body, gboolean groupchat, const char *replace_id, OmemoSentFn fn, gpointer ud)
{
    int a = core_account_for(to), prev = core_account_enter(a);
    core_account_bind(to, a);
    ci_omemo_send(to, jids, body, groupchat, replace_id, fn, ud);
    core_account_leave(prev);
}

gboolean core_omemo_ready(void)
{
    int a = core_account_selected(), prev = core_account_enter(a);
    gboolean r = ci_omemo_ready();
    core_account_leave(prev);
    return r;
}

gboolean core_omemo_supported(const char *jid)
{
    int a = core_account_for(jid), prev = core_account_enter(a);
    gboolean r = ci_omemo_supported(jid);
    core_account_leave(prev);
    return r;
}

void core_omemo_refresh(const char *jid)
{
    int a = core_account_for(jid), prev = core_account_enter(a);
    ci_omemo_refresh(jid);
    core_account_leave(prev);
}

gboolean core_mam_older(const char *peer, gboolean room, gint64 before)
{
    int a = core_account_for(peer), prev = core_account_enter(a);
    gboolean r = ci_mam_older(peer, room, before);
    core_account_leave(prev);
    return r;
}

void core_omemo_flush(const char *jid)
{
    int a = core_account_for(jid), prev = core_account_enter(a);
    ci_omemo_flush(jid);
    core_account_leave(prev);
}

void core_omemo_build_sessions(const char *jid)
{
    int a = core_account_for(jid), prev = core_account_enter(a);
    ci_omemo_build_sessions(jid);
    core_account_leave(prev);
}

char **core_muc_real_jids(const char *room)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    char **r = ci_muc_real_jids(room);
    core_account_leave(prev);
    return r;
}

gint64 core_upload_max(void)
{
    int a = core_account_selected(), prev = core_account_enter(a);
    gint64 r = ci_upload_max();
    core_account_leave(prev);
    return r;
}

void core_upload_slot(const char *filename, gint64 size, const char *ctype, UploadSlotFn fn, gpointer ud)
{
    int a = core_account_selected(), prev = core_account_enter(a);
    ci_upload_slot(filename, size, ctype, fn, ud);
    core_account_leave(prev);
}

const char *core_send_file(const char *to, const char *url, gboolean groupchat)
{
    int a = core_account_for(to), prev = core_account_enter(a);
    core_account_bind(to, a);
    const char *r = ci_send_file(to, url, groupchat);
    /* r apunta a C.last_id, que cambia al volver a la otra cuenta */
    if (r)
        g_strlcpy(sent_id, r, sizeof sent_id);
    core_account_leave(prev);
    return r ? sent_id : NULL;
}

void core_send_displayed(const char *to_bare, const char *id)
{
    int a = core_account_for(to_bare), prev = core_account_enter(a);
    ci_send_displayed(to_bare, id);
    core_account_leave(prev);
}

void core_roster_add(const char *bare, const char *name, const char *group)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    core_account_bind(bare, a);
    ci_roster_add(bare, name, group);
    core_account_leave(prev);
}

void core_roster_remove(const char *bare)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    ci_roster_remove(bare);
    core_account_leave(prev);
}

void core_subscription_answer(const char *bare, gboolean accept)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    ci_subscription_answer(bare, accept);
    core_account_leave(prev);
}

PresenceShow core_best_presence(const char *bare, const char **status)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    PresenceShow r = ci_best_presence(bare, status);
    core_account_leave(prev);
    return r;
}

const char *core_show_label(PresenceShow s)
{
    return ci_show_label(s);
}

const char *core_subscription(const char *bare)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    const char *r = ci_subscription(bare);
    core_account_leave(prev);
    return r;
}

GList *core_resources(const char *bare)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    GList *r = ci_resources(bare);
    core_account_leave(prev);
    return r;
}

PresenceShow core_resource_presence(const char *bare, const char *resource, const char **status)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    PresenceShow r = ci_resource_presence(bare, resource, status);
    core_account_leave(prev);
    return r;
}

void core_fetch_vcard(const char *bare)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    ci_fetch_vcard(bare);
    core_account_leave(prev);
}

void core_fetch_avatar_meta(const char *bare)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    ci_fetch_avatar_meta(bare);
    core_account_leave(prev);
}

void core_fetch_avatar_pep(const char *bare, const char *hash)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    ci_fetch_avatar_pep(bare, hash);
    core_account_leave(prev);
}

void core_fetch_version(const char *full_jid)
{
    int a = core_account_for(full_jid), prev = core_account_enter(a);
    ci_fetch_version(full_jid);
    core_account_leave(prev);
}

void core_vcard_free(CoreVCard *v)
{
    ci_vcard_free(v);
}

void core_muc_join(const char *room, const char *nick, const char *password)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    core_account_bind(room, a);
    ci_muc_join(room, nick, password);
    core_account_leave(prev);
}

void core_muc_leave(const char *room)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    ci_muc_leave(room);
    core_account_leave(prev);
}

void core_muc_forget(const char *room)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    ci_muc_forget(room);
    core_account_leave(prev);
}

const char *core_muc_send(const char *room, const char *body, const char *replace_id)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    const char *r = ci_muc_send(room, body, replace_id);
    /* r apunta a C.last_id, que cambia al volver a la otra cuenta */
    if (r)
        g_strlcpy(sent_id, r, sizeof sent_id);
    core_account_leave(prev);
    return r ? sent_id : NULL;
}

gboolean core_muc_joined(const char *room)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    gboolean r = ci_muc_joined(room);
    core_account_leave(prev);
    return r;
}

gboolean core_is_room(const char *bare)
{
    int a = core_account_for(bare), prev = core_account_enter(a);
    gboolean r = ci_is_room(bare);
    core_account_leave(prev);
    return r;
}

const char *core_muc_nick(const char *room)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    const char *r = ci_muc_nick(room);
    core_account_leave(prev);
    return r;
}

const char *core_muc_subject(const char *room)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    const char *r = ci_muc_subject(room);
    core_account_leave(prev);
    return r;
}

int core_muc_count(const char *room)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    int r = ci_muc_count(room);
    core_account_leave(prev);
    return r;
}

const char *core_muc_real_jid(const char *room, const char *nick)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    const char *r = ci_muc_real_jid(room, nick);
    core_account_leave(prev);
    return r;
}

void core_muc_foreach(const char *room, MucOccFn fn, gpointer ud)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    ci_muc_foreach(room, fn, ud);
    core_account_leave(prev);
}

const char *core_muc_own_role(const char *room)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    const char *r = ci_muc_own_role(room);
    core_account_leave(prev);
    return r;
}

const char *core_muc_own_affil(const char *room)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    const char *r = ci_muc_own_affil(room);
    core_account_leave(prev);
    return r;
}

const char *core_muc_role(const char *room, const char *nick)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    const char *r = ci_muc_role(room, nick);
    core_account_leave(prev);
    return r;
}

const char *core_muc_affil(const char *room, const char *nick)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    const char *r = ci_muc_affil(room, nick);
    core_account_leave(prev);
    return r;
}

void core_muc_set_role(const char *room, const char *nick, const char *role, const char *reason, MucAdminFn fn, gpointer ud)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    ci_muc_set_role(room, nick, role, reason, fn, ud);
    core_account_leave(prev);
}

void core_muc_set_affil(const char *room, const char *jid, const char *affil, const char *reason, MucAdminFn fn, gpointer ud)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    ci_muc_set_affil(room, jid, affil, reason, fn, ud);
    core_account_leave(prev);
}

void core_muc_get_list(const char *room, const char *affil, MucListFn fn, gpointer ud)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    ci_muc_get_list(room, affil, fn, ud);
    core_account_leave(prev);
}

void core_muc_set_subject(const char *room, const char *subject)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    ci_muc_set_subject(room, subject);
    core_account_leave(prev);
}

void core_muc_destroy(const char *room, const char *reason, MucAdminFn fn, gpointer ud)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    ci_muc_destroy(room, reason, fn, ud);
    core_account_leave(prev);
}

void core_bookmark_set(const char *room, const char *name, const char *nick, gboolean autojoin)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    ci_bookmark_set(room, name, nick, autojoin);
    core_account_leave(prev);
}

void core_bookmark_remove(const char *room)
{
    int a = core_account_for(room), prev = core_account_enter(a);
    ci_bookmark_remove(room);
    core_account_leave(prev);
}
