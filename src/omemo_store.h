/*
 * RhinoChat - omemo_store.h: claves y sesiones de OMEMO (XEP-0384, la
 * versión "eu.siacs.conversations.axolotl" que usan Conversations, Dino,
 * Gajim y Profanity). Todo se guarda en ~/.local/share/rhinochat/omemo.db.
 */
#ifndef RHINO_OMEMO_STORE_H
#define RHINO_OMEMO_STORE_H

#include <glib.h>
#include <signal_protocol.h>

/* confianza en un dispositivo ajeno */
enum {
    OMEMO_UNTRUSTED = -1,  /* el usuario dijo que no: no se le cifra */
    OMEMO_UNDECIDED = 0,   /* nuevo, y el contacto ya tiene uno verificado */
    OMEMO_BLIND     = 1,   /* confiado a ciegas (hasta verificar) */
    OMEMO_VERIFIED  = 2    /* el usuario comparó la huella */
};

#define OMEMO_PREKEYS 100

/* abre (o crea) las claves de la cuenta; la primera vez genera la
   identidad, la clave firmada y 100 prekeys */
gboolean omemo_store_open(const char *account);
void omemo_store_close(void);
gboolean omemo_store_ready(void);

signal_context *omemo_ctx(void);
signal_protocol_store_context *omemo_sctx(void);
uint32_t omemo_own_device(void);

/* datos para publicar el bundle: claves públicas ya serializadas
   (33 bytes con el prefijo 0x05). Se liberan con omemo_bundle_free. */
typedef struct {
    uint32_t spk_id;
    GBytes *spk, *spk_sig, *ik;
    GArray *pk_ids;        /* uint32_t */
    GPtrArray *pks;        /* GBytes* */
} OmemoBundle;
OmemoBundle *omemo_bundle_export(void);
void omemo_bundle_free(OmemoBundle *b);
/* repone prekeys usadas; TRUE si hubo que generar (hay que republicar) */
gboolean omemo_refill_prekeys(void);

/* huellas: 64 dígitos hexadecimales en grupos de 8 */
char *omemo_fingerprint(const guint8 *key, gsize len);
char *omemo_own_fingerprint(void);

/* lista de dispositivos de una dirección (la propia incluida) */
void omemo_devices_set(const char *jid, const uint32_t *ids, guint n);
GArray *omemo_devices_get(const char *jid);           /* activos */
gboolean omemo_devices_known(const char *jid);

/* identidad y confianza de un dispositivo; key: NULL si no se conoce */
int omemo_trust_get(const char *jid, uint32_t dev, GBytes **key);
void omemo_trust_set(const char *jid, uint32_t dev, int trust);
gboolean omemo_has_verified(const char *jid);
/* para la ventana de huellas */
typedef void (*OmemoDevFn)(uint32_t dev, gboolean active, int trust,
                           GBytes *key, gpointer ud);
void omemo_foreach_device(const char *jid, OmemoDevFn fn, gpointer ud);

gboolean omemo_has_session(const char *jid, uint32_t dev);
void omemo_delete_session(const char *jid, uint32_t dev);

#endif
