/*
 * RhinoChat - store.c: configuración (GKeyFile) e historial local (SQLite).
 *
 * Configuración: ~/.config/rhinochat/rhinochat.conf  (permisos 0600)
 * Historial:     ~/.local/share/rhinochat/history.db (permisos 0600)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <sys/stat.h>
#include <glib/gstdio.h>
#include <sqlite3.h>
#include "store.h"
#include "i18n.h"

static GKeyFile *kf;
static char *conf_path;
static sqlite3 *db;
static sqlite3_stmt *st_insert, *st_exists, *st_last;

#define GRP_ACC  "account"
#define GRP_PREF "prefs"

static void conf_save(void)
{
    gsize len;
    char *data = g_key_file_to_data(kf, &len, NULL);
    GError *err = NULL;
    if (!g_file_set_contents_full(conf_path, data, len,
                                  G_FILE_SET_CONTENTS_CONSISTENT, 0600, &err)) {
        g_warning("no se pudo guardar %s: %s", conf_path, err->message);
        g_error_free(err);
    }
    g_free(data);
}

/* RhinoChat se llamó Corvus en sus primeras versiones: si existen las
   carpetas viejas y todavía no las nuevas, se renombran (config, historial
   y avatares), así no se pierde nada al actualizar */
static void migrate_from_corvus(void)
{
    const char *bases[] = { g_get_user_config_dir(), g_get_user_data_dir(),
                            g_get_user_cache_dir(), NULL };
    int i;
    for (i = 0; bases[i]; i++) {
        char *old = g_build_filename(bases[i], "corvus", NULL);
        char *new = g_build_filename(bases[i], "rhinochat", NULL);
        if (g_file_test(old, G_FILE_TEST_IS_DIR) &&
            !g_file_test(new, G_FILE_TEST_EXISTS)) {
            if (g_rename(old, new) == 0)
                g_message("migrado %s -> %s", old, new);
        }
        g_free(old);
        g_free(new);
    }
    {
        char *oldc = g_build_filename(g_get_user_config_dir(), "rhinochat",
                                      "corvus.conf", NULL);
        char *newc = g_build_filename(g_get_user_config_dir(), "rhinochat",
                                      "rhinochat.conf", NULL);
        if (g_file_test(oldc, G_FILE_TEST_EXISTS) &&
            !g_file_test(newc, G_FILE_TEST_EXISTS))
            g_rename(oldc, newc);
        g_free(oldc);
        g_free(newc);
    }
}

/* ------------------------------------------------------------------ */
/* texto "plegado" para buscar: minúsculas y sin tildes                */

void text_fold_char(gunichar c, GString *out)
{
    char buf[8], *cf, *nfd;
    const char *p;
    int n = g_unichar_to_utf8(c, buf);
    cf = g_utf8_casefold(buf, n);
    nfd = g_utf8_normalize(cf, -1, G_NORMALIZE_NFD);
    for (p = nfd; p && *p; p = g_utf8_next_char(p)) {
        gunichar d = g_utf8_get_char(p);
        GUnicodeType t = g_unichar_type(d);
        if (t != G_UNICODE_NON_SPACING_MARK && t != G_UNICODE_ENCLOSING_MARK)
            g_string_append_unichar(out, d);
    }
    g_free(cf);
    g_free(nfd);
}

char *text_fold(const char *s)
{
    GString *o = g_string_new(NULL);
    const char *p;
    if (s && g_utf8_validate(s, -1, NULL))
        for (p = s; *p; p = g_utf8_next_char(p))
            text_fold_char(g_utf8_get_char(p), o);
    return g_string_free(o, FALSE);
}

static void sql_fold(sqlite3_context *ctx, int argc, sqlite3_value **argv)
{
    const char *t = (const char *)sqlite3_value_text(argv[0]);
    (void)argc;
    if (!t) {
        sqlite3_result_null(ctx);
        return;
    }
    sqlite3_result_text(ctx, text_fold(t), -1, g_free);
}

