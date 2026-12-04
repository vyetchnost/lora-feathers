/* meshtastic: reading packets on Meshtastic's default channels, whose key
 * is published (the one-byte "AQ==", expanded to a fixed 16-byte key).
 * Channel payloads are AES-128-CTR; the counter block is the packet id as
 * a 64-bit value, the sender's node number, then a block counter. Inside
 * is a `Data` protobuf: the port number (what kind of message) and its
 * payload. */
#ifndef MESHTASTIC_H
#define MESHTASTIC_H
#include <stdint.h>
#include <stddef.h>

/* The channel hash byte a default channel with this name carries. */
uint8_t mt_channel_hash(const char *name);

/* Decrypt (or encrypt: CTR is its own inverse) n bytes in place. */
void mt_crypt(uint8_t *p, uint8_t n, uint32_t id, uint32_t from);

/* Describe a decrypted payload. `brief` gets a few words for the screen
 * (at most brief_n - 1 characters), `detail` a key=value line for USB.
 * Returns the port number, or -1 if it doesn't parse as a Data message.
 * Positions are reported only as "position", without coordinates. For a
 * NODEINFO, *short_name gets the node's short name (up to 4 characters). */
int mt_describe(const uint8_t *p, uint8_t n, char *brief, size_t brief_n,
                char *detail, size_t detail_n, char short_name[5]);
#endif
