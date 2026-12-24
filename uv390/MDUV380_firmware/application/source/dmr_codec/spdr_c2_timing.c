/*
 * Sentinel6 SPDR step 3: the Codec 2 timing test. TEST-ONLY image (SPDR_C2_TIMING=1), never released.
 *
 * On a USB command (0xB2) a task of its own, at the priority of the radio's voice task (hrc6000Task,
 * osPriorityAboveNormal since 1.3.16), runs Codec 2 1.2.0 at 2400, 1600 and 1200 on the built-in test sound
 * (spdr_test_sound.c), PASSES times per rate, one frame per frame period (20 ms or 40 ms), as a call
 * would, while the radio goes on receiving as usual. Each pass mirrors the PC reference
 * (a host test): a new coder encodes the whole sound, then a second new coder
 * encodes it again and decodes the first coder's bits. Every encode and decode is timed with the
 * processor's cycle counter (interrupts and other tasks included). The bits are compared with the PC
 * reference frame by frame, the decoded sound by its CRC-32. 0xB3 reads the results.
 *
 * What it touches: Codec 2, its own fixed memory area (CCM), its own stack, the cycle counter. It
 * calls no transmit, radio, codeplug, settings or flash function.
 */
#if defined(SPDR_C2_TIMING)

#include <string.h>
#include <stdbool.h>
#include "main.h"
#include "FreeRTOS.h"
#include "task.h"
#include "cmsis_os.h"
#include "codec2.h"
#include "dmr_codec/spdr_c2_timing.h"
#include "dmr_codec/spdr_test_sound.h"
#include "dmr_codec/spdr_c2_ref.h"

#define C2T_MAGIC        0x54433653U // "S6CT"
#define C2T_VERSION      7U
#define C2T_PASSES       3U
#define C2T_ARENA_BYTES  (32U * 1024U)   // C2T v3 on the radio: peak 31,208 bytes
#define C2T_STACK_WORDS  (24576U / sizeof(StackType_t)) // Codec 2 needs about 19 KB (decode 1600/1200, -fstack-usage)
#define C2T_MAX_BYTES    900U        // bits of one pass at 2400 (150 x 6 bytes), the largest
#define C2T_MAX_SAMPLES  320U

enum { C2T_IDLE = 0, C2T_RUNNING = 1, C2T_DONE = 2, C2T_FAILED = 3 };

typedef struct
{
	uint32_t rate, frames, samplesPerFrame, bitsPerFrame;
	uint32_t createMaxUs;
	uint32_t encCount, encSumUs, encMaxUs;
	uint32_t decCount, decSumUs, decMaxUs;
	uint32_t encFramesDiffer;   // frames whose bits differ from the PC reference (all passes)
	uint32_t decPassesMatch;    // passes whose decoded sound has the reference CRC-32
	uint32_t decCrcLast;
	uint32_t framesLate;        // frames whose work did not end within their frame period
} c2tRate_t;

typedef struct
{
	uint32_t magic, version, cyclesPerMs, state, passes;
	uint32_t arenaBytes, arenaPeak, stackBytes, stackMinFree, runMs, failCode;
	c2tRate_t r[3];
	// v4: the sampling profiler (see vApplicationTickHook) and where its histograms are
	uint32_t profBase, profShift, profBuckets, profEncSamples, profDecSamples, profOther;
	// v6: the flash wait states the processor runs with (FLASH->ACR LATENCY)
	uint32_t flashWaitStates;
#if defined(S6_CLK_144)
	// v6, 144 MHz image only, filled at every read (also with no run): the processor clock now, the power-save
	// switches to 24 MHz and back to 144 MHz, the switches that failed or did not end at 144 MHz, and how many
	// times the PC has set the USB link up since power-on.
	uint32_t clkNowHz, clkEcoEntries, clkReturns, clkFails, usbConfigs;
#endif
} c2tResult_t;

/* Sampling profiler (v4). At every FreeRTOS tick (1 ms) while this task is current and inside
 * codec2_encode (phase 1) or codec2_decode (phase 2), the tick hook reads the program counter the
 * task was interrupted at (the exception frame on the task's stack, PSP + 24) and counts it in a
 * histogram of the code area, 2^profShift bytes per bucket. The PC tool matches buckets to functions
 * with the image's symbol list. Two histograms, in CCM: encode, then decode. */
