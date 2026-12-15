#include "data.h"
#include "crash.h"
#include "lz11.h"

#include <arm_acle.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <3ds.h>
#include <tex3ds.h>

void dataPrintMemoryFree(void)
{
	printf("\x1b[%d;1HGraphics memory free: %.1f MB\x1b[K", MEMORY_LINE_ROW, linearSpaceFree() / 1048576.0f);
	fflush(stdout);
}

bool dataIsNew3DS(void)
{
	static int known = -1;
	if (known < 0) {
		bool isNew = false;
		known = R_SUCCEEDED(APT_CheckNew3DS(&isNew)) && isNew;
	}
	return known != 0;
}

void dataPath(const char* rel, char* out, size_t size) { snprintf(out, size, TMN_DATA_ROOT "%s", rel); }

#ifdef SURVIVAL_TEST
#include "playlog.h"
bool gDataLogReads; // (the test build: each file read noted in the playtest log while it's set)

static void logRead(const char* rel, long len, u64 start)
{
	if (gDataLogReads)
		playlogNote("read %s: %ld bytes, %.2f ms", rel, len, (double)(svcGetSystemTick() - start) / (SYSCLOCK_ARM11 / 1000.0));
}
#define LOG_READ_START u64 readStart = svcGetSystemTick()
#define LOG_READ(rel, len) logRead(rel, len, readStart)
#else
#define LOG_READ_START
#define LOG_READ(rel, len)
#endif

static bool decodesPending(void);

// (dataPrefetch's files, until dataReadFile asks for them)
#define PREFETCH_MAX 8
static struct {
	char   rel[128];
	void*  data;
	size_t size;
} gPrefetch[PREFETCH_MAX];
static int gPrefetchCount;

bool dataPrefetch(const char* rel)
{
	if (gPrefetchCount >= PREFETCH_MAX || strlen(rel) >= sizeof gPrefetch[0].rel)
		return false;
	for (int i = 0; i < gPrefetchCount; i++)
		if (!strcmp(gPrefetch[i].rel, rel))
			return true;
	size_t size = 0;
	void* data = dataReadFile(rel, &size);
	if (!data)
		return false;
	strcpy(gPrefetch[gPrefetchCount].rel, rel);
	gPrefetch[gPrefetchCount].data = data;
	gPrefetch[gPrefetchCount].size = size;
	gPrefetchCount++;
	return true;
}

void dataPrefetchDrop(void)
{
	for (int i = 0; i < gPrefetchCount; i++)
		free(gPrefetch[i].data);
	gPrefetchCount = 0;
}

void (*gDataReadHook)(void);

void* dataReadFile(const char* rel, size_t* size)
{
	if (gDataReadHook)
		gDataReadHook();
	for (int i = 0; i < gPrefetchCount; i++)
		if (!strcmp(gPrefetch[i].rel, rel)) { // (read ahead: its bytes the caller's now)
			void* data = gPrefetch[i].data;
			if (size)
				*size = gPrefetch[i].size;
			gPrefetch[i] = gPrefetch[--gPrefetchCount];
			return data;
		}
	LOG_READ_START;
	char path[256];
	dataPath(rel, path, sizeof(path));
	FILE* f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	void* data = malloc(len);
	if (!data && decodesPending()) { // (the heap the decodings' files hold: theirs freed first, as without them)
		dataDecodeFinish();
		data = malloc(len);
	}
	if (data && fread(data, 1, len, f) != (size_t)len) {
		free(data);
		data = NULL;
	}
	fclose(f);
	if (size)
		*size = len;
	LOG_READ(rel, len);
	return data;
}

void* dataReadFileLinear(const char* rel, size_t* size)
{
	if (gDataReadHook)
		gDataReadHook();
	LOG_READ_START;
	char path[256];
	dataPath(rel, path, sizeof(path));
	if (size)
		*size = 0;
	FILE* f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long len = ftell(f);
	fseek(f, 0, SEEK_SET);
	void* data = len > 0 ? linearAlloc((size_t)len) : NULL;
	if (data && fread(data, 1, (size_t)len, f) != (size_t)len) {
		linearFree(data);
		data = NULL;
	}
	fclose(f);
	if (size)
		*size = len > 0 ? (size_t)len : 0;
	LOG_READ(rel, len);
	return data;
}

static bool gVideoMemory;
void dataUseVideoMemory(bool on) { gVideoMemory = on; }

// The highest texel value of L8 data (four texels a word, eight words at a time, looked at one by one only where one
// is above the highest so far); 255 if its size isn't a whole number of eight words
static uint8_t highestIndex(const void* data, size_t size)
{
	size_t words = size / 4;
	if (words % 8 || (size & 3))
		return 255;
	const uint32_t* w = data;
	uint32_t top = 0, spread = 0; // (spread: top in each byte)
	for (size_t i = 0; i < words && top < 255; i += 8) {
		uint32_t over = 0;
#pragma GCC unroll 8
		for (int k = 0; k < 8; k++)
			over |= __uqsub8(w[i + k], spread);
		if (!over)
			continue;
		for (int k = 0; k < 32; k++) {
			uint32_t v = w[i + k / 4] >> (k % 4 * 8) & 0xFF;
			top = v > top ? v : top;
		}
		spread = top * 0x01010101u;
	}
	return (uint8_t)top;
}

