/* SPDX-License-Identifier: GPL-2.0 */
#ifndef KY50_AO_START_H
#define KY50_AO_START_H

/* One ACK per eight stereo frames at 48 kHz. All slots are numbered
 * from DMA start, including the zero-filled ones. */
#define AO_PERIOD_MS 20U
#define AO_BURST_FRAMES 8U
#define AO_ACKS_PER_PERIOD (48U * AO_PERIOD_MS / AO_BURST_FRAMES)
#define AO_AMP_SETTLE_MS 240U

/* Sample ACK after releasing SHUTDOWN. Round up so a partial period
 * never counts towards the amplifier's settling time. */
static inline unsigned int ao_prompt_ready(unsigned int amp_ack)
{
	return (amp_ack + AO_ACKS_PER_PERIOD - 1) / AO_ACKS_PER_PERIOD +
	       (AO_AMP_SETTLE_MS + AO_PERIOD_MS - 1) / AO_PERIOD_MS;
}

/* Zero means wait, leaving the entire first packet in the FIFO. The
 * duplex call path retains its existing timing for echo cancellation. */
static inline unsigned int ao_first_period(unsigned int played,
					   unsigned int ready, int call)
{
	unsigned int earliest = call ? 12U : ready;

	if (!earliest)
		return 0;
	return earliest > played + 3 ? earliest : played + 3;
}
#endif
