/*
 * RhinoChat - omemo_store.c: almacén de libomemo-c sobre SQLite y
 * proveedor criptográfico con OpenSSL.
 *
 * El proveedor sigue el de las pruebas de libomemo-c
 * (tests/test_common_openssl.c, GPL-3.0).
 */
#include <string.h>
#include <limits.h>
#include <glib/gstdio.h>
#include <sqlite3.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <key_helper.h>
#include <curve.h>
#include <ratchet.h>
#include <session_pre_key.h>
#include "omemo_store.h"

static struct {
    sqlite3 *db;
    char *account;
    uint32_t device;
    signal_buffer *ik_pub, *ik_priv;
    signal_context *ctx;
    signal_protocol_store_context *sctx;
} O;

/* una por cuenta: el núcleo la cambia junto con la cuenta activa */
void omemo_store_register_state(void);
extern void core_state_slot(void *ptr, gsize size);
void omemo_store_register_state(void) { core_state_slot(&O, sizeof O); }

/* ------------------------------------------------------------------ */
/* criptografía (OpenSSL)                                              */

static int c_random(uint8_t *data, size_t len, void *ud)
{
    (void)ud;
    return RAND_bytes(data, (int)len) == 1 ? 0 : SG_ERR_UNKNOWN;
}

static int c_hmac_init(void **hctx, const uint8_t *key, size_t key_len, void *ud)
{
    HMAC_CTX *ctx = HMAC_CTX_new();
    (void)ud;
    if (!ctx)
        return SG_ERR_NOMEM;
    *hctx = ctx;
    return HMAC_Init_ex(ctx, key, (int)key_len, EVP_sha256(), NULL) == 1
        ? 0 : SG_ERR_UNKNOWN;
}

static int c_hmac_update(void *hctx, const uint8_t *data, size_t len, void *ud)
{
    (void)ud;
    return HMAC_Update(hctx, data, len) == 1 ? 0 : SG_ERR_UNKNOWN;
}

static int c_hmac_final(void *hctx, signal_buffer **out, void *ud)
{
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    (void)ud;
    if (HMAC_Final(hctx, md, &len) != 1)
        return SG_ERR_UNKNOWN;
    *out = signal_buffer_create(md, len);
    return *out ? 0 : SG_ERR_NOMEM;
}

static void c_hmac_cleanup(void *hctx, void *ud)
{
    (void)ud;
    if (hctx)
        HMAC_CTX_free(hctx);
}

static int c_sha512_init(void **dctx, void *ud)
{
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    (void)ud;
    if (!ctx)
        return SG_ERR_NOMEM;
    if (EVP_DigestInit_ex(ctx, EVP_sha512(), NULL) != 1) {
        EVP_MD_CTX_free(ctx);
        return SG_ERR_UNKNOWN;
    }
    *dctx = ctx;
    return 0;
}

static int c_sha512_update(void *dctx, const uint8_t *data, size_t len, void *ud)
{
    (void)ud;
    return EVP_DigestUpdate(dctx, data, len) == 1 ? 0 : SG_ERR_UNKNOWN;
}

static int c_sha512_final(void *dctx, signal_buffer **out, void *ud)
{
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    (void)ud;
    if (EVP_DigestFinal_ex(dctx, md, &len) != 1 ||
        EVP_DigestInit_ex(dctx, EVP_sha512(), NULL) != 1)
        return SG_ERR_UNKNOWN;
    *out = signal_buffer_create(md, len);
    return *out ? 0 : SG_ERR_NOMEM;
}

static void c_sha512_cleanup(void *dctx, void *ud)
{
    (void)ud;
    if (dctx)
        EVP_MD_CTX_free(dctx);
}

static const EVP_CIPHER *aes(int cipher, size_t key_len)
{
    if (cipher == SG_CIPHER_AES_CBC_PKCS5)
        return key_len == 16 ? EVP_aes_128_cbc() : key_len == 24 ? EVP_aes_192_cbc()
             : key_len == 32 ? EVP_aes_256_cbc() : NULL;
    if (cipher == SG_CIPHER_AES_CTR_NOPADDING)
        return key_len == 16 ? EVP_aes_128_ctr() : key_len == 24 ? EVP_aes_192_ctr()
             : key_len == 32 ? EVP_aes_256_ctr() : NULL;
    return NULL;
}