gboolean store_init(char **error)
{
    char *cdir = g_build_filename(g_get_user_config_dir(), "rhinochat", NULL);
    char *ddir = g_build_filename(g_get_user_data_dir(), "rhinochat", NULL);
    char *dbpath;
    const char *schema =
        "PRAGMA journal_mode=WAL;"
        "PRAGMA cache_size=-512;"   /* 512 KB de caché (por defecto 2 MB) */
        "CREATE TABLE IF NOT EXISTS messages ("
        "  id INTEGER PRIMARY KEY,"
        "  account TEXT NOT NULL,"
        "  peer TEXT NOT NULL,"
        "  outgoing INTEGER NOT NULL,"
        "  ts INTEGER NOT NULL,"
        "  body TEXT NOT NULL,"
        "  stanza_id TEXT,"
        "  encryption INTEGER NOT NULL DEFAULT 0,"
        "  sender TEXT,"
        "  msg_id TEXT,"
        "  status INTEGER NOT NULL DEFAULT 0,"
        "  edited INTEGER NOT NULL DEFAULT 0,"
        "  fold TEXT,"
        "  retracted INTEGER NOT NULL DEFAULT 0);"
        "CREATE INDEX IF NOT EXISTS idx_msg_peer ON messages(account, peer, ts);"
        "CREATE INDEX IF NOT EXISTS idx_msg_sid ON messages(account, peer, stanza_id);"
        /* adjuntos: dónde quedó cada uno (relativo a la carpeta de archivos) */
        "CREATE TABLE IF NOT EXISTS files ("
        "  url TEXT PRIMARY KEY,"
        "  peer TEXT NOT NULL,"
        "  ts INTEGER NOT NULL,"
        "  rel TEXT NOT NULL UNIQUE);"
        /* reacciones (XEP-0444): el último conjunto de cada remitente */
        "CREATE TABLE IF NOT EXISTS reactions ("
        "  account TEXT NOT NULL,"
        "  peer TEXT NOT NULL,"
        "  target TEXT NOT NULL,"
        "  sender TEXT NOT NULL,"
        "  emojis TEXT NOT NULL,"
        "  ts INTEGER NOT NULL,"
        "  PRIMARY KEY(account, peer, target, sender));";
    char *msg = NULL;

    migrate_from_corvus();
    g_mkdir_with_parents(cdir, 0700);
    g_mkdir_with_parents(ddir, 0700);
    conf_path = g_build_filename(cdir, "rhinochat.conf", NULL);
    kf = g_key_file_new();
    g_key_file_load_from_file(kf, conf_path, G_KEY_FILE_KEEP_COMMENTS, NULL);

    dbpath = g_build_filename(ddir, "history.db", NULL);
    if (sqlite3_open(dbpath, &db) != SQLITE_OK) {
        *error = g_strdup_printf(_("Could not open %s: %s"), dbpath,
                                 sqlite3_errmsg(db));
        goto fail;
    }
    g_chmod(dbpath, 0600);
    sqlite3_create_function(db, "rhino_fold", 1, SQLITE_UTF8 | SQLITE_DETERMINISTIC,
                            NULL, sql_fold, NULL, NULL);
    if (sqlite3_exec(db, schema, NULL, NULL, &msg) != SQLITE_OK) {
        *error = g_strdup_printf(_("Error in the history database: %s"), msg);
        sqlite3_free(msg);
        goto fail;
    }
    /* migración desde 0.1: columna "sender" para los grupos */
    {
        sqlite3_stmt *pv;
        int ver = 0;
        sqlite3_prepare_v2(db, "PRAGMA user_version", -1, &pv, NULL);
        if (sqlite3_step(pv) == SQLITE_ROW)
            ver = sqlite3_column_int(pv, 0);
        sqlite3_finalize(pv);
        if (ver < 1) {
            /* falla sin daño si la tabla ya es nueva */
            sqlite3_exec(db, "ALTER TABLE messages ADD COLUMN sender TEXT",
                         NULL, NULL, NULL);
            sqlite3_exec(db, "PRAGMA user_version=1", NULL, NULL, NULL);
        }
        if (ver < 2) {
            /* 0.3: correcciones, recibido y leído */
            sqlite3_exec(db, "ALTER TABLE messages ADD COLUMN msg_id TEXT",
                         NULL, NULL, NULL);
            sqlite3_exec(db, "ALTER TABLE messages ADD COLUMN status INTEGER"
                         " NOT NULL DEFAULT 0", NULL, NULL, NULL);
            sqlite3_exec(db, "ALTER TABLE messages ADD COLUMN edited INTEGER"
                         " NOT NULL DEFAULT 0", NULL, NULL, NULL);
            /* en los chats 1 a 1 el stanza_id guardado ya era el id */
            sqlite3_exec(db, "UPDATE messages SET msg_id=stanza_id"
                         " WHERE sender IS NULL AND msg_id IS NULL",
                         NULL, NULL, NULL);
            sqlite3_exec(db, "PRAGMA user_version=2", NULL, NULL, NULL);
        }
        if (ver < 3) {
            /* búsqueda: el texto en minúsculas y sin tildes (se llena al
               buscar los que falten, ver history_search) */
            sqlite3_exec(db, "ALTER TABLE messages ADD COLUMN fold TEXT",
                         NULL, NULL, NULL);
            sqlite3_exec(db, "PRAGMA user_version=3", NULL, NULL, NULL);
        }
        if (ver < 4) {
            /* borrados para todos (XEP-0424): queda la marca, no el texto */
            sqlite3_exec(db, "ALTER TABLE messages ADD COLUMN retracted INTEGER"
                         " NOT NULL DEFAULT 0", NULL, NULL, NULL);
            sqlite3_exec(db, "PRAGMA user_version=4", NULL, NULL, NULL);
        }
        if (ver < 5) {
            /* los mensajes sin id (p.ej. los avisos de registro del servidor)
               se duplicaban cada vez que el archivo (MAM) los traía de
               nuevo: quedarse con el primero de cada copia igual */
            sqlite3_exec(db, "DELETE FROM messages WHERE stanza_id IS NULL"
                         " AND msg_id IS NULL AND sender IS NULL AND id NOT IN"
                         " (SELECT MIN(id) FROM messages WHERE stanza_id IS NULL"
                         "  AND msg_id IS NULL AND sender IS NULL"
                         "  GROUP BY account, peer, outgoing, ts, body)",
                         NULL, NULL, NULL);
            sqlite3_exec(db, "PRAGMA user_version=5", NULL, NULL, NULL);
        }
        sqlite3_exec(db, "CREATE INDEX IF NOT EXISTS idx_msg_mid"
                     " ON messages(account, peer, msg_id)", NULL, NULL, NULL);
    }
    sqlite3_prepare_v2(db,
        "INSERT INTO messages(account,peer,outgoing,ts,body,stanza_id,sender,"
        "msg_id,encryption,fold) VALUES(?,?,?,?,?,?,?,?,?,rhino_fold(?5))", -1, &st_insert, NULL);
    /* en grupos el mismo id puede volver como propio o ajeno (reflejo) */
    sqlite3_prepare_v2(db,
        "SELECT 1 FROM messages WHERE account=? AND peer=? AND stanza_id=?"
        " AND (outgoing=? OR sender IS NOT NULL) LIMIT 1", -1, &st_exists, NULL);
    sqlite3_prepare_v2(db,
        "SELECT outgoing, ts, sender, body, msg_id, status, edited, encryption, retracted"
        " FROM ("
        "  SELECT id, outgoing, ts, sender, body, msg_id, status, edited,"
        "  encryption, retracted"
        "  FROM messages"
        "  WHERE account=? AND peer=? AND retracted<2"
        "  ORDER BY ts DESC, id DESC LIMIT ?)"
        " ORDER BY ts ASC, id ASC", -1, &st_last, NULL);
    g_free(cdir); g_free(ddir); g_free(dbpath);
    return TRUE;
fail:
    if (db) {
        sqlite3_close(db);
        db = NULL;
    }
    g_free(cdir); g_free(ddir); g_free(dbpath);
    return FALSE;
}