#define C2T_PROF_BUCKETS 1792U
#define C2T_PROF_BASE    0x0800C000U
extern uint32_t _etext;
static uint16_t profHist[2][C2T_PROF_BUCKETS] __attribute__((section(".ccmram"), aligned(4)));
static volatile uint32_t profPhase = 0;

static c2tResult_t result;
static uint8_t arena[C2T_ARENA_BYTES] __attribute__((section(".ccmram"), aligned(8)));
static uint32_t arenaUsed;
static StackType_t taskStack[C2T_STACK_WORDS];
/* Stack guard: the lowest C2T_GUARD_WORDS words of the stack (it grows down) hold a known word, set by the task
 * itself and checked after every new coder and every frame; a touched guard stops the run (failCode 4). */
#define C2T_GUARD_WORDS  64U
#define C2T_GUARD_WORD   0x53364743U // "S6GC"
static bool guardOk(void)
{
	for (uint32_t i = 0; i < C2T_GUARD_WORDS; i++)
	{
		if (taskStack[i] != C2T_GUARD_WORD)
		{
			result.failCode = 4U; // stack guard broken
			return false;
		}
	}
	return true;
}
static StaticTask_t taskTcb;
static TaskHandle_t taskHandle = NULL;

void vApplicationTickHook(void)
{
	uint32_t phase = profPhase;
	if ((phase == 0U) || (taskHandle == NULL) || (xTaskGetCurrentTaskHandle() != taskHandle))
	{
		return;
	}
	uint32_t pc = ((const uint32_t *)__get_PSP())[6];
	uint32_t b = (pc - result.profBase) >> result.profShift;
	if ((pc >= result.profBase) && (b < C2T_PROF_BUCKETS))
	{
		if (profHist[phase - 1U][b] != 0xFFFFU)
		{
			profHist[phase - 1U][b]++;
		}
	}
	else
	{
		result.profOther++;
	}
	if (phase == 1U)
	{
		result.profEncSamples++;
	}
	else
	{
		result.profDecSamples++;
	}
}
static uint8_t bitsA[C2T_MAX_BYTES];
static short sndBuf[C2T_MAX_SAMPLES];
static short decBuf[C2T_MAX_SAMPLES];

/* Codec 2's allocations (-Dmalloc=codec2_malloc ... for its files, and __EMBEDDED__): a fixed area,
 * emptied before each new coder. Free does nothing; the area is reset as a whole. */
void *codec2_malloc(size_t size)
{
	uint32_t n = (uint32_t)((size + 7U) & ~7U);
	if ((arenaUsed + n) > C2T_ARENA_BYTES)
	{
		result.failCode = 1U; // area too small
		return NULL;
	}
	void *p = &arena[arenaUsed];
	arenaUsed += n;
	if (arenaUsed > result.arenaPeak)
	{
		result.arenaPeak = arenaUsed;
	}
	return p;
}

void *codec2_calloc(size_t nmemb, size_t size)
{
	void *p = codec2_malloc(nmemb * size);
	if (p != NULL)
	{
		memset(p, 0, nmemb * size);
	}
	return p;
}

void codec2_free(void *ptr)
{
	(void)ptr;
}

static inline uint32_t cycles(void)
{
	return DWT->CYCCNT;
}

static uint32_t cyclesToUs(uint32_t c)
{
	return (uint32_t)(((uint64_t)c * 1000U) / result.cyclesPerMs);
}

static uint32_t crc32Update(uint32_t crc, const uint8_t *p, size_t n)
{
	while (n--)
	{
		crc ^= *p++;
		for (int k = 0; k < 8; k++)
		{
			crc = (crc >> 1) ^ (0xEDB88320U & (0U - (crc & 1U)));
		}
	}
	return crc;
}

static struct CODEC2 *newCoder(int mode, c2tRate_t *r)
{
	arenaUsed = 0;
	uint32_t t0 = cycles();
	struct CODEC2 *c = codec2_create(mode);
	if (!guardOk())
	{
		return NULL;
	}
	uint32_t us = cyclesToUs(cycles() - t0);
	if (us > r->createMaxUs)
	{
		r->createMaxUs = us;
	}
	return c;
}