static int c_crypt(gboolean enc, signal_buffer **out, int cipher,
                   const uint8_t *key, size_t key_len,
                   const uint8_t *iv, size_t iv_len,
                   const uint8_t *in, size_t in_len)
{
    const EVP_CIPHER *ev = aes(cipher, key_len);
    EVP_CIPHER_CTX *ctx;
    uint8_t *buf;
    int l1 = 0, l2 = 0, ok;
    if (!ev || iv_len != 16 || in_len > (size_t)(INT_MAX - 32))
        return SG_ERR_UNKNOWN;
    ctx = EVP_CIPHER_CTX_new();
    if (!ctx)
        return SG_ERR_NOMEM;
    buf = g_malloc(in_len + EVP_CIPHER_block_size(ev) + 1);
    ok = (enc ? EVP_EncryptInit_ex(ctx, ev, NULL, key, iv)
              : EVP_DecryptInit_ex(ctx, ev, NULL, key, iv)) == 1;
    if (ok && cipher == SG_CIPHER_AES_CTR_NOPADDING)
        ok = EVP_CIPHER_CTX_set_padding(ctx, 0) == 1;
    if (ok)
        ok = (enc ? EVP_EncryptUpdate(ctx, buf, &l1, in, (int)in_len)
                  : EVP_DecryptUpdate(ctx, buf, &l1, in, (int)in_len)) == 1;
    if (ok)
        ok = (enc ? EVP_EncryptFinal_ex(ctx, buf + l1, &l2)
                  : EVP_DecryptFinal_ex(ctx, buf + l1, &l2)) == 1;
    if (ok)
        *out = signal_buffer_create(buf, (size_t)(l1 + l2));
    EVP_CIPHER_CTX_free(ctx);
    g_free(buf);
    return ok ? 0 : SG_ERR_UNKNOWN;
}

static int c_encrypt(signal_buffer **out, int cipher, const uint8_t *key,
                     size_t key_len, const uint8_t *iv, size_t iv_len,
                     const uint8_t *in, size_t in_len, void *ud)
{
    (void)ud;
    return c_crypt(TRUE, out, cipher, key, key_len, iv, iv_len, in, in_len);
}

static int c_decrypt(signal_buffer **out, int cipher, const uint8_t *key,
                     size_t key_len, const uint8_t *iv, size_t iv_len,
                     const uint8_t *in, size_t in_len, void *ud)
{
    (void)ud;
    return c_crypt(FALSE, out, cipher, key, key_len, iv, iv_len, in, in_len);
}

/* ------------------------------------------------------------------ */
/* SQLite                                                              */

static sqlite3_stmt *q(const char *sql)
{
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(O.db, sql, -1, &st, NULL) != SQLITE_OK)
        g_warning("omemo: %s: %s", sql, sqlite3_errmsg(O.db));
    sqlite3_bind_text(st, 1, O.account, -1, SQLITE_STATIC);
    return st;
}

static char *addr_name(const signal_protocol_address *a)
{
    return g_strndup(a->name, a->name_len);
}

static int step_done(sqlite3_stmt *st)
{
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? 0 : SG_ERR_UNKNOWN;
}

static signal_buffer *col_buf(sqlite3_stmt *st, int i)
{
    return signal_buffer_create(sqlite3_column_blob(st, i),
                                (size_t)sqlite3_column_bytes(st, i));
}

/* --- sesiones --- */

static int s_load(signal_buffer **record, signal_buffer **user_record,
                  const signal_protocol_address *a, void *ud)
{
    char *name = addr_name(a);
    sqlite3_stmt *st = q("SELECT record, user_record FROM sessions WHERE "
                         "account=?1 AND name=?2 AND device=?3");
    int found;
    (void)ud;
    sqlite3_bind_text(st, 2, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, a->device_id);
    found = sqlite3_step(st) == SQLITE_ROW;
    if (found) {
        *record = col_buf(st, 0);
        if (user_record && sqlite3_column_bytes(st, 1) > 0)
            *user_record = col_buf(st, 1);
    }
    sqlite3_finalize(st);
    g_free(name);
    return found ? 1 : 0;
}

