/* Updates of the nest-ha app from Home Assistant, over MQTT + HTTP (docs/updates.md).
 *
 * HA sends {"cmd":"update","version":..,"url":..,"sha256":..,"size":..} on
 * nest_ha/<node>/system/cmd. The app then:
 *   1. downloads url (plain HTTP, served by the integration) to <dir>/nest-ha.dl,
 *      a little per main-loop tick so the screen and MQTT keep running;
 *   2. checks the size and sha256, then runs a copy in <run dir> with --version, which
 *      must print "nest-ha <version>" (catches a wrong or broken build);
 *   3. keeps the running build as <dir>/nest-ha.prev, moves the new one to <dir>/nest-ha,
 *      writes <dir>/update-pending, and the app exits: monit (the only thing that starts
 *      it) runs nest-ha-boot start, which starts the new build. The app must not restart
 *      itself through nest-ha-boot: that raced with monit and ran two copies (0.4.0 -> 0.4.1).
 * The new build confirms itself (update_confirm) once it is connected to MQTT. If it
 * doesn't within a set time, or keeps dying, nest-ha-boot puts nest-ha.prev back and
 * leaves the reason in <dir>/update-result (reported by the next start). */
#ifndef NEST_HA_UPDATE_H
#define NEST_HA_UPDATE_H

#include <stddef.h>
#include <stdint.h>

#define UPDATE_MAX_SIZE (16L * 1024 * 1024)

typedef struct {
    char version[32];
    char url[256];
    char sha256[65];
    long size;
} update_req;

typedef enum {
    UPD_IDLE = 0,       /* nothing going on */
    UPD_DOWNLOADING,
    UPD_INSTALLING,     /* checking and staging the download */
    UPD_RESTART,        /* staged: the caller should exit now (monit starts the new build) */
    UPD_FAILED
} update_state;

/* dir: where the app lives (/media/data/nest-ha); run_dir: where it may be executed
 * (/media/scratch/nest-ha); fallback_host: used when the URL's host doesn't resolve
 * (the Nest can't resolve .local names; the MQTT broker is usually HA itself). */
void update_init(const char *dir, const char *run_dir, const char *fallback_host);

/* Parse and validate an update command. Returns 0, or -1 with a reason in err. */
int  update_parse(const char *js, size_t len, update_req *r, char *err, size_t errcap);

/* Start an update. Returns 0 if it started, -1 if it failed at once (see update_error). */
int  update_begin(const update_req *r);

/* Mark the update as failed without starting (bad command, not on a Nest, ...). */
void update_fail(const char *version, const char *why);

/* Do a little of the work. Returns 1 when the state or progress changed (publish it). */
int  update_service(void);

update_state update_get_state(void);
const char *update_state_name(update_state s);
int  update_progress(void);          /* 0..100 while downloading */
const char *update_error(void);      /* why the last update failed ("" if it didn't) */
const char *update_target(void);     /* version being installed ("" if none) */

/* After connecting to MQTT: a pending update is confirmed (it works). Writes
 * "installed <version>" to msg and returns 1; returns 0 if nothing was pending. */
int  update_confirm(char *msg, size_t cap);

/* Result of an update that nest-ha-boot rolled back, read and removed. Returns 1 if there
 * was one (text in out), else 0. */
int  update_take_result(char *out, size_t cap);

/* SHA-256 (FIPS 180-4), for the download check. */
typedef struct {
    uint32_t h[8];
    uint64_t len;
    unsigned char buf[64];
    size_t n;
} sha256_ctx;
void sha256_init(sha256_ctx *c);
void sha256_update(sha256_ctx *c, const void *data, size_t len);
void sha256_hex(sha256_ctx *c, char out[65]);   /* finishes c */

/* Split http://host[:port]/path. Returns 0 on success. */
int  update_parse_url(const char *url, char *host, size_t hcap, int *port, char *path, size_t pcap);

#endif
