/*
 * RhinoChat - core_multi.c: varias cuentas conectadas a la vez.
 *
 * El núcleo se escribió para una sola cuenta: cada módulo guarda su
 * estado en una variable global (C en core.c, M en core_mam.c, OM, U, O,
 * la lista de bloqueados…). En vez de pasar un puntero por todo el
 * código, cada módulo registra acá su variable ("slot") y la cuenta
 * activa es la que tiene su estado en esas variables. Para trabajar con
 * otra cuenta se guarda el estado de la activa en su copia y se trae el
 * de la otra: son unos cientos de bytes, así que cambiar es barato.
 *
 * libstrophe sólo llama a nuestros manejadores dentro de xmpp_run_once(),
 * que corre en el "tick" de cada cuenta; los timers del núcleo se crean
 * con core_timeout_add & cía., que recuerdan la cuenta. Así cada
 * manejador corre con su cuenta activa. La API pública (core_api.c)
 * activa la cuenta que corresponde y después vuelve a la anterior, así
 * que la UI puede llamarla también desde un callback de otra cuenta.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#define CORE_MULTI_IMPL
#include <string.h>
#include "core_priv.h"

#define MAX_SLOTS 12

typedef struct {
    void *ptr;
    gsize size;
} Slot;

typedef struct {
    char *jid;          /* cuenta configurada (bare); NULL = libre */
    gpointer saved[MAX_SLOTS];
} Account;

static struct {
    Slot slots[MAX_SLOTS];
    int nslots;
    GPtrArray *accts;       /* Account* (los índices no cambian) */
    int cur;                /* cuyo estado está en las globales */
    int sel;                /* la elegida en la UI para lo que no tiene dirección */
    GHashTable *bind;       /* jid -> índice + 1 */
    CoreCallbacks cb;
    gboolean debug;
} X;

void core_state_slot(void *ptr, gsize size)
{
    g_return_if_fail(X.nslots < MAX_SLOTS);
    X.slots[X.nslots].ptr = ptr;
    X.slots[X.nslots].size = size;
    X.nslots++;
}

static Account *acct(int i)
{
    return X.accts && i >= 0 && i < (int)X.accts->len ? X.accts->pdata[i] : NULL;
}

/* cambiar la cuenta cuyo estado está en las variables globales */
static void switch_to(int i)
{
    Account *from, *to;
    int k;
    if (i == X.cur || !(to = acct(i)))
        return;
    from = acct(X.cur);
    for (k = 0; k < X.nslots; k++) {
        if (from)
            memcpy(from->saved[k], X.slots[k].ptr, X.slots[k].size);
        memcpy(X.slots[k].ptr, to->saved[k], X.slots[k].size);
    }
    X.cur = i;
}

CoreCtx *core_ctx_of(int i)
{
    Account *a = acct(i);
    if (!a)
        return NULL;
    return i == X.cur ? &C : (CoreCtx *)a->saved[0];
}

int core_account_enter(int i)
{
    int prev = X.cur;
    if (acct(i))
        switch_to(i);
    return prev;
}

void core_account_leave(int prev)
{
    switch_to(prev);
}

int core_account_current(void) { return X.cur; }
int core_account_selected(void) { return acct(X.sel) ? X.sel : 0; }
void core_account_select(int i) { if (acct(i)) X.sel = i; }
int core_account_count(void) { return X.accts ? (int)X.accts->len : 0; }

const char *core_account_jid(int i)
{
    Account *a = acct(i);
    return a ? a->jid : NULL;
}

void core_account_set_jid(int i, const char *jid)
{
    Account *a = acct(i);
    if (!a)
        return;
    g_free(a->jid);
    a->jid = jid && *jid ? g_strdup(jid) : NULL;
}

CoreState core_account_state(int i)
{
    CoreCtx *c = core_ctx_of(i);
    return c ? c->state : CORE_DISCONNECTED;
}

gboolean core_account_auth_failed(int i)
{
    CoreCtx *c = core_ctx_of(i);
    return c ? c->auth_failed : FALSE;
}

/* ------------------------------------------------------------------ */
/* qué cuenta usar con una dirección                                    */

void core_account_bind(const char *jid, int i)
{
    char *b;
    if (!jid || !acct(i))
        return;
    b = bare_of(jid);
    g_hash_table_replace(X.bind, b, GINT_TO_POINTER(i + 1));
}

