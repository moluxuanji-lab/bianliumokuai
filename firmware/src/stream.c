/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/sys/byteorder.h>
#include <comm/stream.h>

void comm_stream_init(struct comm_stream *s)
{
	memset(s, 0, sizeof(*s));
}

void comm_stream_reset(struct comm_stream *s)
{
	s->used = 0U;
}

void comm_stream_expire(struct comm_stream *s, int64_t now_ms)
{
	if (s->used != 0U && now_ms - s->started_ms >= COMM_STREAM_TIMEOUT_MS) {
		s->timeouts++;
		comm_stream_reset(s);
	}
}

static void discard_byte(struct comm_stream *s)
{
	s->used--;
	memmove(s->bytes, s->bytes + 1, s->used);
}

int comm_stream_feed(struct comm_stream *s, const uint8_t *bytes, size_t length,
		     int64_t now_ms, comm_stream_emit_t emit, void *user)
{
	if (s == NULL || (bytes == NULL && length != 0U) || emit == NULL) {
		return -EINVAL;
	}
	comm_stream_expire(s, now_ms);
	for (size_t i = 0U; i < length; i++) {
		if (s->used == 0U) {
			s->started_ms = now_ms;
		}
		s->bytes[s->used++] = bytes[i];
		while (s->used >= COMM_HEADER_SIZE) {
			const uint8_t *b = s->bytes;
			size_t payload = sys_get_be16(b + 7);
			size_t expected = COMM_HEADER_SIZE + payload;
			struct comm_message message;

			if (b[0] != COMM_PROTOCOL_VERSION || (b[1] & ~COMM_FLAG_ACK_REQUEST) ||
			    sys_get_be16(b + 4) != 0U || b[6] != 1U ||
			    payload > COMM_MAX_PAYLOAD) {
				s->invalid++;
				discard_byte(s);
				continue;
			}
			if (s->used < expected) {
				break;
			}
			int err = comm_message_decode(b, expected, &message);

			if (err != 0) {
				if (err == -EBADMSG) {
					s->crc_errors++;
				} else {
					s->invalid++;
				}
				discard_byte(s);
				continue;
			}
			if (emit(&message, user) == 0) {
				s->messages++;
			} else {
				s->rejected++;
			}
			s->used -= expected;
			memmove(s->bytes, s->bytes + expected, s->used);
		}
	}
	return 0;
}
