// citro3d's work for every draw call, made cheaper (the Makefile's --wrap): the same GPU commands, word for word.
// Each draw call wrote ~20 one-word commands through libctru's general packet writer and scanned citro3d's 2 x 96
// uniform dirty flags a byte at a time, nearly always to find none.
#include <3ds.h>
#include <citro3d.h>
#include <string.h>

// ---- GPUCMD_Add: a one-word write as libctru's makes it (the word, then the header: its length bits 0), without
// its packet loop; anything else is libctru's ----

void __real_GPUCMD_Add(u32 header, const u32* param, u32 paramlength);

void __wrap_GPUCMD_Add(u32 header, const u32* param, u32 paramlength)
{
	u32 at = gpuCmdBufOffset;
	if (paramlength <= 1 && param && gpuCmdBuf && at + 2 <= gpuCmdBufSize) {
		gpuCmdBuf[at] = *param;
		gpuCmdBuf[at + 1] = header;
		gpuCmdBufOffset = at + 2;
		return;
	}
	__real_GPUCMD_Add(header, param, paramlength);
}

// ---- C3D_UpdateUniforms: nothing to send while none of a shader type's uniforms is dirty and citro3d has no shader
// constants waiting for it. Those wait in its own flag, set only by the three functions below (called from its
// C3D_BindProgram and its HOME menu hook) and cleared by C3D_UpdateUniforms, so they're followed here (as citro3d
// 1.7.1's uniforms.c has it: if citro3d is updated, check it still does). ----

void __real_C3D_UpdateUniforms(GPU_SHADER_TYPE type);
void __real_C3Di_LoadShaderUniforms(shaderInstance_s* si);
void __real_C3Di_ClearShaderUniforms(GPU_SHADER_TYPE type);
void __real_C3Di_DirtyUniforms(GPU_SHADER_TYPE type);

static bool gMaybeWaiting[2] = { true, true }; // (per type: until its next real update)

void __wrap_C3Di_LoadShaderUniforms(shaderInstance_s* si)
{
	gMaybeWaiting[0] = gMaybeWaiting[1] = true;
	__real_C3Di_LoadShaderUniforms(si);
}

void __wrap_C3Di_ClearShaderUniforms(GPU_SHADER_TYPE type)
{
	gMaybeWaiting[0] = gMaybeWaiting[1] = true;
	__real_C3Di_ClearShaderUniforms(type);
}

void __wrap_C3Di_DirtyUniforms(GPU_SHADER_TYPE type)
{
	gMaybeWaiting[0] = gMaybeWaiting[1] = true;
	__real_C3Di_DirtyUniforms(type);
}

void __wrap_C3D_UpdateUniforms(GPU_SHADER_TYPE type)
{
	int t = type == GPU_GEOMETRY_SHADER;
	if (!gMaybeWaiting[t]) {
		// (citro3d's object keeps these 4-byte aligned; 96 and 4 flags a type)
		const u32* fv = (const u32*)(const void*)C3D_FVUnifDirty[t];
		u32 dirty;
		memcpy(&dirty, C3D_IVUnifDirty[t], 4);
		dirty |= C3D_BoolUnifsDirty[t];
		for (int i = 0; i < C3D_FVUNIF_COUNT / 4; i++)
			dirty |= fv[i];
		if (!dirty)
			return;
	}
	__real_C3D_UpdateUniforms(type);
	gMaybeWaiting[t] = false;
}