int core_account_lookup(const char *jid)
{
    char *b;
    int i, n = core_account_count(), r = -1;
    if (!jid || !X.bind)
        return -1;
    b = bare_of(jid);
    i = GPOINTER_TO_INT(g_hash_table_lookup(X.bind, b)) - 1;
    if (i >= 0 && acct(i) && acct(i)->jid)
        r = i;
    /* una sala o un contacto que alguna cuenta conoce */
    for (i = 0; r < 0 && i < n; i++) {
        CoreCtx *c = core_ctx_of(i);
        if (acct(i)->jid && c && ((c->rooms && g_hash_table_contains(c->rooms, b)) ||
                                  (c->subs && g_hash_table_contains(c->subs, b))))
            r = i;
    }
    /* la propia dirección de una cuenta (sus dispositivos, su perfil) */
    for (i = 0; r < 0 && i < n; i++)
        if (acct(i)->jid && !g_ascii_strcasecmp(acct(i)->jid, b))
            r = i;
    g_free(b);
    return r;
}

int core_account_bound(const char *jid)
{
    char *b;
    int i;
    if (!jid || !X.bind)
        return -1;
    b = bare_of(jid);
    i = GPOINTER_TO_INT(g_hash_table_lookup(X.bind, b)) - 1;
    g_free(b);
    return i >= 0 && acct(i) && acct(i)->jid ? i : -1;
}

int core_account_for(const char *jid)
{
    int r = core_account_lookup(jid);
    return r >= 0 ? r : core_account_selected();
}

CoreState core_state_for(const char *jid)
{
    return core_account_state(core_account_for(jid));
}

/* ------------------------------------------------------------------ */
/* timers que recuerdan su cuenta                                       */

typedef struct {
    GSourceFunc fn;
    gpointer data;
    int acct;
} Timer;

static gboolean timer_dispatch(gpointer p)
{
    Timer *t = p;
    int prev = core_account_enter(t->acct);
    gboolean r = t->fn(t->data);
    core_account_leave(prev);
    return r;
}

static Timer *timer_new(GSourceFunc fn, gpointer data)
{
    Timer *t = g_new(Timer, 1);
    t->fn = fn;
    t->data = data;
    t->acct = X.cur;
    return t;
}

guint core_timeout_add(guint ms, GSourceFunc fn, gpointer data)
{
    return g_timeout_add_full(G_PRIORITY_DEFAULT, ms, timer_dispatch,
                              timer_new(fn, data), g_free);
}

guint core_timeout_add_seconds(guint s, GSourceFunc fn, gpointer data)
{
    return g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, s, timer_dispatch,
                                      timer_new(fn, data), g_free);
}

guint core_idle_add(GSourceFunc fn, gpointer data)
{
    return g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, timer_dispatch,
                           timer_new(fn, data), g_free);
}

/* ------------------------------------------------------------------ */
/* alta y baja de cuentas                                              */

int core_account_add(const char *jid)
{
    Account *a = g_new0(Account, 1);
    int k, i;
    /* buscar un lugar libre (de una cuenta quitada) */
    for (i = 0; i < core_account_count(); i++)
        if (!acct(i)->jid && core_account_state(i) == CORE_DISCONNECTED) {
            g_free(a);
            core_account_set_jid(i, jid);
            return i;
        }
    for (k = 0; k < X.nslots; k++)
        a->saved[k] = g_malloc0(X.slots[k].size);
    g_ptr_array_add(X.accts, a);
    i = X.accts->len - 1;
    /* estado nuevo: guardar el de la activa, poner todo en cero e iniciar */
    {
        int prev = X.cur;
        Account *from = acct(prev);
        for (k = 0; k < X.nslots; k++) {
            if (from && prev != i)
                memcpy(from->saved[k], X.slots[k].ptr, X.slots[k].size);
            memset(X.slots[k].ptr, 0, X.slots[k].size);
        }
        X.cur = i;
        ci_init(&X.cb, X.debug);
        if (prev >= 0 && prev != i)
            switch_to(prev);
    }
    core_account_set_jid(i, jid);
    return i;
}