void store_close(void)
{
    if (db) {
        sqlite3_finalize(st_insert);
        sqlite3_finalize(st_exists);
        sqlite3_finalize(st_last);
        sqlite3_close(db);
        db = NULL;
    }
    if (kf) {
        g_key_file_free(kf);
        kf = NULL;
    }
    g_free(conf_path);
    conf_path = NULL;
}

/* ------------------------------------------------------------------ */

static char *kget(const char *grp, const char *key)
{
    char *v = g_key_file_get_string(kf, grp, key, NULL);
    if (v && !*v) {
        g_free(v);
        return NULL;
    }
    return v;
}

/* Las cuentas van en grupos "account" (la primera, como antes), "account 2",
   "account 3"… El número ("ranura") no cambia aunque se quiten otras. */
static char *acc_group(int slot)
{
    return slot <= 0 ? g_strdup(GRP_ACC) : g_strdup_printf(GRP_ACC " %d", slot + 1);
}

int *store_account_slots(int *n)
{
    gsize ng, i;
    char **groups = g_key_file_get_groups(kf, &ng);
    GArray *a = g_array_new(FALSE, FALSE, sizeof(int));
    for (i = 0; i < ng; i++) {
        int slot = -1;
        if (!strcmp(groups[i], GRP_ACC))
            slot = 0;
        else if (g_str_has_prefix(groups[i], GRP_ACC " "))
            slot = atoi(groups[i] + strlen(GRP_ACC " ")) - 1;
        if (slot >= 0) {
            char *j = kget(groups[i], "jid");
            if (j)
                g_array_append_val(a, slot);
            g_free(j);
        }
    }
    g_strfreev(groups);
    *n = a->len;
    return (int *)g_array_free(a, FALSE);
}

int store_account_new_slot(void)
{
    int n, i, max = -1, *s = store_account_slots(&n);
    for (i = 0; i < n; i++)
        max = MAX(max, s[i]);
    g_free(s);
    return max + 1;
}

gboolean store_load_account_slot(int slot, CoreAccount *acc, gboolean *remember_pw)
{
    char *g = acc_group(slot);
    memset(acc, 0, sizeof *acc);
    acc->jid = kget(g, "jid");
    if (!acc->jid) {
        g_free(g);
        return FALSE;
    }
    acc->password = kget(g, "password");
    acc->resource = kget(g, "resource");
    /* recurso propio de esta instalación: con el fijo "rhinochat", dos
       RhinoChat de la misma cuenta (otra PC) se echaban uno al otro */
    if (!acc->resource || !*acc->resource ||
        !g_ascii_strcasecmp(acc->resource, "rhinochat")) {
        g_free(acc->resource);
        acc->resource = g_strdup_printf("rhinochat-%04x", g_random_int() & 0xffff);
        g_key_file_set_string(kf, g, "resource", acc->resource);
        conf_save();
    }
    acc->host = kget(g, "host");
    acc->port = (unsigned short)g_key_file_get_integer(kf, g, "port", NULL);
    acc->pinned_cert = kget(g, "pinned_cert");
    if (remember_pw)
        *remember_pw = acc->password != NULL;
    g_free(g);
    return TRUE;
}

gboolean store_load_account(CoreAccount *acc, gboolean *remember_pw)
{
    return store_load_account_slot(0, acc, remember_pw);
}

void store_save_account_slot(int slot, const CoreAccount *acc, gboolean remember_pw)
{
    char *g = acc_group(slot);
    char *old_jid = kget(g, "jid");
    /* si cambió la cuenta, el certificado fijado ya no aplica */
    if (old_jid && g_strcmp0(old_jid, acc->jid))
        g_key_file_remove_key(kf, g, "pinned_cert", NULL);
    g_free(old_jid);
    g_key_file_set_string(kf, g, "jid", acc->jid ? acc->jid : "");
    if (remember_pw && acc->password)
        g_key_file_set_string(kf, g, "password", acc->password);
    else
        g_key_file_remove_key(kf, g, "password", NULL);
    g_key_file_set_string(kf, g, "resource", acc->resource ? acc->resource : "");
    g_key_file_set_string(kf, g, "host", acc->host ? acc->host : "");
    g_key_file_set_integer(kf, g, "port", acc->port);
    conf_save();
    g_free(g);
}

void store_save_account(const CoreAccount *acc, gboolean remember_pw)
{
    store_save_account_slot(0, acc, remember_pw);
}

void store_remove_account_slot(int slot)
{
    char *g = acc_group(slot);
    g_key_file_remove_group(kf, g, NULL);
    conf_save();
    g_free(g);
}

gboolean store_account_enabled(int slot)
{
    char *g = acc_group(slot);
    GError *e = NULL;
    gboolean on = g_key_file_get_boolean(kf, g, "enabled", &e);
    if (e) {           /* no está la clave: activada */
        g_error_free(e);
        on = TRUE;
    }
    g_free(g);
    return on;
}