static int s_sub_devices(signal_int_list **sessions, const char *name,
                         size_t name_len, void *ud)
{
    char *n = g_strndup(name, name_len);
    sqlite3_stmt *st = q("SELECT device FROM sessions WHERE account=?1 AND name=?2");
    signal_int_list *l = signal_int_list_alloc();
    int count = 0;
    (void)ud;
    sqlite3_bind_text(st, 2, n, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW) {
        signal_int_list_push_back(l, sqlite3_column_int(st, 0));
        count++;
    }
    sqlite3_finalize(st);
    g_free(n);
    *sessions = l;
    return count;
}

static int s_store(const signal_protocol_address *a, uint8_t *record,
                   size_t len, uint8_t *user_record, size_t ulen, void *ud)
{
    char *name = addr_name(a);
    sqlite3_stmt *st = q("INSERT OR REPLACE INTO sessions(account,name,device,"
                         "record,user_record) VALUES(?1,?2,?3,?4,?5)");
    (void)ud;
    sqlite3_bind_text(st, 2, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, a->device_id);
    sqlite3_bind_blob(st, 4, record, (int)len, SQLITE_TRANSIENT);
    if (user_record)
        sqlite3_bind_blob(st, 5, user_record, (int)ulen, SQLITE_TRANSIENT);
    g_free(name);
    return step_done(st);
}

static int s_contains(const signal_protocol_address *a, void *ud)
{
    char *name = addr_name(a);
    sqlite3_stmt *st = q("SELECT 1 FROM sessions WHERE account=?1 AND name=?2 "
                         "AND device=?3");
    int r;
    (void)ud;
    sqlite3_bind_text(st, 2, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, a->device_id);
    r = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    g_free(name);
    return r;
}

static int s_delete(const signal_protocol_address *a, void *ud)
{
    char *name = addr_name(a);
    sqlite3_stmt *st = q("DELETE FROM sessions WHERE account=?1 AND name=?2 "
                         "AND device=?3");
    (void)ud;
    sqlite3_bind_text(st, 2, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, a->device_id);
    sqlite3_step(st);
    sqlite3_finalize(st);
    g_free(name);
    return sqlite3_changes(O.db) > 0;
}

static int s_delete_all(const char *name, size_t name_len, void *ud)
{
    char *n = g_strndup(name, name_len);
    sqlite3_stmt *st = q("DELETE FROM sessions WHERE account=?1 AND name=?2");
    (void)ud;
    sqlite3_bind_text(st, 2, n, -1, SQLITE_TRANSIENT);
    sqlite3_step(st);
    sqlite3_finalize(st);
    g_free(n);
    return sqlite3_changes(O.db);
}

/* --- prekeys y prekey firmada (misma forma, distinta tabla) --- */

static int k_load(const char *table, signal_buffer **record, uint32_t id)
{
    char *sql = g_strdup_printf("SELECT record FROM %s WHERE account=?1 AND id=?2", table);
    sqlite3_stmt *st = q(sql);
    int r = SG_ERR_INVALID_KEY_ID;
    sqlite3_bind_int64(st, 2, id);
    if (sqlite3_step(st) == SQLITE_ROW) {
        *record = col_buf(st, 0);
        r = SG_SUCCESS;
    }
    sqlite3_finalize(st);
    g_free(sql);
    return r;
}

static int k_store(const char *table, uint32_t id, uint8_t *rec, size_t len)
{
    char *sql = g_strdup_printf("INSERT OR REPLACE INTO %s(account,id,record) "
                                "VALUES(?1,?2,?3)", table);
    sqlite3_stmt *st = q(sql);
    sqlite3_bind_int64(st, 2, id);
    sqlite3_bind_blob(st, 3, rec, (int)len, SQLITE_TRANSIENT);
    g_free(sql);
    return step_done(st);
}

static int k_contains(const char *table, uint32_t id)
{
    char *sql = g_strdup_printf("SELECT 1 FROM %s WHERE account=?1 AND id=?2", table);
    sqlite3_stmt *st = q(sql);
    int r;
    sqlite3_bind_int64(st, 2, id);
    r = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    g_free(sql);
    return r;
}

static int k_remove(const char *table, uint32_t id)
{
    char *sql = g_strdup_printf("DELETE FROM %s WHERE account=?1 AND id=?2", table);
    sqlite3_stmt *st = q(sql);
    sqlite3_bind_int64(st, 2, id);
    g_free(sql);
    return step_done(st);
}