void core_account_remove(int i)
{
    int prev;
    GHashTableIter it;
    gpointer k, v;
    if (!acct(i))
        return;
    prev = core_account_enter(i);
    ci_disconnect();
    core_account_leave(prev);
    core_account_set_jid(i, NULL);
    g_hash_table_iter_init(&it, X.bind);
    while (g_hash_table_iter_next(&it, &k, &v))
        if (GPOINTER_TO_INT(v) == i + 1)
            g_hash_table_iter_remove(&it);
    if (X.sel == i)
        X.sel = 0;
}

gboolean core_account_connect(int i, const CoreAccount *acc, PresenceShow show,
                              const char *status)
{
    int prev;
    gboolean r;
    if (!acct(i))
        return FALSE;
    prev = core_account_enter(i);
    r = ci_connect(acc, show, status);
    core_account_leave(prev);
    if (r)
        core_account_set_jid(i, acc->jid);
    return r;
}

void core_account_disconnect(int i)
{
    int prev;
    if (!acct(i))
        return;
    prev = core_account_enter(i);
    ci_disconnect();
    core_account_leave(prev);
}

/* ------------------------------------------------------------------ */
/* la API sin dirección que afecta a todas las cuentas                  */

void core_init(const CoreCallbacks *cb, gboolean debug)
{
    memset(&X, 0, sizeof X);
    X.cb = *cb;
    X.debug = debug;
    X.cur = -1;
    X.accts = g_ptr_array_new();
    X.bind = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    core_register_state();          /* el primero: core_ctx_of usa saved[0] */
    mam_register_state();
    upload_register_state();
    block_register_state();
    omemo_register_state();
    omemo_store_register_state();
    xmpp_initialize();
    core_account_add(NULL);         /* siempre hay al menos una */
}

void core_shutdown(void)
{
    int i, k;
    for (i = 0; i < core_account_count(); i++) {
        switch_to(i);
        ci_shutdown();
    }
    for (i = 0; i < core_account_count(); i++) {
        Account *a = acct(i);
        for (k = 0; k < X.nslots; k++)
            g_free(a->saved[k]);
        g_free(a->jid);
        g_free(a);
    }
    g_ptr_array_free(X.accts, TRUE);
    g_hash_table_destroy(X.bind);
    memset(&X, 0, sizeof X);
    xmpp_shutdown();
}

void core_disconnect(void)
{
    int i;
    for (i = 0; i < core_account_count(); i++)
        core_account_disconnect(i);
}

/* conectada si alguna lo está; conectando si alguna intenta */
CoreState core_get_state(void)
{
    CoreState s = CORE_DISCONNECTED;
    int i;
    for (i = 0; i < core_account_count(); i++) {
        CoreState t = acct(i)->jid ? core_account_state(i) : CORE_DISCONNECTED;
        if (t == CORE_CONNECTED)
            return t;
        if (t == CORE_CONNECTING)
            s = t;
    }
    return s;
}

void core_check_connection(void)
{
    int i;
    for (i = 0; i < core_account_count(); i++) {
        int prev = core_account_enter(i);
        ci_check_connection();
        core_account_leave(prev);
    }
}

void core_set_presence(PresenceShow show, const char *status)
{
    int i;
    for (i = 0; i < core_account_count(); i++) {
        int prev;
        if (core_account_state(i) != CORE_CONNECTED)
            continue;
        prev = core_account_enter(i);
        ci_set_presence(show, status);
        core_account_leave(prev);
    }
}

void core_block_all(const char *jid, gboolean block)
{
    int i;
    for (i = 0; i < core_account_count(); i++) {
        int prev;
        if (core_account_state(i) != CORE_CONNECTED)
            continue;
        prev = core_account_enter(i);
        if (block)
            ci_block(jid);
        else if (ci_is_blocked(jid))
            ci_unblock(jid);
        core_account_leave(prev);
    }
}

/* bloqueados de todas las cuentas, sin repetir */
GList *core_blocked_list(void)
{
    GList *all = NULL, *l;
    GHashTable *seen = g_hash_table_new(g_str_hash, g_str_equal);
    int i;
    for (i = 0; i < core_account_count(); i++) {
        int prev = core_account_enter(i);
        GList *one = ci_blocked_list();
        core_account_leave(prev);
        for (l = one; l; l = l->next)
            if (g_hash_table_add(seen, l->data))
                all = g_list_prepend(all, l->data);
        g_list_free(one);
    }
    g_hash_table_destroy(seen);
    return g_list_sort(all, (GCompareFunc)g_strcmp0);
}