void store_account_set_enabled(int slot, gboolean on)
{
    char *g = acc_group(slot);
    g_key_file_set_boolean(kf, g, "enabled", on);
    conf_save();
    g_free(g);
}

void store_set_pinned_cert_slot(int slot, const char *sha256)
{
    char *g = acc_group(slot);
    if (sha256)
        g_key_file_set_string(kf, g, "pinned_cert", sha256);
    else
        g_key_file_remove_key(kf, g, "pinned_cert", NULL);
    conf_save();
    g_free(g);
}

void store_set_pinned_cert(const char *sha256)
{
    store_set_pinned_cert_slot(0, sha256);
}

void store_account_clear(CoreAccount *acc)
{
    g_free(acc->jid);
    if (acc->password) {
        memset(acc->password, 0, strlen(acc->password));
        g_free(acc->password);
    }
    g_free(acc->resource);
    g_free(acc->host);
    g_free(acc->pinned_cert);
    memset(acc, 0, sizeof *acc);
}

int store_get_int(const char *key, int def)
{
    GError *e = NULL;
    int v = g_key_file_get_integer(kf, GRP_PREF, key, &e);
    if (e) {
        g_error_free(e);
        return def;
    }
    return v;
}

void store_set_int(const char *key, int val)
{
    g_key_file_set_integer(kf, GRP_PREF, key, val);
    conf_save();
}

char *store_get_str(const char *key)
{
    return kget(GRP_PREF, key);
}

void store_set_str(const char *key, const char *val)
{
    g_key_file_set_string(kf, GRP_PREF, key, val ? val : "");
    conf_save();
}

/* ------------------------------------------------------------------ */

gboolean history_add(const char *account, const char *peer,
                     const char *sender, gboolean outgoing, gint64 ts,
                     const char *body, const char *stanza_id,
                     const char *msg_id)
{
    return history_add_enc(account, peer, sender, outgoing, ts, body,
                           stanza_id, msg_id, 0);
}

