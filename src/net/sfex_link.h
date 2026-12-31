/* sfex2p-port: a UDP port between two PCs. It is shared by the introduction (who is who and where the match starts from)
 * and GekkoNet, so a single port is enough. */
#ifndef SFEX_LINK_H
#define SFEX_LINK_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { SFEX_LINK_TEXT = 256 };

/* peer: "ip" or "ip:port"; NULL = wait for someone to arrive. id: what has to be the same on both (game, disc, options). 0
 * = not possible; the reason stays in sfex_link_error. */
int  sfex_link_open(const char* peer, uint16_t port, const char* id);
struct NETLINE;
/* The port and the key the room left (room/room.h). */
void sfex_link_take(const struct NETLINE* line, const char* id);
/* The match ended: the port goes back to the room. 0 = there is none. */
int  sfex_link_give(struct NETLINE* line);
/* The rival is no longer in the match: 1 = went back to the room, 2 = left it too; 0 = still there. */
int  sfex_link_called(void);
unsigned sfex_link_quiet(void);         /* ms without hearing from them */
void sfex_link_close(void);
const char* sfex_link_error(void);

/* Once per frame while connecting. 1 = there is a rival and it is compatible; -1 = not possible. */
int  sfex_link_poll(void);

/* The host sends a block; the guest receives it. 1 = it arrived whole. */
void sfex_link_send(const uint8_t* data, size_t len);
int  sfex_link_sent(void);
int  sfex_link_received(uint8_t** data, size_t* len);   /* the block belongs to whoever asks for it (free) */
int  sfex_link_percent(void);
int  sfex_link_ping(void);              /* ms for a round trip, the middle one; -1 = no data */

/* For GekkoNet: struct GekkoNetAdapter*, and the rival's address. */
void* sfex_link_adapter(void);
const char* sfex_link_peer(void);

#ifdef __cplusplus
}
#endif
#endif