static void addTime(uint32_t us, uint32_t *count, uint32_t *sum, uint32_t *max)
{
	(*count)++;
	*sum += us;
	if (us > *max)
	{
		*max = us;
	}
}

static void runRate(int mode, c2tRate_t *r, const uint8_t *ref, uint32_t refCrc)
{
	spdrTestSound_t ts;
	struct CODEC2 *c = newCoder(mode, r);
	if (c == NULL)
	{
		return;
	}
	uint32_t nsam = (uint32_t)codec2_samples_per_frame(c);
	uint32_t nbits = (uint32_t)codec2_bits_per_frame(c);
	uint32_t nbytes = (nbits + 7U) / 8U;
	uint32_t frames = SPDR_TEST_SOUND_SAMPLES / nsam;
	TickType_t period = pdMS_TO_TICKS((nsam * 1000U) / 8000U);
	r->frames = frames;
	r->samplesPerFrame = nsam;
	r->bitsPerFrame = nbits;
	if ((nsam > C2T_MAX_SAMPLES) || ((frames * nbytes) > C2T_MAX_BYTES))
	{
		result.failCode = 2U;
		return;
	}

	for (uint32_t pass = 0; pass < C2T_PASSES; pass++)
	{
		uint8_t bits[8];
		if (pass > 0U)
		{
			c = newCoder(mode, r);
			if (c == NULL)
			{
				return;
			}
		}
		// First coder: encode the whole sound, one frame per frame period.
		spdrTestSoundInit(&ts);
		TickType_t wake = xTaskGetTickCount();
		for (uint32_t f = 0; f < frames; f++)
		{
			for (uint32_t i = 0; i < nsam; i++)
			{
				sndBuf[i] = spdrTestSoundNext(&ts);
			}
			uint32_t t0 = cycles();
			profPhase = 1U;
			codec2_encode(c, &bitsA[f * nbytes], sndBuf);
			profPhase = 0U;
			addTime(cyclesToUs(cycles() - t0), &r->encCount, &r->encSumUs, &r->encMaxUs);
			if (!guardOk())
			{
				return;
			}
			if (memcmp(&bitsA[f * nbytes], &ref[f * nbytes], nbytes) != 0)
			{
				r->encFramesDiffer++;
			}
			if (xTaskGetTickCount() > (wake + period))
			{
				r->framesLate++;
			}
			vTaskDelayUntil(&wake, period);
		}
		// Second coder: encode again (timed too), and decode the first coder's bits.
		c = newCoder(mode, r);
		if (c == NULL)
		{
			return;
		}
		spdrTestSoundInit(&ts);
		uint32_t crc = 0xFFFFFFFFU;
		wake = xTaskGetTickCount();
		for (uint32_t f = 0; f < frames; f++)
		{
			for (uint32_t i = 0; i < nsam; i++)
			{
				sndBuf[i] = spdrTestSoundNext(&ts);
			}
			uint32_t t0 = cycles();
			profPhase = 1U;
			codec2_encode(c, bits, sndBuf);
			profPhase = 0U;
			addTime(cyclesToUs(cycles() - t0), &r->encCount, &r->encSumUs, &r->encMaxUs);
			if (!guardOk())
			{
				return;
			}
			vTaskDelayUntil(&wake, period / 2U);
		}
		wake = xTaskGetTickCount();
		for (uint32_t f = 0; f < frames; f++)
		{
			uint32_t t0 = cycles();
			profPhase = 2U;
			codec2_decode(c, decBuf, &bitsA[f * nbytes]);
			profPhase = 0U;
			addTime(cyclesToUs(cycles() - t0), &r->decCount, &r->decSumUs, &r->decMaxUs);
			if (!guardOk())
			{
				return;
			}
			crc = crc32Update(crc, (const uint8_t *)decBuf, nsam * sizeof(short)); // little endian, as the PC file
			if (xTaskGetTickCount() > (wake + period))
			{
				r->framesLate++;
			}
			vTaskDelayUntil(&wake, period);
		}
		r->decCrcLast = crc ^ 0xFFFFFFFFU;
		if (r->decCrcLast == refCrc)
		{
			r->decPassesMatch++;
		}
	}
}