gboolean history_add_enc(const char *account, const char *peer,
                         const char *sender, gboolean outgoing, gint64 ts,
                         const char *body, const char *stanza_id,
                         const char *msg_id, int encryption)
{
    if (!db || !account || !peer || !body)
        return TRUE;
    if (stanza_id && *stanza_id) {
        int found;
        sqlite3_reset(st_exists);
        sqlite3_bind_text(st_exists, 1, account, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st_exists, 2, peer, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st_exists, 3, stanza_id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st_exists, 4, outgoing ? 1 : 0);
        found = sqlite3_step(st_exists) == SQLITE_ROW;
        sqlite3_reset(st_exists);
        if (found)
            return FALSE;
        {
            /* el mismo mensaje guardado antes sin id (versiones viejas, o
               un aviso del servidor recibido en vivo): se le pone el id y
               no se agrega otra vez */
            sqlite3_stmt *up;
            int changed;
            sqlite3_prepare_v2(db, "UPDATE messages SET stanza_id=?1,"
                               " msg_id=COALESCE(msg_id, ?7) WHERE id=(SELECT id"
                               " FROM messages WHERE account=?2 AND peer=?3"
                               " AND outgoing=?4 AND body=?5 AND ABS(ts-?6)<=2"
                               " AND stanza_id IS NULL AND msg_id IS NULL LIMIT 1)",
                               -1, &up, NULL);
            sqlite3_bind_text(up, 1, stanza_id, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(up, 2, account, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(up, 3, peer, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(up, 4, outgoing ? 1 : 0);
            sqlite3_bind_text(up, 5, body, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(up, 6, ts);
            if (msg_id)
                sqlite3_bind_text(up, 7, msg_id, -1, SQLITE_TRANSIENT);
            else
                sqlite3_bind_null(up, 7);
            sqlite3_step(up);
            changed = sqlite3_changes(db);
            sqlite3_finalize(up);
            if (changed > 0)
                return FALSE;
        }
    }
    sqlite3_reset(st_insert);
    sqlite3_bind_text(st_insert, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st_insert, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st_insert, 3, outgoing ? 1 : 0);
    sqlite3_bind_int64(st_insert, 4, ts);
    sqlite3_bind_text(st_insert, 5, body, -1, SQLITE_TRANSIENT);
    if (stanza_id && *stanza_id)
        sqlite3_bind_text(st_insert, 6, stanza_id, -1, SQLITE_TRANSIENT);
    else
        sqlite3_bind_null(st_insert, 6);
    if (sender)
        sqlite3_bind_text(st_insert, 7, sender, -1, SQLITE_TRANSIENT);
    else
        sqlite3_bind_null(st_insert, 7);
    if (msg_id && *msg_id)
        sqlite3_bind_text(st_insert, 8, msg_id, -1, SQLITE_TRANSIENT);
    else
        sqlite3_bind_null(st_insert, 8);
    sqlite3_bind_int(st_insert, 9, encryption);
    if (sqlite3_step(st_insert) != SQLITE_DONE)
        g_warning("historial: %s", sqlite3_errmsg(db));
    sqlite3_reset(st_insert);
    return TRUE;
}

void history_load_last(const char *account, const char *peer, int n,
                       HistoryFn fn, gpointer ud)
{
    if (!db || !account || !peer)
        return;
    sqlite3_reset(st_last);
    sqlite3_bind_text(st_last, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st_last, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st_last, 3, n);
    while (sqlite3_step(st_last) == SQLITE_ROW) {
        HistoryRow r;
        r.outgoing = sqlite3_column_int(st_last, 0) != 0;
        r.ts = sqlite3_column_int64(st_last, 1);
        r.sender = (const char *)sqlite3_column_text(st_last, 2);
        r.body = (const char *)sqlite3_column_text(st_last, 3);
        r.msg_id = (const char *)sqlite3_column_text(st_last, 4);
        r.status = sqlite3_column_int(st_last, 5);
        r.edited = sqlite3_column_int(st_last, 6) != 0;
        r.encryption = sqlite3_column_int(st_last, 7);
        r.retracted = sqlite3_column_int(st_last, 8) != 0;
        r.id = 0;
        fn(&r, ud);
    }
    sqlite3_reset(st_last);
}

/* LIKE con comodines escapados */
static char *like_pattern(const char *folded)
{
    GString *g = g_string_new("%");
    const char *p;
    for (p = folded; *p; p++) {
        if (*p == '%' || *p == '_' || *p == '\\')
            g_string_append_c(g, '\\');
        g_string_append_c(g, *p);
    }
    g_string_append_c(g, '%');
    return g_string_free(g, FALSE);
}

int history_search(const char *account, const char *peer, const char *query,
                   int limit, SearchFn fn, gpointer ud)
{
    char *fq, **terms;
    GString *sql;
    sqlite3_stmt *st = NULL;
    int i, nt = 0, arg, count = 0;
    if (!db || !account || !query)
        return 0;
    fq = text_fold(query);
    terms = g_strsplit_set(fq, " \t\n", -1);
    g_free(fq);
    /* mensajes guardados por una versión vieja, sin texto plegado */
    sqlite3_exec(db, "UPDATE messages SET fold=rhino_fold(body) WHERE fold IS NULL",
                 NULL, NULL, NULL);
    sql = g_string_new("SELECT id, peer, outgoing, ts, sender, body, encryption"
                       " FROM messages WHERE account=?1");
    if (peer)
        g_string_append(sql, " AND peer=?2");
    arg = 3;
    for (i = 0; terms[i] && nt < 8; i++)
        if (*terms[i]) {
            g_string_append_printf(sql, " AND fold LIKE ?%d ESCAPE '\\'", arg++);
            nt++;
        }
    g_string_append_printf(sql, " ORDER BY ts DESC, id DESC LIMIT %d", limit);
    if (nt && sqlite3_prepare_v2(db, sql->str, -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
        if (peer)
            sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
        arg = 3;
        for (i = 0; terms[i] && arg < 3 + nt; i++)
            if (*terms[i])
                sqlite3_bind_text(st, arg++, like_pattern(terms[i]), -1, g_free);
        while (sqlite3_step(st) == SQLITE_ROW) {
            SearchHit h;
            h.id = sqlite3_column_int64(st, 0);
            h.peer = (const char *)sqlite3_column_text(st, 1);
            h.outgoing = sqlite3_column_int(st, 2) != 0;
            h.ts = sqlite3_column_int64(st, 3);
            h.sender = (const char *)sqlite3_column_text(st, 4);
            h.body = (const char *)sqlite3_column_text(st, 5);
            h.encryption = sqlite3_column_int(st, 6);
            count++;
            fn(&h, ud);
        }
    }
    if (st)
        sqlite3_finalize(st);
    g_string_free(sql, TRUE);
    g_strfreev(terms);
    return count;
}

void history_load_around(const char *account, const char *peer, gint64 id,
                         int n, HistoryFn fn, gpointer ud)
{
    sqlite3_stmt *st;
    gint64 ts;
    if (!db || !account || !peer)
        return;
    sqlite3_prepare_v2(db, "SELECT ts FROM messages WHERE id=?", -1, &st, NULL);
    sqlite3_bind_int64(st, 1, id);
    if (sqlite3_step(st) != SQLITE_ROW) {
        sqlite3_finalize(st);
        return;
    }
    ts = sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
#define COLS " id, outgoing, ts, sender, body, msg_id, status, edited, encryption, retracted "
    sqlite3_prepare_v2(db,
        "SELECT * FROM ("
        " SELECT" COLS "FROM messages WHERE account=?1 AND peer=?2"
        " AND retracted<2 AND (ts<?3 OR (ts=?3 AND id<=?4)) ORDER BY ts DESC, id DESC LIMIT ?5)"
        " UNION ALL SELECT * FROM ("
        " SELECT" COLS "FROM messages WHERE account=?1 AND peer=?2"
        " AND retracted<2 AND (ts>?3 OR (ts=?3 AND id>?4)) ORDER BY ts ASC, id ASC LIMIT ?5)"
        " ORDER BY ts ASC, id ASC", -1, &st, NULL);
#undef COLS
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, ts);
    sqlite3_bind_int64(st, 4, id);
    sqlite3_bind_int(st, 5, n);
    while (sqlite3_step(st) == SQLITE_ROW) {
        HistoryRow r;
        r.id = sqlite3_column_int64(st, 0);
        r.outgoing = sqlite3_column_int(st, 1) != 0;
        r.ts = sqlite3_column_int64(st, 2);
        r.sender = (const char *)sqlite3_column_text(st, 3);
        r.body = (const char *)sqlite3_column_text(st, 4);
        r.msg_id = (const char *)sqlite3_column_text(st, 5);
        r.status = sqlite3_column_int(st, 6);
        r.edited = sqlite3_column_int(st, 7) != 0;
        r.encryption = sqlite3_column_int(st, 8);
        r.retracted = sqlite3_column_int(st, 9) != 0;
        fn(&r, ud);
    }
    sqlite3_finalize(st);
}

/* ------------------------------------------------------------------ */
/* adjuntos                                                            */

char *store_file_rel(const char *url)
{
    sqlite3_stmt *st;
    char *r = NULL;
    if (!db || !url)
        return NULL;
    sqlite3_prepare_v2(db, "SELECT rel FROM files WHERE url=?", -1, &st, NULL);
    sqlite3_bind_text(st, 1, url, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW)
        r = g_strdup((const char *)sqlite3_column_text(st, 0));
    sqlite3_finalize(st);
    return r;
}

gboolean store_file_rel_used(const char *rel)
{
    sqlite3_stmt *st;
    gboolean r;
    if (!db)
        return FALSE;
    sqlite3_prepare_v2(db, "SELECT 1 FROM files WHERE rel=?", -1, &st, NULL);
    sqlite3_bind_text(st, 1, rel, -1, SQLITE_TRANSIENT);
    r = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    return r;
}

void store_file_add(const char *url, const char *peer, gint64 ts, const char *rel)
{
    sqlite3_stmt *st;
    if (!db)
        return;
    sqlite3_prepare_v2(db, "INSERT OR IGNORE INTO files(url,peer,ts,rel) VALUES(?,?,?,?)",
                       -1, &st, NULL);
    sqlite3_bind_text(st, 1, url, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, ts);
    sqlite3_bind_text(st, 4, rel, -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

void history_scan_links(LinkScanFn fn, gpointer ud)
{
    sqlite3_stmt *st;
    if (!db)
        return;
    sqlite3_prepare_v2(db,
        "SELECT peer, ts, body FROM messages"
        " WHERE (body LIKE 'http%' OR body LIKE 'aesgcm:%') AND body NOT LIKE '% %'"
        " ORDER BY ts", -1, &st, NULL);
    while (sqlite3_step(st) == SQLITE_ROW)
        fn((const char *)sqlite3_column_text(st, 0), sqlite3_column_int64(st, 1),
           (const char *)sqlite3_column_text(st, 2), ud);
    sqlite3_finalize(st);
}

gint64 history_newest_chat(const char *account)
{
    sqlite3_stmt *st;
    gint64 r = 0;
    if (!db || !account)
        return 0;
    sqlite3_prepare_v2(db, "SELECT MAX(ts) FROM messages WHERE account=? AND sender IS NULL",
                       -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW)
        r = sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return r;
}

gint64 history_oldest_peer(const char *account, const char *peer)
{
    sqlite3_stmt *st;
    gint64 r = 0;
    if (!db || !account || !peer)
        return 0;
    sqlite3_prepare_v2(db, "SELECT MIN(ts) FROM messages WHERE account=? AND peer=?",
                       -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW)
        r = sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return r;
}

gint64 history_newest_peer(const char *account, const char *peer)
{
    sqlite3_stmt *st;
    gint64 r = 0;
    if (!db || !account || !peer)
        return 0;
    sqlite3_prepare_v2(db, "SELECT MAX(ts) FROM messages WHERE account=? AND peer=?",
                       -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW)
        r = sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return r;
}

/* cuántos mensajes hay de peer desde el momento since (para el sombreado
   de actividad de los grupos) */
int history_count_since(const char *account, const char *peer, gint64 since)
{
    sqlite3_stmt *st;
    int r = 0;
    if (!db || !account || !peer)
        return 0;
    sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM messages WHERE account=? AND peer=?"
                       " AND ts>? AND retracted<2", -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, since);
    if (sqlite3_step(st) == SQLITE_ROW)
        r = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return r;
}

gboolean history_seen(const char *account, const char *peer, const char *id)
{
    sqlite3_stmt *st;
    gboolean r;
    if (!db || !account || !peer || !id)
        return FALSE;
    sqlite3_prepare_v2(db, "SELECT 1 FROM messages WHERE account=? AND peer=?"
                       " AND (stanza_id=?3 OR msg_id=?3) LIMIT 1", -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, id, -1, SQLITE_TRANSIENT);
    r = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    return r;
}

void history_recent(const char *account, int n, RecentFn fn, gpointer ud)
{
    sqlite3_stmt *st;
    if (!db || !account)
        return;
    /* SQLite devuelve las demás columnas de la fila con el MAX(ts) */
    sqlite3_prepare_v2(db,
        "SELECT peer, MAX(ts), sender, outgoing, body FROM messages"
        " WHERE account=? AND retracted<2 GROUP BY peer ORDER BY 2 DESC LIMIT ?",
        -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 2, n);
    while (sqlite3_step(st) == SQLITE_ROW)
        fn((const char *)sqlite3_column_text(st, 0),
           sqlite3_column_int64(st, 1),
           (const char *)sqlite3_column_text(st, 2),
           sqlite3_column_int(st, 3) != 0,
           (const char *)sqlite3_column_text(st, 4), ud);
    sqlite3_finalize(st);
}

gboolean history_correct(const char *account, const char *peer,
                         const char *sender, gboolean outgoing,
                         const char *msg_id, const char *body)
{
    sqlite3_stmt *st;
    gboolean ok;
    if (!db || !account || !peer || !msg_id || !body)
        return FALSE;
    /* "sender IS ?" compara también NULL (chats 1 a 1) */
    sqlite3_prepare_v2(db,
        "UPDATE messages SET body=?1, fold=rhino_fold(?1), edited=1 WHERE account=? AND peer=?"
        " AND outgoing=? AND sender IS ? AND msg_id=?", -1, &st, NULL);
    sqlite3_bind_text(st, 1, body, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 4, outgoing ? 1 : 0);
    if (sender)
        sqlite3_bind_text(st, 5, sender, -1, SQLITE_TRANSIENT);
    else
        sqlite3_bind_null(st, 5);
    sqlite3_bind_text(st, 6, msg_id, -1, SQLITE_TRANSIENT);
    ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(db) > 0;
    sqlite3_finalize(st);
    return ok;
}

/* fila de un mensaje: por msg_id, o por el stanza-id de la sala */
static gint64 find_row(const char *account, const char *peer, const char *sender,
                       gboolean outgoing, const char *id, gboolean by_sid,
                       char **msg_id)
{
    sqlite3_stmt *st;
    gint64 row = 0;
    sqlite3_prepare_v2(db, by_sid
        ? "SELECT id, msg_id FROM messages WHERE account=? AND peer=? AND outgoing=?"
          " AND sender IS ? AND stanza_id=? ORDER BY id DESC LIMIT 1"
        : "SELECT id, msg_id FROM messages WHERE account=? AND peer=? AND outgoing=?"
          " AND sender IS ? AND msg_id=? ORDER BY id DESC LIMIT 1", -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 3, outgoing ? 1 : 0);
    if (sender)
        sqlite3_bind_text(st, 4, sender, -1, SQLITE_TRANSIENT);
    else
        sqlite3_bind_null(st, 4);
    sqlite3_bind_text(st, 5, id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW) {
        row = sqlite3_column_int64(st, 0);
        if (msg_id)
            *msg_id = g_strdup((const char *)sqlite3_column_text(st, 1));
    }
    sqlite3_finalize(st);
    return row;
}

char *history_retract(const char *account, const char *peer, const char *sender,
                      gboolean outgoing, const char *id, gboolean by_sid)
{
    sqlite3_stmt *st;
    char *msg_id = NULL;
    gint64 row;
    if (!db || !account || !peer || !id)
        return NULL;
    row = find_row(account, peer, sender, outgoing, id, by_sid, &msg_id);
    if (!row)
        return NULL;
    sqlite3_prepare_v2(db, "UPDATE messages SET body='', fold='', retracted=1"
                       " WHERE id=?", -1, &st, NULL);
    sqlite3_bind_int64(st, 1, row);
    sqlite3_step(st);
    sqlite3_finalize(st);
    return msg_id ? msg_id : g_strdup("");
}

/* el mensaje al que apunta una reacción (por su id o el de la sala):
   devuelve su msg_id, si es propio y quién lo mandó (en grupos) */
char *history_find_target(const char *account, const char *peer, const char *target,
                          gboolean *outgoing, char **sender)
{
    sqlite3_stmt *st;
    char *r = NULL;
    if (sender)
        *sender = NULL;
    if (!db || !account || !peer || !target)
        return NULL;
    sqlite3_prepare_v2(db, "SELECT msg_id, outgoing, sender FROM messages WHERE"
                       " account=? AND peer=? AND (msg_id=?3 OR stanza_id=?3)"
                       " ORDER BY id DESC LIMIT 1", -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, target, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_text(st, 0)) {
        r = g_strdup((const char *)sqlite3_column_text(st, 0));
        if (outgoing)
            *outgoing = sqlite3_column_int(st, 1) != 0;
        if (sender && sqlite3_column_text(st, 2))
            *sender = g_strdup((const char *)sqlite3_column_text(st, 2));
    }
    sqlite3_finalize(st);
    return r;
}

/* emojis: separados por "\n"; vacío = quitó sus reacciones */
void reaction_set(const char *account, const char *peer, const char *target,
                  const char *sender, const char *emojis, gint64 ts)
{
    sqlite3_stmt *st;
    if (!db || !account || !peer || !target || !sender)
        return;
    if (!emojis || !*emojis) {
        sqlite3_prepare_v2(db, "DELETE FROM reactions WHERE account=? AND peer=?"
                           " AND target=? AND sender=?", -1, &st, NULL);
    } else {
        sqlite3_prepare_v2(db, "INSERT INTO reactions(account,peer,target,sender,"
                           "emojis,ts) VALUES(?,?,?,?,?,?) ON CONFLICT(account,"
                           "peer,target,sender) DO UPDATE SET emojis=excluded.emojis,"
                           " ts=excluded.ts WHERE excluded.ts>=reactions.ts",
                           -1, &st, NULL);
        sqlite3_bind_text(st, 5, emojis, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(st, 6, ts);
    }
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, target, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, sender, -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

/* "👌 2  ❤️" para mostrar bajo el globo (NULL si no hay); mine: las
   propias (de sender == me), separadas por "\n" */
char *reaction_summary(const char *account, const char *peer, const char *target,
                       const char *me, char **mine, char **who)
{
    sqlite3_stmt *st;
    GPtrArray *order = g_ptr_array_new();
    GHashTable *count = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GString *out = g_string_new(NULL), *names = g_string_new(NULL);
    guint i;
    if (mine)
        *mine = NULL;
    if (who)
        *who = NULL;
    if (!db || !account || !peer || !target) {
        g_ptr_array_free(order, TRUE);
        g_hash_table_destroy(count);
        g_string_free(names, TRUE);
        g_string_free(out, TRUE);
        return NULL;
    }
    sqlite3_prepare_v2(db, "SELECT sender, emojis FROM reactions WHERE account=?"
                       " AND peer=? AND target=? ORDER BY ts", -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, target, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW) {
        const char *s = (const char *)sqlite3_column_text(st, 0);
        const char *e = (const char *)sqlite3_column_text(st, 1);
        char **v = g_strsplit(e ? e : "", "\n", 0), **p;
        for (p = v; *p; p++) {
            gpointer n;
            if (!**p)
                continue;
            if (!g_hash_table_lookup_extended(count, *p, NULL, &n)) {
                g_hash_table_insert(count, g_strdup(*p), GINT_TO_POINTER(1));
                g_ptr_array_add(order, g_strdup(*p));
            } else
                g_hash_table_insert(count, g_strdup(*p), GINT_TO_POINTER(GPOINTER_TO_INT(n) + 1));
        }
        if (mine && me && !g_strcmp0(s, me))
            *mine = g_strdup(e);
        if (s)
            g_string_append_printf(names, "%s%s: %s", names->len ? "\n" : "", s,
                                   e ? e : "");
        g_strfreev(v);
    }
    sqlite3_finalize(st);
    for (i = 0; i < order->len; i++) {
        const char *e = g_ptr_array_index(order, i);
        int n = GPOINTER_TO_INT(g_hash_table_lookup(count, e));
        if (out->len)
            g_string_append(out, "  ");
        g_string_append(out, e);
        if (n > 1)
            g_string_append_printf(out, " %d", n);
        g_free(g_ptr_array_index(order, i));
    }
    g_ptr_array_free(order, TRUE);
    g_hash_table_destroy(count);
    if (who && names->len)
        *who = g_string_free(names, FALSE);
    else
        g_string_free(names, TRUE);
    if (!out->len) {
        g_string_free(out, TRUE);
        return NULL;
    }
    return g_string_free(out, FALSE);
}

/* id que puso la sala a un mensaje (propio o ajeno) */
char *history_room_sid(const char *account, const char *peer, const char *msg_id)
{
    sqlite3_stmt *st;
    char *r = NULL;
    if (!db || !account || !peer || !msg_id)
        return NULL;
    sqlite3_prepare_v2(db, "SELECT stanza_id FROM messages WHERE account=? AND peer=?"
                       " AND msg_id=? AND stanza_id IS NOT NULL ORDER BY id DESC LIMIT 1",
                       -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, msg_id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_text(st, 0))
        r = g_strdup((const char *)sqlite3_column_text(st, 0));
    sqlite3_finalize(st);
    return r;
}

char *history_stanza_id(const char *account, const char *peer, const char *msg_id)
{
    sqlite3_stmt *st;
    char *r = NULL;
    if (!db || !account || !peer || !msg_id)
        return NULL;
    sqlite3_prepare_v2(db, "SELECT stanza_id FROM messages WHERE account=? AND peer=?"
                       " AND outgoing=1 AND msg_id=? ORDER BY id DESC LIMIT 1", -1, &st, NULL);
    sqlite3_bind_text(st, 1, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, msg_id, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_text(st, 0))
        r = g_strdup((const char *)sqlite3_column_text(st, 0));
    sqlite3_finalize(st);
    return r;
}

void history_delete(const char *account, const char *peer, const char *sender,
                    gboolean outgoing, const char *msg_id)
{
    sqlite3_stmt *st;
    gint64 row;
    if (!db || !account || !peer || !msg_id)
        return;
    row = find_row(account, peer, sender, outgoing, msg_id, FALSE, NULL);
    if (!row)
        return;
    /* no se borra la fila: queda oculta (retracted=2) para que la sala, al
       volver a mandar su historial, no la vuelva a agregar */
    sqlite3_prepare_v2(db, "UPDATE messages SET body='', fold='', retracted=2"
                       " WHERE id=?", -1, &st, NULL);
    sqlite3_bind_int64(st, 1, row);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

void history_set_status(const char *account, const char *peer,
                        const char *msg_id, int status, gboolean upto)
{
    sqlite3_stmt *st;
    if (!db || !account || !peer || !msg_id)
        return;
    sqlite3_prepare_v2(db, upto
        ? "UPDATE messages SET status=MAX(status,?1) WHERE account=?2"
          " AND peer=?3 AND outgoing=1 AND sender IS NULL AND id<=("
          "  SELECT id FROM messages WHERE account=?2 AND peer=?3"
          "  AND outgoing=1 AND msg_id=?4 ORDER BY id DESC LIMIT 1)"
        : "UPDATE messages SET status=MAX(status,?1) WHERE account=?2"
          " AND peer=?3 AND outgoing=1 AND msg_id=?4", -1, &st, NULL);
    sqlite3_bind_int(st, 1, status);
    sqlite3_bind_text(st, 2, account, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 3, peer, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 4, msg_id, -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
    sqlite3_finalize(st);
}

/* ------------------------------------------------------------------ */
/* grupos locales: [room sala@conference.servidor] nick=… name=… autojoin=… */

GList *store_rooms(void)
{
    gsize n, i;
    char **groups = g_key_file_get_groups(kf, &n);
    GList *out = NULL;
    for (i = 0; i < n; i++) {
        StoreRoom *r;
        if (!g_str_has_prefix(groups[i], "room "))
            continue;
        r = g_new0(StoreRoom, 1);
        r->room = g_strdup(groups[i] + 5);
        r->nick = kget(groups[i], "nick");
        r->name = kget(groups[i], "name");
        r->autojoin = g_key_file_get_boolean(kf, groups[i], "autojoin", NULL);
        r->account = kget(groups[i], "account");
        out = g_list_prepend(out, r);
    }
    g_strfreev(groups);
    return g_list_reverse(out);
}

static void store_room_free1(gpointer p)
{
    StoreRoom *r = p;
    g_free(r->room); g_free(r->nick); g_free(r->name); g_free(r->account);
    g_free(r);
}

void store_rooms_free(GList *l)
{
    g_list_free_full(l, store_room_free1);
}

void store_room_set(const char *room, const char *nick, const char *name,
                    gboolean autojoin, const char *account)
{
    char *g = g_strdup_printf("room %s", room);
    if (account)
        g_key_file_set_string(kf, g, "account", account);
    g_key_file_set_string(kf, g, "nick", nick ? nick : "");
    g_key_file_set_string(kf, g, "name", name ? name : "");
    g_key_file_set_boolean(kf, g, "autojoin", autojoin);
    conf_save();
    g_free(g);
}

void store_room_remove(const char *room)
{
    char *g = g_strdup_printf("room %s", room);
    g_key_file_remove_group(kf, g, NULL);
    conf_save();
    g_free(g);
}