static int pk_load(signal_buffer **r, uint32_t id, void *ud)          { (void)ud; return k_load("prekeys", r, id); }
static int pk_store(uint32_t id, uint8_t *r, size_t l, void *ud)      { (void)ud; return k_store("prekeys", id, r, l); }
static int pk_contains(uint32_t id, void *ud)                         { (void)ud; return k_contains("prekeys", id); }
static int pk_remove(uint32_t id, void *ud)                           { (void)ud; return k_remove("prekeys", id); }
static int spk_load(signal_buffer **r, uint32_t id, void *ud)         { (void)ud; return k_load("signed_prekeys", r, id); }
static int spk_store(uint32_t id, uint8_t *r, size_t l, void *ud)     { (void)ud; return k_store("signed_prekeys", id, r, l); }
static int spk_contains(uint32_t id, void *ud)                        { (void)ud; return k_contains("signed_prekeys", id); }
static int spk_remove(uint32_t id, void *ud)                          { (void)ud; return k_remove("signed_prekeys", id); }

/* --- identidad propia y ajenas --- */

static int i_pair(signal_buffer **pub, signal_buffer **priv, void *ud)
{
    (void)ud;
    *pub = signal_buffer_copy(O.ik_pub);
    *priv = signal_buffer_copy(O.ik_priv);
    return 0;
}

static int i_regid(void *ud, uint32_t *id)
{
    (void)ud;
    *id = O.device;
    return 0;
}