static void timingTask(void *arg)
{
	(void)arg;
	for (uint32_t i = 0; i < C2T_GUARD_WORDS; i++)
	{
		taskStack[i] = C2T_GUARD_WORD;
	}
	uint32_t t0 = xTaskGetTickCount();
	static const struct { int mode; uint32_t rate; const uint8_t *ref; uint32_t crc; } RATES[3] = {
		{ CODEC2_MODE_2400, 2400U, SPDR_C2_REF_ENC_2400, SPDR_C2_REF_DEC_CRC_2400 },
		{ CODEC2_MODE_1600, 1600U, SPDR_C2_REF_ENC_1600, SPDR_C2_REF_DEC_CRC_1600 },
		{ CODEC2_MODE_1200, 1200U, SPDR_C2_REF_ENC_1200, SPDR_C2_REF_DEC_CRC_1200 },
	};
	for (int i = 0; (i < 3) && (result.failCode == 0U); i++)
	{
		result.r[i].rate = RATES[i].rate;
		runRate(RATES[i].mode, &result.r[i], RATES[i].ref, RATES[i].crc);
	}
	arenaUsed = 0;
	// Stack never used: the words above the guard that still hold FreeRTOS's fill (0xA5 bytes). The guard
	// words themselves (256 bytes) are not counted. (v3 used uxTaskGetStackHighWaterMark, which stops at the guard.)
	uint32_t untouched = 0;
	while (((C2T_GUARD_WORDS + untouched) < C2T_STACK_WORDS) && (taskStack[C2T_GUARD_WORDS + untouched] == 0xA5A5A5A5U))
	{
		untouched++;
	}
	result.stackMinFree = untouched * sizeof(StackType_t);
	result.runMs = (uint32_t)((xTaskGetTickCount() - t0) * portTICK_PERIOD_MS);
	result.state = (result.failCode == 0U) ? C2T_DONE : C2T_FAILED;
	taskHandle = NULL;
	vTaskDelete(NULL);
}

uint32_t spdrC2TimingStart(void)
{
	if (result.state == C2T_RUNNING)
	{
		return result.state;
	}
	memset(&result, 0, sizeof(result));
	result.magic = C2T_MAGIC;
	result.version = C2T_VERSION;
	result.cyclesPerMs = SystemCoreClock / 1000U;
	result.flashWaitStates = FLASH->ACR & FLASH_ACR_LATENCY;
	result.passes = C2T_PASSES;
	result.arenaBytes = C2T_ARENA_BYTES;
	result.stackBytes = sizeof(taskStack);
	memset(profHist, 0, sizeof(profHist));
	result.profBase = C2T_PROF_BASE;
	result.profBuckets = C2T_PROF_BUCKETS;
	result.profShift = 2U;
	while ((((uint32_t)&_etext - C2T_PROF_BASE) >> result.profShift) >= C2T_PROF_BUCKETS)
	{
		result.profShift++;
	}
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
	result.state = C2T_RUNNING;
	taskHandle = xTaskCreateStatic(timingTask, "c2timing", C2T_STACK_WORDS, NULL, (UBaseType_t)osPriorityAboveNormal,
			taskStack, &taskTcb);
	if (taskHandle == NULL)
	{
		result.failCode = 3U;
		result.state = C2T_FAILED;
	}
	return result.state;
}

