// Old 3DS memory-mode test: the memory mode the system gave this title (its .rsf's SystemMode), and how much
// graphics (linear) memory and regular heap it can actually allocate. Build: tools/o3ds_memtest/build.sh.
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>

// (as the game: a 16 MB heap, the rest of the application memory the linear heap, for graphics and sound)
u32 __ctru_heap_size = 16 * 1024 * 1024;

#ifndef MODE_NAME
#define MODE_NAME "?"
#endif

static const char* memTypeName(u32 t)
{
	static const char* const names[] = { "0: 64MB (Prod)", "1: ?", "2: 96MB (Dev1)", "3: 80MB (Dev2)", "4: 72MB (Dev3)",
	                                     "5: 32MB (Dev4)", "6: N3DS 124MB", "7: N3DS 178MB", "8: N3DS 124MB (dev)" };
	return t < sizeof(names) / sizeof(names[0]) ? names[t] : "unknown";
}

// Allocates blocks (1 MB, then 64 KB) until none fit; frees them; returns the total
static size_t probe(void* (*alloc)(size_t), void (*release)(void*))
{
	static void* blocks[4096];
	int n = 0;
	size_t total = 0;
	const size_t sizes[] = { 1024 * 1024, 64 * 1024 };
	for (int s = 0; s < 2; s++)
		while (n < 4096) {
			void* p = alloc(sizes[s]);
			if (!p)
				break;
			blocks[n++] = p;
			total += sizes[s];
		}
	while (n > 0)
		release(blocks[--n]);
	return total;
}

static void* heapAlloc(size_t n) { return malloc(n); }

int main(void)
{
	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);

	const double MB = 1048576.0;
	bool n3ds = false;
	APT_CheckNew3DS(&n3ds);
	printf("TMN3DS Old 3DS memory test\n");
	printf("built for: %s\n\n", MODE_NAME);
	printf("console:      %s\n", n3ds ? "New 3DS" : "Old 3DS");
	printf("memory mode:  %s\n", memTypeName(osGetApplicationMemType()));
	printf("APPLICATION:  %.1f MB\n", osGetMemRegionSize(MEMREGION_APPLICATION) / MB);
	printf("  used:       %.1f MB\n", osGetMemRegionUsed(MEMREGION_APPLICATION) / MB);
	printf("heap:         %.1f MB\n", envGetHeapSize() / MB);
	printf("linear heap:  %.1f MB\n\n", envGetLinearHeapSize() / MB);
	printf("probing...\n");
	gfxFlushBuffers();
	gfxSwapBuffers();
	gspWaitForVBlank();

	size_t linear = probe(linearAlloc, linearFree);
	size_t heap = probe(heapAlloc, free);
	printf("linear allocated: %.1f MB\n", linear / MB);
	printf("heap allocated:   %.1f MB\n\n", heap / MB);
	printf("(TMN3DS on a New 3DS: ~100 MB linear)\n\n");
	printf("Take a photo, then START to exit.\n");

	while (aptMainLoop()) {
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gfxFlushBuffers();
		gfxSwapBuffers();
		gspWaitForVBlank();
	}
	gfxExit();
	return 0;
}
