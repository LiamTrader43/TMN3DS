#include "crash.h"

#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "data.h"
#include "playlog.h"

#define CRASH_FILE     "crash.txt"   // (in TMN_DATA_ROOT, added to)
#define CRASH_FILE_MAX (64 * 1024)   // (a bigger one is started over)
#define THREADS        8             // (main, the audio and video readers, the texture decoder, the save writer)
#define HANDLER_STACK  (6 * 1024)    // (a thread's handler's own: its snprintf's and the file's)
#define CODE_START     0x00100000u   // (the program's code: the start of its first memory block)
#define STACK_LOOK     0x2000u       // (how far up the stack the report looks for code addresses)
#define STACK_WORDS    48

typedef struct {
	u32         id;   // (svcGetThreadId's)
	const char* name;
	u8*         tls;  // (its exception handler's fields, cleared to hand a crash on)
} Caught;

static Caught    gCaught[THREADS];
static int       gCaughtCount;
static LightLock gCaughtLock = 1; // (LightLock_Init's unlocked)
static u8        gStacks[THREADS][HANDLER_STACK] __attribute__((aligned(8)));
static char      gWhere[64] = "menu";
static unsigned  gFrame;
static char      gReport[2048];
static u32       gCrashing;

void crashSetWhere(const char* where) { snprintf(gWhere, sizeof(gWhere), "%s", where); }
void crashNewStage(void) { gFrame = 0; }
void crashFrame(void) { gFrame++; }

// Back to the faulting instruction with its registers (the handler's gone by now): it faults again, the system's this
// time. Its jump address goes just below its stack pointer, then sp is set and the jump takes the address back off.
__attribute__((naked)) static void crashResume(const CpuRegisters* r)
{
	__asm__("mov r12, r0\n\t"
	        "ldr r0, [r12, #60]\n\t" // (pc)
	        "ldr r1, [r12, #64]\n\t" // (cpsr: Thumb code's address has bit 0 set for the jump)
	        "tst r1, #0x20\n\t"
	        "orrne r0, r0, #1\n\t"
	        "ldr r2, [r12, #52]\n\t" // (sp)
	        "str r0, [r2, #-4]\n\t"
	        "sub sp, r2, #4\n\t"
	        "msr cpsr_f, r1\n\t" // (its flags: all user mode can set)
	        "ldr lr, [r12, #56]\n\t"
	        "ldmia r12, {r0-r11}\n\t"
	        "ldr r12, [r12, #48]\n\t"
	        "ldr pc, [sp], #4\n\t");
}

static void writeReport(const char* text, size_t len)
{
	const char* root = TMN_DATA_ROOT;
	if (!strncmp(root, "sdmc:", 5))
		root += 5;
	char path[96];
	snprintf(path, sizeof(path), "%s%s", root, CRASH_FILE);
	Handle f;
	if (R_FAILED(FSUSER_OpenFileDirectly(&f, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""), fsMakePath(PATH_ASCII, path),
	                                     FS_OPEN_WRITE | FS_OPEN_CREATE, 0)))
		return;
	u64 size = 0;
	FSFILE_GetSize(f, &size);
	if (size > CRASH_FILE_MAX && R_SUCCEEDED(FSFILE_SetSize(f, 0)))
		size = 0;
	u32 done = 0;
	FSFILE_Write(f, &done, size, text, (u32)len, FS_WRITE_FLUSH);
	FSFILE_Close(f);
}