int spdrC2TimingRead(uint32_t part, uint8_t *out, int max)
{
	if (part > 0U) // the profile, 1024 bytes per part: encode histogram, then decode histogram
	{
		uint32_t off = (part - 1U) * 1024U;
		if (off >= sizeof(profHist))
		{
			return 0;
		}
		int k = (int)(sizeof(profHist) - off);
		if (k > 1024)
		{
			k = 1024;
		}
		if (k > max)
		{
			k = max;
		}
		memcpy(out, (const uint8_t *)profHist + off, (size_t)k);
		return k;
	}
#if defined(S6_CLK_144)
	{
		extern volatile uint32_t s6ClkEcoEntries, s6ClkReturns, s6ClkFails, s6UsbConfigs;
		if (result.magic == 0U) // no run since power-on: still say which image this is
		{
			result.magic = C2T_MAGIC;
			result.version = C2T_VERSION;
			result.cyclesPerMs = SystemCoreClock / 1000U;
			result.flashWaitStates = FLASH->ACR & FLASH_ACR_LATENCY;
		}
		result.clkNowHz = SystemCoreClock;
		result.clkEcoEntries = s6ClkEcoEntries;
		result.clkReturns = s6ClkReturns;
		result.clkFails = s6ClkFails;
		result.usbConfigs = s6UsbConfigs;
	}
#endif
	int n = (int)sizeof(result);
	if (n > max)
	{
		n = max;
	}
	memcpy(out, &result, (size_t)n); // the M4 is little endian: fields go out LE
	return n;
}

/* ---------------------------------------------------------------------------------------------------------------
 * v6: the load measurement (0xB4 start, 0xB5 read). It answers: during a call, how much of
 * the processor does the rest of the radio use, and in its busiest 20 ms and 40 ms?
 *
 * Every task switch (traceTASK_SWITCHED_OUT, in the scheduler's own interrupt) adds the cycles since the last
 * switch to the task that ran. The main task's wait for its next 1 ms round (applicationMain.c: vTaskDelay(0)
 * until the next millisecond, a busy wait) is counted apart from its work. The HR-C6000 interrupts and the AMBE
 * coder calls are timed where they are made. Interrupt time is inside the row of the task it interrupted; the
 * HR-C6000 interrupts that hit the main task's wait are moved from the wait to "busy". The other interrupts
 * (FreeRTOS tick, audio DMA, USB, timers) stay in the row they interrupted.
 *
 * "Busy" is everything but the main task's wait, the idle task and the c2timing task: the time a Codec 2 coder
 * would not have. It is summed per 20 ms (at the task switches, which come at least every 1 ms) and the largest
 * 20 ms and largest two running 20 ms (40 ms) are kept. It changes nothing the radio does.
 * ------------------------------------------------------------------------------------------------------------- */
#define LOAD_MAGIC    0x444C3653U // "S6LD"
#define LOAD_VERSION  2U // v2 (1.3.16): AMBE time counted per task slice (spdrLoadAmbeBegin)
#define LOAD_SLOTS    10U
enum { LOAD_IDLE = 0, LOAD_RUNNING = 1, LOAD_DONE = 2 };

typedef struct
{
	char name[16];
	uint32_t cyclesLo, cyclesHi;
} loadSlotOut_t;

typedef struct
{
	uint32_t magic, version, state, cyclesPerMsStart, cyclesPerMsEnd, flashWaitStates, seconds;
	uint32_t totalLo, totalHi;          // cycles counted in the window
	uint32_t spinLo, spinHi;            // the main task's 1 ms wait, less the HR-C6000 interrupts within it
	uint32_t busyMax20, busyMax40;      // largest busy cycles in one 20 ms, and in two running 20 ms
	uint32_t restMax20, restMax40;      // the same without the AMBE coder's time (which SPDR's coder replaces)
	uint32_t periods;                   // 20 ms periods counted
	uint32_t hrcIsrCount, hrcIsrSum, hrcIsrMax;
	uint32_t ambeDecCount, ambeDecSum, ambeDecMax;
	uint32_t ambeEncCount, ambeEncSum, ambeEncMax;
	uint32_t slots, slotsFull;
	loadSlotOut_t slot[LOAD_SLOTS];
} loadResult_t;

static volatile uint32_t loadState = LOAD_IDLE;
static loadResult_t load;
static TaskHandle_t loadHandle[LOAD_SLOTS];
static bool loadSlotBusy[LOAD_SLOTS];
static uint64_t loadSlotCycles[LOAD_SLOTS];
static uint64_t loadTotal, loadSpin, loadWindow;
static uint32_t loadLast, loadPeriodLen, loadPeriodCycles, loadPeriodBusy, loadPrevBusy;
static volatile TaskHandle_t loadMainHandle = NULL;
static volatile bool loadMainSpinning = false;
static volatile uint32_t loadIsrInSpin;   // written by the HR-C6000 interrupt only
static uint32_t loadIsrInSpinSeen;
// v7: AMBE time is counted per task slice, like the main task's wait: between spdrLoadAmbeBegin() and
// spdrLoadAmbe() the voice task's slices are AMBE. (v6 added each call's whole time to the 20 ms period it ended
// in, which misplaced back-to-back calls: its busiest figures while transmitting were not usable.)
static volatile bool loadInAmbe = false;
static volatile TaskHandle_t loadAmbeHandle = NULL;
static uint32_t loadPeriodAmbe, loadPrevRest;

