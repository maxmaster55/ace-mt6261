#include "ace_resume.h"
#include <stddef.h>
#include <string.h>

void ace_resume_init(ace_resume_db_t *db) {
    memset(db, 0, sizeof(*db));
    db->magic = ACE_RESUME_MAGIC;
    db->volume = ACE_RESUME_VOL_UNSET;
}

/* Stamps become 1..n in their current order (equal stamps keep slot order),
 * clock = n: the LRU order survives, the counter restarts low. */
static void renormalise(ace_resume_db_t *db) {
    uint32_t rank[ACE_RESUME_SLOTS], n = 0;
    for (int i = 0; i < ACE_RESUME_SLOTS; i++) {
        rank[i] = 0;
        if (db->stamp[i] == 0) continue;
        n++;
        for (int k = 0; k < ACE_RESUME_SLOTS; k++) {
            if (db->stamp[k] != 0 &&
                (db->stamp[k] < db->stamp[i] || (db->stamp[k] == db->stamp[i] && k < i)))
                rank[i]++;
        }
    }
    for (int i = 0; i < ACE_RESUME_SLOTS; i++)
        if (db->stamp[i] != 0) db->stamp[i] = rank[i] + 1u;
    db->clock = n;
}

/* A file from disk may hold anything: drop positions no clip can have and
 * bring the clock back below the limit (or up to the newest stamp). */
static void sanitise(ace_resume_db_t *db) {
    uint32_t newest = 0;
    for (int i = 0; i < ACE_RESUME_SLOTS; i++) {
        if (db->stamp[i] != 0 && db->pos_ms[i] > ACE_RESUME_MAX_POS_MS) db->stamp[i] = 0;
        if (db->stamp[i] > newest) newest = db->stamp[i];
    }
    if (db->clock >= ACE_RESUME_CLOCK_LIMIT || newest > db->clock) renormalise(db);
}

void ace_resume_load(ace_resume_db_t *db, const void *bytes, uint32_t len) {
    if (len == sizeof(*db)) {
        memcpy(db, bytes, sizeof(*db));
        if (db->magic == ACE_RESUME_MAGIC) { sanitise(db); return; }
    } else if (len == offsetof(ace_resume_db_t, volume)) {
        memcpy(db, bytes, len);
        if (db->magic == ACE_RESUME_MAGIC_V1) {
            db->magic = ACE_RESUME_MAGIC;
            db->volume = ACE_RESUME_VOL_UNSET;
            sanitise(db);
            return;
        }
    }
    ace_resume_init(db);
}

uint32_t ace_resume_get_volume(const ace_resume_db_t *db, uint32_t dflt, uint32_t max) {
    return db->volume <= max ? db->volume : dflt;
}

static int find(const ace_resume_db_t *db, uint32_t hash) {
    for (int i = 0; i < ACE_RESUME_SLOTS; i++) {
        if (db->stamp[i] != 0 && db->hash[i] == hash) return i;
    }
    return -1;
}

uint32_t ace_resume_get(const ace_resume_db_t *db, uint32_t hash) {
    int i = find(db, hash);
    return i < 0 ? 0 : db->pos_ms[i];
}

void ace_resume_put(ace_resume_db_t *db, uint32_t hash, uint32_t pos_ms) {
    int i = find(db, hash);
    if (pos_ms == 0) {
        if (i >= 0) db->stamp[i] = 0;
        return;
    }
    if (i < 0) {
        /* empty slot first, else the oldest stamp */
        i = 0;
        for (int k = 0; k < ACE_RESUME_SLOTS; k++) {
            if (db->stamp[k] == 0) { i = k; break; }
            if (db->stamp[k] < db->stamp[i]) i = k;
        }
    }
    if (db->clock >= ACE_RESUME_CLOCK_LIMIT) renormalise(db);  /* ++clock never wraps to 0 (= empty) */
    db->hash[i] = hash;
    db->pos_ms[i] = pos_ms;
    db->stamp[i] = ++db->clock;
}

uint32_t ace_resume_start_ms(uint32_t stored_ms, uint32_t duration_ms) {
    if (stored_ms < 5000) return 0;
    if (duration_ms != 0 && (stored_ms >= duration_ms || duration_ms - stored_ms <= 5000)) return 0;
    return stored_ms - 2000;
}