static int i_save(const signal_protocol_address *a, uint8_t *key, size_t len,
                  void *ud)
{
    char *name = addr_name(a);
    sqlite3_stmt *st;
    (void)ud;
    if (!key) {
        st = q("DELETE FROM identities WHERE account=?1 AND name=?2 AND device=?3");
        sqlite3_bind_text(st, 2, name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(st, 3, a->device_id);
    } else {
        GBytes *old = NULL;
        int trust = omemo_trust_get(name, a->device_id, &old);
        gboolean same = old && g_bytes_get_size(old) == len &&
                        !memcmp(g_bytes_get_data(old, NULL), key, len);
        if (old)
            g_bytes_unref(old);
        if (same) {
            g_free(name);
            return 0;
        }
        /* nuevo dispositivo: a ciegas, salvo que el contacto ya tenga uno
           verificado (entonces hay que decidir) */
        trust = omemo_has_verified(name) ? OMEMO_UNDECIDED : OMEMO_BLIND;
        st = q("INSERT OR REPLACE INTO identities(account,name,device,key,trust)"
               " VALUES(?1,?2,?3,?4,?5)");
        sqlite3_bind_text(st, 2, name, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(st, 3, a->device_id);
        sqlite3_bind_blob(st, 4, key, (int)len, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 5, trust);
    }
    g_free(name);
    return step_done(st);
}

/* para la biblioteca, una identidad es válida si es la primera que vemos
   para ese dispositivo o la misma de siempre; si un dispositivo cambia de
   clave se rechaza (posible ataque). La confianza del usuario (a ciegas,
   verificada, no confiable) se aplica al elegir a quién cifrar. */
static int i_trusted(const signal_protocol_address *a, uint8_t *key,
                     size_t len, void *ud)
{
    char *name = addr_name(a);
    GBytes *old = NULL;
    int r;
    (void)ud;
    omemo_trust_get(name, a->device_id, &old);
    r = !old || (g_bytes_get_size(old) == len &&
                 !memcmp(g_bytes_get_data(old, NULL), key, len));
    if (old)
        g_bytes_unref(old);
    g_free(name);
    return r;
}

/* ------------------------------------------------------------------ */

static gboolean load_identity(void)
{
    sqlite3_stmt *st = q("SELECT device, pub, priv FROM own WHERE account=?1");
    gboolean ok = FALSE;
    if (sqlite3_step(st) == SQLITE_ROW) {
        O.device = (uint32_t)sqlite3_column_int64(st, 0);
        O.ik_pub = col_buf(st, 1);
        O.ik_priv = col_buf(st, 2);
        ok = TRUE;
    }
    sqlite3_finalize(st);
    return ok;
}

static void gen_prekeys(uint32_t start, unsigned count)
{
    signal_protocol_key_helper_pre_key_list_node *head = NULL, *n;
    if (signal_protocol_key_helper_generate_pre_keys(&head, start, count, O.ctx) != 0)
        return;
    sqlite3_exec(O.db, "BEGIN", NULL, NULL, NULL);
    for (n = head; n; n = signal_protocol_key_helper_key_list_next(n)) {
        session_pre_key *pk = signal_protocol_key_helper_key_list_element(n);
        signal_buffer *b = NULL;
        if (session_pre_key_serialize(&b, pk) == 0) {
            k_store("prekeys", session_pre_key_get_id(pk), signal_buffer_data(b),
                    signal_buffer_len(b));
            signal_buffer_free(b);
        }
    }
    sqlite3_exec(O.db, "COMMIT", NULL, NULL, NULL);
    signal_protocol_key_helper_key_list_free(head);
}

static gboolean create_identity(void)
{
    ratchet_identity_key_pair *ikp = NULL;
    session_signed_pre_key *spk = NULL;
    signal_buffer *pub = NULL, *priv = NULL, *b = NULL;
    sqlite3_stmt *st;
    uint32_t dev = 0;

    if (signal_protocol_key_helper_generate_identity_key_pair(&ikp, O.ctx) != 0)
        return FALSE;
    /* id de dispositivo: 31 bits, distinto de 0 */
    while (!dev) {
        RAND_bytes((unsigned char *)&dev, sizeof dev);
        dev &= 0x7fffffff;
    }
    ec_public_key_serialize(&pub, ratchet_identity_key_pair_get_public(ikp));
    ec_private_key_serialize(&priv, ratchet_identity_key_pair_get_private(ikp));
    st = q("INSERT INTO own(account,device,pub,priv) VALUES(?1,?2,?3,?4)");
    sqlite3_bind_int64(st, 2, dev);
    sqlite3_bind_blob(st, 3, signal_buffer_data(pub), (int)signal_buffer_len(pub), SQLITE_TRANSIENT);
    sqlite3_bind_blob(st, 4, signal_buffer_data(priv), (int)signal_buffer_len(priv), SQLITE_TRANSIENT);
    step_done(st);
    signal_buffer_free(pub);
    signal_buffer_bzero_free(priv);

    if (signal_protocol_key_helper_generate_signed_pre_key(&spk, ikp, 1,
            (uint64_t)(g_get_real_time() / 1000), O.ctx) == 0 &&
        session_signed_pre_key_serialize(&b, spk) == 0) {
        k_store("signed_prekeys", 1, signal_buffer_data(b), signal_buffer_len(b));
        signal_buffer_free(b);
    }
    SIGNAL_UNREF(spk);
    SIGNAL_UNREF(ikp);
    gen_prekeys(1, OMEMO_PREKEYS);
    return load_identity();
}

gboolean omemo_store_open(const char *account)
{
    char *dir, *path;
    signal_crypto_provider cp = {
        c_random, c_hmac_init, c_hmac_update, c_hmac_final, c_hmac_cleanup,
        c_sha512_init, c_sha512_update, c_sha512_final, c_sha512_cleanup,
        c_encrypt, c_decrypt, NULL
    };
    signal_protocol_session_store ss = {
        s_load, s_sub_devices, s_store, s_contains, s_delete, s_delete_all,
        NULL, NULL
    };
    signal_protocol_pre_key_store ps = {
        pk_load, pk_store, pk_contains, pk_remove, NULL, NULL
    };
    signal_protocol_signed_pre_key_store sps = {
        spk_load, spk_store, spk_contains, spk_remove, NULL, NULL
    };
    signal_protocol_identity_key_store is = {
        i_pair, i_regid, i_save, i_trusted, NULL, NULL
    };

    if (O.db && !g_strcmp0(O.account, account))
        return TRUE;
    omemo_store_close();
    if (!account)
        return FALSE;
    dir = g_build_filename(g_get_user_data_dir(), "rhinochat", NULL);
    g_mkdir_with_parents(dir, 0700);
    path = g_build_filename(dir, "omemo.db", NULL);
    if (sqlite3_open(path, &O.db) != SQLITE_OK) {
        g_warning("omemo: no se pudo abrir %s", path);
        g_free(dir); g_free(path);
        omemo_store_close();
        return FALSE;
    }
    g_chmod(path, 0600);   /* las claves privadas sólo para el usuario */
    g_free(dir);
    g_free(path);
    sqlite3_exec(O.db,
        "PRAGMA journal_mode=WAL;"
        "PRAGMA cache_size=-512;"   /* 512 KB de caché (por defecto 2 MB) */
        "CREATE TABLE IF NOT EXISTS own(account TEXT PRIMARY KEY, device INTEGER,"
        "  pub BLOB, priv BLOB);"
        "CREATE TABLE IF NOT EXISTS prekeys(account TEXT, id INTEGER, record BLOB,"
        "  PRIMARY KEY(account,id));"
        "CREATE TABLE IF NOT EXISTS signed_prekeys(account TEXT, id INTEGER,"
        "  record BLOB, PRIMARY KEY(account,id));"
        "CREATE TABLE IF NOT EXISTS sessions(account TEXT, name TEXT, device INTEGER,"
        "  record BLOB, user_record BLOB, PRIMARY KEY(account,name,device));"
        "CREATE TABLE IF NOT EXISTS identities(account TEXT, name TEXT,"
        "  device INTEGER, key BLOB, trust INTEGER NOT NULL DEFAULT 1,"
        "  PRIMARY KEY(account,name,device));"
        "CREATE TABLE IF NOT EXISTS devices(account TEXT, jid TEXT, device INTEGER,"
        "  active INTEGER NOT NULL DEFAULT 1, PRIMARY KEY(account,jid,device));",
        NULL, NULL, NULL);
    O.account = g_strdup(account);

    signal_context_create(&O.ctx, NULL);
    signal_context_set_crypto_provider(O.ctx, &cp);
    if (!load_identity() && !create_identity()) {
        g_warning("omemo: no se pudieron generar las claves");
        omemo_store_close();
        return FALSE;
    }
    signal_protocol_store_context_create(&O.sctx, O.ctx);
    signal_protocol_store_context_set_session_store(O.sctx, &ss);
    signal_protocol_store_context_set_pre_key_store(O.sctx, &ps);
    signal_protocol_store_context_set_signed_pre_key_store(O.sctx, &sps);
    signal_protocol_store_context_set_identity_key_store(O.sctx, &is);
    return TRUE;
}

void omemo_store_close(void)
{
    if (O.sctx)
        signal_protocol_store_context_destroy(O.sctx);
    if (O.ctx)
        signal_context_destroy(O.ctx);
    if (O.db)
        sqlite3_close(O.db);
    signal_buffer_free(O.ik_pub);
    signal_buffer_bzero_free(O.ik_priv);
    g_free(O.account);
    memset(&O, 0, sizeof O);
}

gboolean omemo_store_ready(void) { return O.sctx != NULL; }
signal_context *omemo_ctx(void) { return O.ctx; }
signal_protocol_store_context *omemo_sctx(void) { return O.sctx; }
uint32_t omemo_own_device(void) { return O.device; }

/* ------------------------------------------------------------------ */
/* bundle                                                              */

static GBytes *pub_bytes(ec_public_key *k)
{
    signal_buffer *b = NULL;
    GBytes *r;
    if (ec_public_key_serialize(&b, k) != 0)
        return NULL;
    r = g_bytes_new(signal_buffer_data(b), signal_buffer_len(b));
    signal_buffer_free(b);
    return r;
}

OmemoBundle *omemo_bundle_export(void)
{
    OmemoBundle *b;
    signal_buffer *rec = NULL;
    session_signed_pre_key *spk = NULL;
    sqlite3_stmt *st;
    ec_public_key *ik = NULL;

    if (!O.sctx)
        return NULL;
    st = q("SELECT id, record FROM signed_prekeys WHERE account=?1 "
           "ORDER BY id DESC LIMIT 1");
    if (sqlite3_step(st) == SQLITE_ROW) {
        rec = col_buf(st, 1);
        session_signed_pre_key_deserialize(&spk, signal_buffer_data(rec),
                                           signal_buffer_len(rec), O.ctx);
        signal_buffer_free(rec);
    }
    sqlite3_finalize(st);
    if (!spk)
        return NULL;
    b = g_new0(OmemoBundle, 1);
    b->spk_id = session_signed_pre_key_get_id(spk);
    b->spk = pub_bytes(ec_key_pair_get_public(session_signed_pre_key_get_key_pair(spk)));
    b->spk_sig = g_bytes_new(session_signed_pre_key_get_signature(spk),
                             session_signed_pre_key_get_signature_len(spk));
    SIGNAL_UNREF(spk);
    if (curve_decode_point(&ik, signal_buffer_data(O.ik_pub),
                           signal_buffer_len(O.ik_pub), O.ctx) == 0) {
        b->ik = pub_bytes(ik);
        SIGNAL_UNREF(ik);
    }
    b->pk_ids = g_array_new(FALSE, FALSE, sizeof(uint32_t));
    b->pks = g_ptr_array_new_with_free_func((GDestroyNotify)g_bytes_unref);
    st = q("SELECT id, record FROM prekeys WHERE account=?1 ORDER BY id");
    while (sqlite3_step(st) == SQLITE_ROW) {
        session_pre_key *pk = NULL;
        const void *d = sqlite3_column_blob(st, 1);
        if (session_pre_key_deserialize(&pk, d, (size_t)sqlite3_column_bytes(st, 1),
                                        O.ctx) == 0) {
            uint32_t id = session_pre_key_get_id(pk);
            GBytes *pb = pub_bytes(ec_key_pair_get_public(session_pre_key_get_key_pair(pk)));
            if (pb) {
                g_array_append_val(b->pk_ids, id);
                g_ptr_array_add(b->pks, pb);
            }
            SIGNAL_UNREF(pk);
        }
    }
    sqlite3_finalize(st);
    return b;
}

void omemo_bundle_free(OmemoBundle *b)
{
    if (!b)
        return;
    if (b->spk) g_bytes_unref(b->spk);
    if (b->spk_sig) g_bytes_unref(b->spk_sig);
    if (b->ik) g_bytes_unref(b->ik);
    g_array_free(b->pk_ids, TRUE);
    g_ptr_array_free(b->pks, TRUE);
    g_free(b);
}

gboolean omemo_refill_prekeys(void)
{
    sqlite3_stmt *st;
    int count = 0;
    gint64 max = 0;
    if (!O.db)
        return FALSE;
    st = q("SELECT COUNT(*), IFNULL(MAX(id),0) FROM prekeys WHERE account=?1");
    if (sqlite3_step(st) == SQLITE_ROW) {
        count = sqlite3_column_int(st, 0);
        max = sqlite3_column_int64(st, 1);
    }
    sqlite3_finalize(st);
    if (count >= OMEMO_PREKEYS)
        return FALSE;
    /* ids nuevos, nunca reutilizados (por si alguien guardó el bundle viejo) */
    gen_prekeys((uint32_t)(max % 0xFFFFF0) + 1, OMEMO_PREKEYS - count);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* huellas                                                             */

char *omemo_fingerprint(const guint8 *key, gsize len)
{
    GString *s = g_string_new(NULL);
    gsize i;
    /* sin el byte de tipo 0x05, como muestra Conversations */
    if (len == 33 && key[0] == 0x05) {
        key++;
        len--;
    }
    for (i = 0; i < len; i++) {
        if (i && i % 4 == 0)
            g_string_append_c(s, ' ');
        g_string_append_printf(s, "%02x", key[i]);
    }
    return g_string_free(s, FALSE);
}

char *omemo_own_fingerprint(void)
{
    return O.ik_pub ? omemo_fingerprint(signal_buffer_data(O.ik_pub),
                                        signal_buffer_len(O.ik_pub))
                    : NULL;
}

/* ------------------------------------------------------------------ */
/* dispositivos y confianza                                            */

void omemo_devices_set(const char *jid, const uint32_t *ids, guint n)
{
    sqlite3_stmt *st;
    guint i;
    if (!O.db)
        return;
    sqlite3_exec(O.db, "BEGIN", NULL, NULL, NULL);
    st = q("UPDATE devices SET active=0 WHERE account=?1 AND jid=?2");
    sqlite3_bind_text(st, 2, jid, -1, SQLITE_TRANSIENT);
    step_done(st);
    for (i = 0; i < n; i++) {
        st = q("INSERT OR REPLACE INTO devices(account,jid,device,active) "
               "VALUES(?1,?2,?3,1)");
        sqlite3_bind_text(st, 2, jid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int64(st, 3, ids[i]);
        step_done(st);
    }
    sqlite3_exec(O.db, "COMMIT", NULL, NULL, NULL);
}

GArray *omemo_devices_get(const char *jid)
{
    GArray *a = g_array_new(FALSE, FALSE, sizeof(uint32_t));
    sqlite3_stmt *st;
    if (!O.db)
        return a;
    st = q("SELECT device FROM devices WHERE account=?1 AND jid=?2 AND active=1");
    sqlite3_bind_text(st, 2, jid, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW) {
        uint32_t d = (uint32_t)sqlite3_column_int64(st, 0);
        g_array_append_val(a, d);
    }
    sqlite3_finalize(st);
    return a;
}

gboolean omemo_devices_known(const char *jid)
{
    sqlite3_stmt *st;
    gboolean r;
    if (!O.db)
        return FALSE;
    st = q("SELECT 1 FROM devices WHERE account=?1 AND jid=?2 LIMIT 1");
    sqlite3_bind_text(st, 2, jid, -1, SQLITE_TRANSIENT);
    r = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    return r;
}

int omemo_trust_get(const char *jid, uint32_t dev, GBytes **key)
{
    sqlite3_stmt *st;
    int t = OMEMO_UNDECIDED;
    if (key)
        *key = NULL;
    if (!O.db)
        return t;
    st = q("SELECT trust, key FROM identities WHERE account=?1 AND name=?2 "
           "AND device=?3");
    sqlite3_bind_text(st, 2, jid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, dev);
    if (sqlite3_step(st) == SQLITE_ROW) {
        t = sqlite3_column_int(st, 0);
        if (key)
            *key = g_bytes_new(sqlite3_column_blob(st, 1),
                               (gsize)sqlite3_column_bytes(st, 1));
    }
    sqlite3_finalize(st);
    return t;
}

void omemo_trust_set(const char *jid, uint32_t dev, int trust)
{
    sqlite3_stmt *st;
    if (!O.db)
        return;
    st = q("UPDATE identities SET trust=?4 WHERE account=?1 AND name=?2 AND device=?3");
    sqlite3_bind_text(st, 2, jid, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, dev);
    sqlite3_bind_int(st, 4, trust);
    step_done(st);
}

gboolean omemo_has_verified(const char *jid)
{
    sqlite3_stmt *st;
    gboolean r;
    if (!O.db)
        return FALSE;
    st = q("SELECT 1 FROM identities WHERE account=?1 AND name=?2 AND trust=2 LIMIT 1");
    sqlite3_bind_text(st, 2, jid, -1, SQLITE_TRANSIENT);
    r = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    return r;
}

void omemo_foreach_device(const char *jid, OmemoDevFn fn, gpointer ud)
{
    sqlite3_stmt *st;
    if (!O.db)
        return;
    /* dispositivos de la lista y los que conocemos sólo por identidad */
    st = q("SELECT d, MAX(a), (SELECT trust FROM identities i WHERE i.account=?1"
           "  AND i.name=?2 AND i.device=d),"
           " (SELECT key FROM identities i WHERE i.account=?1 AND i.name=?2"
           "  AND i.device=d) FROM ("
           "  SELECT device AS d, active AS a FROM devices WHERE account=?1 AND jid=?2"
           "  UNION ALL SELECT device, 0 FROM identities WHERE account=?1 AND name=?2)"
           " GROUP BY d ORDER BY 2 DESC, d");
    sqlite3_bind_text(st, 2, jid, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW) {
        uint32_t d = (uint32_t)sqlite3_column_int64(st, 0);
        GBytes *k = sqlite3_column_type(st, 3) == SQLITE_NULL ? NULL
            : g_bytes_new(sqlite3_column_blob(st, 3), (gsize)sqlite3_column_bytes(st, 3));
        int t = sqlite3_column_type(st, 2) == SQLITE_NULL ? OMEMO_UNDECIDED
                                                         : sqlite3_column_int(st, 2);
        if (!(d == O.device && !g_strcmp0(jid, O.account)))
            fn(d, sqlite3_column_int(st, 1) != 0, t, k, ud);
        if (k)
            g_bytes_unref(k);
    }
    sqlite3_finalize(st);
}

gboolean omemo_has_session(const char *jid, uint32_t dev)
{
    signal_protocol_address a = { jid, strlen(jid), (int32_t)dev };
    return O.sctx && signal_protocol_session_contains_session(O.sctx, &a) == 1;
}

void omemo_delete_session(const char *jid, uint32_t dev)
{
    signal_protocol_address a = { jid, strlen(jid), (int32_t)dev };
    if (O.sctx)
        signal_protocol_session_delete_session(O.sctx, &a);
}