static void loadAccount(TaskHandle_t h, uint32_t d)
{
	uint32_t busy = 0U;
	loadTotal += d;
	if ((h == loadMainHandle) && loadMainSpinning)
	{
		loadSpin += d;
	}
	else
	{
		uint32_t i = 0U;
		while ((i < load.slots) && (loadHandle[i] != h))
		{
			i++;
		}
		if (i == load.slots)
		{
			if (load.slots < LOAD_SLOTS)
			{
				const char *n = pcTaskGetName(h);
				loadHandle[i] = h;
				strncpy(load.slot[i].name, n, sizeof(load.slot[i].name) - 1U);
				loadSlotBusy[i] = (strcmp(n, "IDLE") != 0) && (strcmp(n, "c2timing") != 0);
				load.slots++;
			}
			else
			{
				i = LOAD_SLOTS - 1U; // table full: counted in the last row
				load.slotsFull++;
			}
		}
		loadSlotCycles[i] += d;
		if (loadSlotBusy[i])
		{
			busy = d;
		}
	}
	uint32_t isr = loadIsrInSpin;
	uint32_t isrNew = isr - loadIsrInSpinSeen;
	loadIsrInSpinSeen = isr;
	loadSpin -= (isrNew <= loadSpin) ? isrNew : loadSpin;
	busy += isrNew;

	if (loadInAmbe && (h == loadAmbeHandle))
	{
		loadPeriodAmbe += d;
	}

	loadPeriodBusy += busy;
	loadPeriodCycles += d;
	if (loadPeriodCycles >= loadPeriodLen)
	{
		uint32_t rest = loadPeriodBusy - ((loadPeriodAmbe <= loadPeriodBusy) ? loadPeriodAmbe : loadPeriodBusy);
		if (loadPeriodBusy > load.busyMax20)
		{
			load.busyMax20 = loadPeriodBusy;
		}
		if (rest > load.restMax20)
		{
			load.restMax20 = rest;
		}
		if (load.periods > 0U)
		{
			if ((loadPeriodBusy + loadPrevBusy) > load.busyMax40)
			{
				load.busyMax40 = loadPeriodBusy + loadPrevBusy;
			}
			if ((rest + loadPrevRest) > load.restMax40)
			{
				load.restMax40 = rest + loadPrevRest;
			}
		}
		load.periods++;
		loadPrevBusy = loadPeriodBusy;
		loadPrevRest = rest;
		loadPeriodBusy = 0U;
		loadPeriodAmbe = 0U;
		loadPeriodCycles = 0U;
	}
	if (loadTotal >= loadWindow)
	{
		load.cyclesPerMsEnd = SystemCoreClock / 1000U;
		loadState = LOAD_DONE;
	}
}

void spdrLoadSwitchedOut(void)
{
	if (loadState != LOAD_RUNNING)
	{
		return;
	}
	uint32_t now = DWT->CYCCNT;
	uint32_t d = now - loadLast;
	loadLast = now;
	loadAccount(xTaskGetCurrentTaskHandle(), d);
}

void spdrLoadMainSpin(bool spinning)
{
	TaskHandle_t me = xTaskGetCurrentTaskHandle();
	taskENTER_CRITICAL(); // the scheduler's switch hook cannot run in here
	if (loadState == LOAD_RUNNING)
	{
		uint32_t now = DWT->CYCCNT;
		uint32_t d = now - loadLast;
		loadLast = now;
		loadMainHandle = me;
		loadAccount(me, d);  // the slice so far, under the old state
	}
	loadMainHandle = me;
	loadMainSpinning = spinning;
	taskEXIT_CRITICAL();
}