// A .t3x as tex3ds writes the sheets (one 2D image, no mipmaps, LZ11) into `tex`, in video memory or not; false for
// anything else (Tex3DS's own import then) or if it doesn't fit
static bool loadT3x(const uint8_t* file, size_t size, C3D_Tex* tex, bool vram, uint8_t* top)
{
	if (size < 5)
		return false;
	size_t head = 5 + (size_t)(file[0] | file[1] << 8) * 12; // (Tex3DS_Header, its subtextures)
	if ((file[2] & 0xC0) || file[4] != 0 || size < head + 4 || file[head] != 0x11)
		return false;
	size_t outSize = file[head + 1] | file[head + 2] << 8 | (size_t)file[head + 3] << 16;
	C3D_TexInitParams p = { .width = (u16)(1 << ((file[2] & 7) + 3)), .height = (u16)(1 << (((file[2] >> 3) & 7) + 3)),
	                        .maxLevel = 0, .format = (GPU_TEXCOLOR)file[3], .type = GPU_TEX_2D, .onVram = vram };
	if (!outSize || !C3D_TexInitWithParams(tex, NULL, p))
		return false;
	if (tex->size != outSize) {
		C3D_TexDelete(tex);
		return false;
	}
	uint8_t* dst = vram ? linearAlloc(outSize) : tex->data;
	bool ok = dst && lz11Decode(file + head + 4, size - head - 4, dst, outSize);
	if (ok && top && tex->fmt == GPU_L8) // (read while it's in the linear heap: in video memory it couldn't be)
		*top = highestIndex(dst, outSize);
	if (ok && vram) { // (its copy into video memory is the GPU's: the decoded data out of the CPU's cache first)
		GSPGPU_FlushDataCache(dst, outSize);
		C3D_TexLoadImage(tex, dst, GPU_TEXFACE_2D, 0);
	} else if (ok)
		C3D_TexFlush(tex);
	if (vram && dst)
		linearFree(dst);
	if (!ok)
		C3D_TexDelete(tex);
	return ok;
}

// ---- Decoding beside the reading (dataDecodeBegin .. dataDecodeEnd) ----
// A load's .t3x files are read one after another, each then decoded. Meanwhile a second thread decodes (LZ11, and an
// L8 sheet's highest index), on the same core and below the main thread: it runs while the main thread waits for the
// SD card's next file. The main thread still makes each texture (its memory taken as before, in the same order) and
// flushes its data out of the CPU's cache once decoded. A texture in video memory decodes as before: the linear buffer
// it's copied from would be held meanwhile, where the next texture's memory goes otherwise. Every frame's end
// (saveicon.c) and every texture's deletion (the linker's --wrap) first waits for all of them, so nothing draws or
// frees a texture not yet decoded.
#define DECODE_JOBS  16
#define DECODE_BYTES (512 * 1024) // (the read files waiting at most, in the heap: as quick as more, Azahar Old 3DS)

typedef struct {
	void*          file; // (the .t3x read: freed once it's decoded)
	size_t         fileSize;
	const uint8_t* src; // (its LZ11 data)
	size_t         srcSize;
	C3D_Tex*       tex;
	size_t         outSize;
	uint8_t*       top; // (an L8 sheet's: its highest index wanted; else NULL)
	bool           ok;
} DecodeJob;

static DecodeJob      gJobs[DECODE_JOBS];
static uint32_t       gJobsQueued, gJobsFinished; // (the main thread's)
static uint32_t       gJobsDecoded;               // (the decoding thread's)
static size_t         gJobBytes;
static LightSemaphore gJobReady, gJobDone;
static Thread         gDecodeThread;
static bool           gDecodeOn;
static int            gDecodeDepth; // (Begin/End pairs inside one another: on until the outermost's End)

void __real_C3D_TexDelete(C3D_Tex* tex);

static bool decodesPending(void) { return gJobsFinished != gJobsQueued; }

static void decodeMain(void* arg)
{
	(void)arg;
	crashCatch("texture decoder");
	for (;;) {
		LightSemaphore_Acquire(&gJobReady, 1);
		DecodeJob* j = &gJobs[gJobsDecoded % DECODE_JOBS];
		j->ok = lz11Decode(j->src, j->srcSize, j->tex->data, j->outSize);
		if (j->ok && j->top)
			*j->top = highestIndex(j->tex->data, j->outSize);
		__atomic_store_n(&gJobsDecoded, gJobsDecoded + 1, __ATOMIC_RELEASE);
		LightSemaphore_Release(&gJobDone, 1);
	}
}

