/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BIANLIU_COMM_STREAM_H_
#define BIANLIU_COMM_STREAM_H_
#include <comm/message.h>
#include <stdint.h>

#define COMM_STREAM_TIMEOUT_MS 200U
typedef int (*comm_stream_emit_t)(const struct comm_message *message, void *user);
struct comm_stream {
	uint8_t bytes[COMM_MAX_WIRE_SIZE];
	size_t used;
	int64_t started_ms;
	uint32_t messages, rejected, invalid, crc_errors, timeouts;
};
void comm_stream_init(struct comm_stream *stream);
/* Discard partial input, preserving counters. Single consumer only. */
void comm_stream_reset(struct comm_stream *stream);
void comm_stream_expire(struct comm_stream *stream, int64_t now_ms);
int comm_stream_feed(struct comm_stream *stream, const uint8_t *bytes, size_t length,
		     int64_t now_ms, comm_stream_emit_t emit, void *user);
#endif