void spdrLoadHrcIsr(uint32_t cycles)
{
	if (loadState != LOAD_RUNNING)
	{
		return;
	}
	load.hrcIsrCount++;
	load.hrcIsrSum += cycles;
	if (cycles > load.hrcIsrMax)
	{
		load.hrcIsrMax = cycles;
	}
	if (loadMainSpinning && (xTaskGetCurrentTaskHandle() == loadMainHandle))
	{
		loadIsrInSpin += cycles;
	}
}

static void loadAmbeMark(bool inAmbe)
{
	TaskHandle_t me = xTaskGetCurrentTaskHandle();
	taskENTER_CRITICAL(); // the scheduler's switch hook cannot run in here
	if (loadState == LOAD_RUNNING)
	{
		uint32_t now = DWT->CYCCNT;
		uint32_t d = now - loadLast;
		loadLast = now;
		loadAccount(me, d);  // the slice so far, under the old state
	}
	loadAmbeHandle = me;
	loadInAmbe = inAmbe;
	taskEXIT_CRITICAL();
}

void spdrLoadAmbeBegin(void)
{
	loadAmbeMark(true);
}

void spdrLoadAmbe(bool encode, uint32_t cycles)
{
	loadAmbeMark(false);
	if (loadState != LOAD_RUNNING)
	{
		return;
	}
	if (encode)
	{
		load.ambeEncCount++;
		load.ambeEncSum += cycles;
		if (cycles > load.ambeEncMax)
		{
			load.ambeEncMax = cycles;
		}
	}
	else
	{
		load.ambeDecCount++;
		load.ambeDecSum += cycles;
		if (cycles > load.ambeDecMax)
		{
			load.ambeDecMax = cycles;
		}
	}
}

uint32_t spdrLoadStart(uint32_t seconds)
{
	if (loadState == LOAD_RUNNING)
	{
		return loadState;
	}
	if (seconds < 1U)
	{
		seconds = 1U;
	}
	if (seconds > 25U)
	{
		seconds = 25U;
	}
	CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
	DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
	taskENTER_CRITICAL();
	memset(&load, 0, sizeof(load));
	memset(loadHandle, 0, sizeof(loadHandle));
	memset(loadSlotBusy, 0, sizeof(loadSlotBusy));
	memset(loadSlotCycles, 0, sizeof(loadSlotCycles));
	load.magic = LOAD_MAGIC;
	load.version = LOAD_VERSION;
	load.seconds = seconds;
	load.cyclesPerMsStart = SystemCoreClock / 1000U;
	load.flashWaitStates = FLASH->ACR & FLASH_ACR_LATENCY;
	loadTotal = 0U;
	loadSpin = 0U;
	loadWindow = (uint64_t)seconds * (uint64_t)SystemCoreClock;
	loadPeriodLen = SystemCoreClock / 50U; // 20 ms
	loadPeriodCycles = 0U;
	loadPeriodBusy = 0U;
	loadPrevBusy = 0U;
	loadPrevRest = 0U;
	loadPeriodAmbe = 0U;
	loadIsrInSpinSeen = loadIsrInSpin;
	loadLast = DWT->CYCCNT;
	loadState = LOAD_RUNNING;
	taskEXIT_CRITICAL();
	return loadState;
}

int spdrLoadRead(uint8_t *out, int max)
{
	taskENTER_CRITICAL();
	load.state = loadState;
	load.totalLo = (uint32_t)loadTotal;
	load.totalHi = (uint32_t)(loadTotal >> 32);
	load.spinLo = (uint32_t)loadSpin;
	load.spinHi = (uint32_t)(loadSpin >> 32);
	for (uint32_t i = 0U; i < LOAD_SLOTS; i++)
	{
		load.slot[i].cyclesLo = (uint32_t)loadSlotCycles[i];
		load.slot[i].cyclesHi = (uint32_t)(loadSlotCycles[i] >> 32);
	}
	int n = (int)sizeof(load);
	if (n > max)
	{
		n = max;
	}
	memcpy(out, &load, (size_t)n);
	taskEXIT_CRITICAL();
	return n;
}

#endif /* SPDR_C2_TIMING */