// (the oldest one waited for, then its data out of the CPU's cache for the GPU, its file freed)
static void finishJob(void)
{
	LightSemaphore_Acquire(&gJobDone, 1);
	DecodeJob* j = &gJobs[gJobsFinished % DECODE_JOBS];
	if (j->ok) {
		C3D_TexFlush(j->tex);
	} else { // (a damaged file: its texture gone, as when it's decoded at once, though it's been counted as loaded)
		__real_C3D_TexDelete(j->tex);
		memset(j->tex, 0, sizeof(*j->tex));
	}
	free(j->file);
	gJobBytes -= j->fileSize;
	gJobsFinished++;
}

void dataDecodeFinish(void)
{
	while (decodesPending())
		finishJob();
}

void dataDecodeBegin(void)
{
	if (!gDecodeThread) {
		LightSemaphore_Init(&gJobReady, 0, DECODE_JOBS);
		LightSemaphore_Init(&gJobDone, 0, DECODE_JOBS);
		s32 prio = 0x30;
		svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
		gDecodeThread = threadCreate(decodeMain, NULL, 8 * 1024, prio < 0x3F ? prio + 1 : 0x3F, -2, false);
	}
	gDecodeDepth++;
	gDecodeOn = gDecodeThread != NULL;
}

void dataDecodeEnd(void)
{
	if (gDecodeDepth > 0 && --gDecodeDepth > 0)
		return;
	dataDecodeFinish();
	gDecodeOn = false;
}

void __wrap_C3D_TexDelete(C3D_Tex* tex)
{
	dataDecodeFinish();
	__real_C3D_TexDelete(tex);
}

// A .t3x as loadT3x takes it, in the linear heap, its decoding handed to the thread (it then owns `file`); false if
// it isn't one or doesn't fit (as loadT3x)
static bool queueT3x(void* file, size_t size, C3D_Tex* tex, uint8_t* top)
{
	const uint8_t* b = file;
	if (size < 5)
		return false;
	size_t head = 5 + (size_t)(b[0] | b[1] << 8) * 12;
	if ((b[2] & 0xC0) || b[4] != 0 || size < head + 4 || b[head] != 0x11)
		return false;
	size_t outSize = b[head + 1] | b[head + 2] << 8 | (size_t)b[head + 3] << 16;
	C3D_TexInitParams p = { .width = (u16)(1 << ((b[2] & 7) + 3)), .height = (u16)(1 << (((b[2] >> 3) & 7) + 3)),
	                        .maxLevel = 0, .format = (GPU_TEXCOLOR)b[3], .type = GPU_TEX_2D, .onVram = false };
	if (!outSize || !C3D_TexInitWithParams(tex, NULL, p))
		return false;
	if (tex->size != outSize) {
		__real_C3D_TexDelete(tex);
		return false;
	}
	while (decodesPending() && (gJobsQueued - gJobsFinished == DECODE_JOBS || gJobBytes + size > DECODE_BYTES))
		finishJob();
	DecodeJob* j = &gJobs[gJobsQueued % DECODE_JOBS];
	*j = (DecodeJob){ file, size, b + head + 4, size - head - 4, tex, outSize, top && tex->fmt == GPU_L8 ? top : NULL,
	                  false };
	gJobsQueued++;
	gJobBytes += size;
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
	LightSemaphore_Release(&gJobReady, 1);
	return true;
}

bool dataLoadTexture(const char* rel, C3D_Tex* tex) { return dataLoadTextureTop(rel, tex, NULL); }

bool dataLoadTextureTop(const char* rel, C3D_Tex* tex, uint8_t* top)
{
	if (top)
		*top = 255;
	// (the file read whole, then decoded from memory: tex3ds's stdio import reads it a little at a time, each read an
	// SD card access of its own)
	size_t size;
	void* file = dataReadFile(rel, &size);
	if (!file)
		return false;
	// (an Old 3DS: a stage's in video memory while there's room, beyond what a screen's render target takes, as the
	// stereoscopic 3D's second one would; else, and on a New 3DS, in the linear heap)
	bool vram = gVideoMemory && !dataIsNew3DS() && vramSpaceFree() > 768 * 1024;
	if (gDecodeOn && !vram && queueT3x(file, size, tex, top)) {
		C3D_TexSetFilter(tex, GPU_NEAREST, GPU_NEAREST);
		return true;
	}
	bool ok = loadT3x(file, size, tex, vram, top) || (vram && loadT3x(file, size, tex, false, top));
	if (!ok) {
		Tex3DS_Texture t3x = Tex3DS_TextureImport(file, size, tex, NULL, vram);
		if (!t3x && vram)
			t3x = Tex3DS_TextureImport(file, size, tex, NULL, false);
		if (t3x)
			Tex3DS_TextureFree(t3x);
		ok = t3x != NULL;
		uintptr_t at = (uintptr_t)tex->data;
		if (ok && top && tex->fmt == GPU_L8 && !(at >= OS_VRAM_VADDR && at < OS_VRAM_VADDR + OS_VRAM_SIZE))
			*top = highestIndex(tex->data, tex->size);
	}
	free(file);
	if (!ok)
		return false;
	C3D_TexSetFilter(tex, GPU_NEAREST, GPU_NEAREST);
	return true;
}