// (no stdio's files, no malloc: the crashed thread may have been in either)
static void crashHandler(ERRF_ExceptionInfo* e, CpuRegisters* r)
{
	if (__atomic_exchange_n(&gCrashing, 1, __ATOMIC_ACQ_REL)) // (another thread's crash first: its report and screen)
		for (;;)
			svcSleepThread(1000000000LL);
	u32 id = 0;
	svcGetThreadId(&id, CUR_THREAD_HANDLE);
	char thread[40];
	snprintf(thread, sizeof(thread), "thread %lu", (unsigned long)id);
	for (int i = 0; i < gCaughtCount; i++)
		if (gCaught[i].id == id)
			snprintf(thread, sizeof(thread), "%s thread", gCaught[i].name);

	// (osGetTime: the console's clock, in ms since 1900)
	char when[80] = "";
	time_t t = (time_t)(osGetTime() / 1000 - 2208988800ULL);
	struct tm tm;
	if (gmtime_r(&t, &tm))
		snprintf(when, sizeof(when), ", %04d-%02d-%02d %02d:%02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
		         tm.tm_hour, tm.tm_min, tm.tm_sec);
	char what[96];
	unsigned long far = e->far, fsr = e->fsr;
	switch (e->type) {
	case ERRF_EXCEPTION_DATA_ABORT:
		snprintf(what, sizeof(what), "data abort, %s %08lx (fsr %08lx)", fsr & (1u << 11) ? "writing" : "reading", far,
		         fsr);
		break;
	case ERRF_EXCEPTION_PREFETCH_ABORT:
		snprintf(what, sizeof(what), "prefetch abort, running %08lx (fsr %08lx)", far, fsr);
		break;
	case ERRF_EXCEPTION_UNDEFINED:
		snprintf(what, sizeof(what), "undefined instruction");
		break;
	default:
		snprintf(what, sizeof(what), "VFP exception (fpinst %08lx)", (unsigned long)e->fpinst);
		break;
	}
	char frame[24] = "";
	if (gFrame)
		snprintf(frame, sizeof(frame), ", frame %u", gFrame);
	int n = snprintf(gReport, sizeof(gReport),
	                 "TMN3DS %s crashed%s\n"
	                 "  Where: %s%s\n"
	                 "  What: %s, in the %s\n"
	                 "  pc %08lx  lr %08lx  sp %08lx  cpsr %08lx  fpexc %08lx\n"
	                 "  r0 %08lx r1 %08lx r2 %08lx r3 %08lx r4 %08lx r5 %08lx r6 %08lx\n"
	                 "  r7 %08lx r8 %08lx r9 %08lx r10 %08lx r11 %08lx r12 %08lx\n"
	                 "  Stack:",
	                 TMN_VERSION, when, gWhere, frame, what, thread, (unsigned long)r->pc, (unsigned long)r->lr,
	                 (unsigned long)r->sp, (unsigned long)r->cpsr, (unsigned long)e->fpexc, (unsigned long)r->r[0],
	                 (unsigned long)r->r[1], (unsigned long)r->r[2], (unsigned long)r->r[3], (unsigned long)r->r[4],
	                 (unsigned long)r->r[5], (unsigned long)r->r[6], (unsigned long)r->r[7], (unsigned long)r->r[8],
	                 (unsigned long)r->r[9], (unsigned long)r->r[10], (unsigned long)r->r[11], (unsigned long)r->r[12]);
	// (the stack's words that point into the code: the return addresses among them; read only where the stack's memory
	// is)
	MemInfo mi;
	PageInfo pi;
	u32 codeEnd = CODE_START;
	if (R_SUCCEEDED(svcQueryMemory(&mi, &pi, CODE_START)))
		codeEnd = mi.base_addr + mi.size;
	u32 sp = r->sp & ~3u, end = sp;
	if (sp && R_SUCCEEDED(svcQueryMemory(&mi, &pi, sp)) && (mi.perm & MEMPERM_READ))
		end = mi.base_addr + mi.size;
	int found = 0;
	for (u32 a = sp; a + 4 <= end && a < sp + STACK_LOOK && found < STACK_WORDS && n < (int)sizeof(gReport) - 64;
	     a += 4) {
		u32 w = *(const u32*)a;
		if (w >= CODE_START && w < codeEnd) {
			n += snprintf(gReport + n, sizeof(gReport) - n, " %08lx", (unsigned long)w);
			found++;
		}
	}
	n += snprintf(gReport + n, sizeof(gReport) - n, "\n\n");
	if (n > (int)sizeof(gReport) - 1)
		n = (int)sizeof(gReport) - 1;
	writeReport(gReport, (size_t)n);
	{ // (a build with the playtest log: what it kept, and the crash's line)
		char line[288];
		snprintf(line, sizeof(line), "CRASH\t%s\tframe %u\t%s at pc %08lx in the %s (crash.txt)\n", gWhere, gFrame,
		         what, (unsigned long)r->pc, thread);
		playlogCrash(line);
	}

	// Handed on: no handler, this thread's or the default (main's), then the faulting instruction again. An undefined
	// instruction or a VFP exception might not happen again: one of its own then (the report has the first).
	*(u32*)((u8*)getThreadLocalStorage() + 0x40) = 0;
	if (gCaughtCount)
		*(u32*)(gCaught[0].tls + 0x40) = 0;
	__dsb();
	__isb();
	if (e->type == ERRF_EXCEPTION_DATA_ABORT || e->type == ERRF_EXCEPTION_PREFETCH_ABORT)
		crashResume(r);
	__builtin_trap();
}

void crashCatch(const char* thread)
{
	u32 id = 0;
	svcGetThreadId(&id, CUR_THREAD_HANDLE);
	LightLock_Lock(&gCaughtLock);
	int i = 0;
	while (i < gCaughtCount && strcmp(gCaught[i].name, thread)) // (made again: the one before it gone, its place)
		i++;
	if (i == gCaughtCount && gCaughtCount < THREADS)
		gCaughtCount++;
	bool caught = i < gCaughtCount;
	if (caught) {
		gCaught[i].id = id;
		gCaught[i].name = thread;
		gCaught[i].tls = (u8*)getThreadLocalStorage();
	}
	LightLock_Unlock(&gCaughtLock);
	if (caught)
		threadOnException(crashHandler, gStacks[i] + HANDLER_STACK, WRITE_DATA_TO_HANDLER_STACK);
}
