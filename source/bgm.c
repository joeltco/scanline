#include "bgm.h"
#include <gccore.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>

/* Low-latency 32 kHz stereo AI DMA mixer (256 frames = 8 ms per block) with a
 * 16384-frame (512 ms) BGM ring buffer. Only the main thread ever touches FAT. */
enum {
	DMA_FRAMES    = 256,
	DMA_BYTES     = DMA_FRAMES * 4,
	RING_FRAMES   = 16384,
	RING_MASK     = RING_FRAMES - 1,
	REFILL_FRAMES = 4096
};

static u32 dma_buf[2][DMA_FRAMES] ATTRIBUTE_ALIGN(32);
static u32 bgm_ring[RING_FRAMES];
static FILE *stream;
static long start;
static u32 length, remaining;
static volatile u32 ring_r, ring_w;
static volatile int bgm_playing, audio_up, dma_idx, silent_blocks;

static u32 le32(const u8 *p)
{
	return p[0] | (p[1]<<8) | (p[2]<<16) | ((u32)p[3]<<24);
}

static bool parse_wave(void)
{
	u8 h[16];
	if (fread(h, 1, 12, stream) != 12 || memcmp(h, "RIFF", 4) || memcmp(h+8, "WAVE", 4))
		return false;
	long end = le32(h+4);
	if (end < 4 || end > LONG_MAX-8) return false;
	end += 8;
	bool pcm = false;
	for (long pos=12; pos <= end-8; ) {
		if (fseek(stream, pos, SEEK_SET) || fread(h, 1, 8, stream) != 8) return false;
		u32 size = le32(h+4);
		pos += 8;
		if (size > (u32)(end-pos)) return false;
		if (!memcmp(h, "fmt ", 4)) {
			if (size < 16 || fread(h, 1, 16, stream) != 16) return false;
			pcm = le32(h)==0x00020001 && le32(h+4)==32000 &&
			      le32(h+8)==128000 && le32(h+12)==0x00100004;
		} else if (!memcmp(h, "data", 4)) {
			if (!pcm || size < 4 || size%4) return false;
			start = pos;
			length = remaining = size;
			return true;
		}
		if ((size & 1) && size == (u32)(end-pos)) return false;
		pos += size + (size & 1);
	}
	return false;
}

static bool refill_chunk(void)
{
	u32 *buf = &bgm_ring[ring_w & RING_MASK];
	const unsigned bytes = REFILL_FRAMES * 4;
	for (unsigned used=0; used<bytes; ) {
		if (!remaining) {
			if (fseek(stream, start, SEEK_SET)) return false;
			remaining = length;
		}
		unsigned n = remaining < bytes-used ? remaining : bytes-used;
		if (fread((u8 *)buf+used, 1, n, stream) != n) return false;
		used += n;
		remaining -= n;
	}
	/* WAV is L,R little endian. The Wii AI takes R,L big endian. */
	for (unsigned i=0; i<REFILL_FRAMES; i++) buf[i] = __builtin_bswap32(buf[i]);
	__asm__ volatile("" ::: "memory");
	ring_w += REFILL_FRAMES;
	return true;
}

/* AID interrupts on starting a block, after the hardware latched its address. */
static void dma_started(void)
{
	u32 *out = dma_buf[dma_idx];
	dma_idx ^= 1;

	const u32 *bgm_src = NULL;
	if (bgm_playing && (ring_w - ring_r) >= DMA_FRAMES) {
		bgm_src = &bgm_ring[ring_r & RING_MASK];
		ring_r += DMA_FRAMES;
	}
	int was_active = sfx_active();
	sfx_mix_stereo_u32(out, bgm_src, DMA_FRAMES);
	if (was_active || sfx_active()) silent_blocks = 0;
	else if (silent_blocks < 4) silent_blocks++;

	DCFlushRange(out, DMA_BYTES);
	AUDIO_InitDMA((u32)out, DMA_BYTES);
}

void audio_init(void)
{
	if (audio_up) return;
	sfx_synth_init();
	sfx_stop_all();
	memset(dma_buf, 0, sizeof(dma_buf));
	DCFlushRange(dma_buf, sizeof(dma_buf));
	dma_idx = 1;
	silent_blocks = 2;

	AUDIO_Init(NULL);
	AUDIO_StopDMA();
	DSP_Halt();
	AUDIO_SetDSPSampleRate(AI_SAMPLERATE_32KHZ);
	u32 level = IRQ_Disable();
	AUDIO_RegisterDMACallback(dma_started);
	AUDIO_InitDMA((u32)dma_buf[0], DMA_BYTES);
	audio_up = 1;
	AUDIO_StartDMA();
	IRQ_Restore(level);
}

void audio_play_sfx(sfx_id_t id)
{
	if (!audio_up || id <= SFX_NONE || id >= SFX_COUNT) return;
	u32 level = IRQ_Disable();
	sfx_trigger(id);
	silent_blocks = 0;
	IRQ_Restore(level);
}

void bgm_stop(void)
{
	u32 level = IRQ_Disable();
	bgm_playing = 0;
	ring_r = ring_w = 0;
	IRQ_Restore(level);
	if (stream) {
		fclose(stream);
		stream = NULL;
	}
}

void audio_shutdown(void)
{
	bgm_stop();
	if (!audio_up) return;
	/* Let any brief launch confirm SFX finish + flush 2 silent DMA blocks (~16 ms)
	 * so downstream emulators/channels never hear a cutoff pop or stuck audio.
	 * Bounded to 16 VSyncs (~266 ms) so shutdown can never hang. */
	for (int i = 0; i < 16; i++) {
		u32 level = IRQ_Disable();
		int done = !sfx_active() && silent_blocks >= 2;
		IRQ_Restore(level);
		if (done) break;
		VIDEO_WaitVSync();
	}
	u32 level = IRQ_Disable();
	sfx_stop_all();
	audio_up = 0;
	AUDIO_StopDMA();
	AUDIO_RegisterDMACallback(NULL);
	IRQ_Restore(level);
	AUDIO_SetDSPSampleRate(AI_SAMPLERATE_48KHZ);
}

void bgm_start(void)
{
	if (stream) return;
	stream = fopen("sd:/menu240/bgm.wav", "rb");
	if (!stream) return;
	ring_r = ring_w = 0;
	if (!parse_wave() || !refill_chunk() || !refill_chunk()) {
		fclose(stream);
		stream = NULL;
		return;
	}
	audio_init();
	bgm_playing = 1;
}

int bgm_is_playing(void)
{
	return bgm_playing;
}

void bgm_poll(void)
{
	if (!stream || !bgm_playing) return;
	if ((RING_FRAMES - (ring_w - ring_r)) < REFILL_FRAMES) return;
	if (!refill_chunk()) bgm_stop();
}
