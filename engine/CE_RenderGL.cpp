#ifdef _gl
/**
 * OpenGL Renderer for Carnivores
 *
 * Replaces the completed DX9 renderer (CE_RenderDX9.cpp, kept out of
 * the build) with an OpenGL implementation using only OpenGL 1.x
 * immediate mode / vertex arrays, so the same renderer code can be
 * carried to a future Linux port without Vulkan. Reuses the same
 * camera-space transforms and data flow as the software renderer
 * (CE_RenderSoft.cpp) and the DX9 version:
 *   - ground tiles from VMap (PreCashGroundModel), textured per tile
 *   - water from VMap2 (semi-transparent)
 *   - static objects via an ORList queue, characters/ship via a
 *     character render list built like the software renderer's
 *   - models transformed per-vertex (yaw al, pitch bt, camera-relative
 *     offset), projected with a frustum matching CameraW/CameraH
 *   - HUD pictures and near models in screen-space ortho mode; GDI
 *     text drawn into the shared DIB (PrintText) is presented as an
 *     alpha overlay texture, since the common HUD code draws text
 *     there for every renderer
 */

#ifdef _linux
#include <SDL2/SDL.h>
#ifdef CARN_GLES
#include <GLES3/gl3.h>   // OpenGL ES 3.0 (ARM handhelds, KMSDRM)
#else
#include <GL/gl.h>   // before hunt.h: Hunt.h #defines pi, which gl.h uses as a parameter name
#endif
#include "Hunt.h"
#else
#include <windows.h> // must precede gl.h (defines WINGDIAPI/APIENTRY)
#include <gl/gl.h>   // before hunt.h: Hunt.h #defines pi, which gl.h uses as a parameter name
#include "Hunt.h"
#endif
#include <vector>
#include <algorithm>
#include <string.h>
#include <math.h>
#pragma comment (lib, "opengl32.lib")

#define D3DCOLOR_ARGB(a,r,g,b) ((DWORD)(((a)<<24)|((r)<<16)|((g)<<8)|(b)))
#define D3DCOLOR_XRGB(r,g,b) ((DWORD)(0xFF000000u|((r)<<16)|((g)<<8)|(b)))

#define SCREEN_WIDTH  1024
#define SCREEN_HEIGHT 768

// MSVC's gl.h is GL 1.1 (no GL_CLAMP_TO_EDGE); ES headers have it.
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

static HDC g_glHdc = NULL;
static HGLRC g_glRc = NULL;

// Common GDI text (CE_Interface.cpp) takes (text, x, y, color); this
// file's HUD helpers use (x, y, text, color) like the software renderer.
void PrintText(LPSTR s, int x, int y, int rgb);
static void DxPrintText(int x, int y, LPSTR s, int rgb) { PrintText(s, x, y, rgb); }
bool TestBool;
int zs;

//================ OpenGL implementation helpers =================

struct DxVtx {
	float x, y, z;
	DWORD diffuse; // ARGB bytes in memory order B,G,R,A (GL_RGBA ubyte)
	float u, v;
};

static std::vector<DxVtx> g_batch;
static GLuint g_batchTex = 0;
static int g_batchAlphaMode = 0; // 0 opaque, 1 alpha blend, 2 alpha test
static BOOL g_batchNear = FALSE;   // projection mode currently applied
static BOOL g_zEnabled = TRUE;

// Start "set" so the first DxSetNearProj(FALSE) actually applies the
// world projection instead of early-returning on the initial value.
static BOOL g_projNearSet = TRUE;

static DWORD DxGray(int light, int alpha = 255)
{
	int l = light; if (l < 0) l = 0; if (l > 255) l = 255;
	return D3DCOLOR_ARGB(alpha, l, l, l);
}

// GL_UNSIGNED_BYTE RGBA uploads expect R first in memory, while our
// DWORD colors are ARGB (memory B,G,R,A on little-endian). Swap R/B.
static DWORD DxSwapRB(DWORD c)
{
	return (c & 0xFF00FF00) | ((c & 0xFF) << 16) | ((c >> 16) & 0xFF);
}

#ifdef CARN_GLES
// ---- OpenGL ES backend state ----
// The desktop path uses fixed-function GL (matrix stack, client
// states, alpha test, immediate mode pockets). ES has none of
// that, so the same DxVtx batches are drawn with one shader
// program: CPU-side projection matrix uniform (view is identity,
// exactly like the desktop path), client-side vertex/TEX/color
// attributes, and alpha-test emulated with discard. A 1x1 white
// texture stands in for untextured draws.
static GLuint g_esProg = 0;
static GLint g_uProj = -1, g_uTex = -1, g_uAlphaTest = -1, g_uAlphaRef = -1;
static float g_projMat[16];
static GLuint g_whiteTex = 0;

static void DxMatOrtho(float* m, float l, float r, float b, float t, float n, float f)
{
	memset(m, 0, 16 * sizeof(float));
	m[0] = 2.0f / (r - l);
	m[5] = 2.0f / (t - b);
	m[10] = -2.0f / (f - n);
	m[12] = -(r + l) / (r - l);
	m[13] = -(t + b) / (t - b);
	m[14] = -(f + n) / (f - n);
	m[15] = 1.0f;
}

static void DxMatFrustum(float* m, float l, float r, float b, float t, float n, float f)
{
	memset(m, 0, 16 * sizeof(float));
	m[0] = 2.0f * n / (r - l);
	m[5] = 2.0f * n / (t - b);
	m[8] = (r + l) / (r - l);
	m[9] = (t + b) / (t - b);
	m[10] = -(f + n) / (f - n);
	m[11] = -1.0f;
	m[14] = -2.0f * f * n / (f - n);
}

static void DxESSetPointers(const DxVtx* base)
{
	const char* p = (const char*)base;
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(DxVtx), p + 0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(DxVtx), p + 16);
	glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(DxVtx), p + 12);
}

static BOOL DxGLInitES()
{
	static const char* vs =
		"attribute vec3 aPos;\n"
		"attribute vec2 aTex;\n"
		"attribute vec4 aColor;\n"
		"uniform mat4 uProj;\n"
		"varying vec2 vTex;\n"
		"varying vec4 vColor;\n"
		"void main(){ vTex = aTex; vColor = aColor; gl_Position = uProj * vec4(aPos, 1.0); }\n";
	static const char* fs =
		"precision mediump float;\n"
		"uniform sampler2D uTex;\n"
		"uniform int uAlphaTest;\n"
		"uniform float uAlphaRef;\n"
		"varying vec2 vTex;\n"
		"varying vec4 vColor;\n"
		"void main(){ vec4 c = texture2D(uTex, vTex) * vColor;\n"
		"  if (uAlphaTest != 0 && c.a < uAlphaRef) discard;\n"
		"  gl_FragColor = c; }\n";
	GLuint vsh = glCreateShader(GL_VERTEX_SHADER);
	glShaderSource(vsh, 1, &vs, NULL);
	glCompileShader(vsh);
	GLuint fsh = glCreateShader(GL_FRAGMENT_SHADER);
	glShaderSource(fsh, 1, &fs, NULL);
	glCompileShader(fsh);
	g_esProg = glCreateProgram();
	glAttachShader(g_esProg, vsh);
	glAttachShader(g_esProg, fsh);
	glBindAttribLocation(g_esProg, 0, "aPos");
	glBindAttribLocation(g_esProg, 1, "aTex");
	glBindAttribLocation(g_esProg, 2, "aColor");
	glLinkProgram(g_esProg);
	glDeleteShader(vsh);
	glDeleteShader(fsh);
	GLint linked = GL_FALSE;
	glGetProgramiv(g_esProg, GL_LINK_STATUS, &linked);
	if (!linked) {
		char buf[256];
		GLsizei len = 0;
		glGetProgramInfoLog(g_esProg, sizeof(buf) - 1, &len, buf);
		PrintLog("[GL] ES shader link failed\n");
		PrintLog(buf);
		return FALSE;
	}
	glUseProgram(g_esProg);
	g_uProj = glGetUniformLocation(g_esProg, "uProj");
	g_uTex = glGetUniformLocation(g_esProg, "uTex");
	g_uAlphaTest = glGetUniformLocation(g_esProg, "uAlphaTest");
	g_uAlphaRef = glGetUniformLocation(g_esProg, "uAlphaRef");
	glUniform1i(g_uTex, 0);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glEnableVertexAttribArray(2);
	// 1x1 white texture for untextured draws (fade quad, blood discs).
	glGenTextures(1, &g_whiteTex);
	glBindTexture(GL_TEXTURE_2D, g_whiteTex);
	unsigned char white[4] = { 255, 255, 255, 255 };
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
	PrintLog("[GL] OpenGL ES program ready\n");
	return TRUE;
}
#endif

static void DxFlushRhwBatch(); // defined with RenderNearModel below

static void DxFlushBatch()
{
	if (g_batch.empty() || !g_glRc) { g_batch.clear(); return; }
	glBindTexture(GL_TEXTURE_2D, g_batchTex);
	if (g_batchAlphaMode == 1) {
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}
#ifdef CARN_GLES
	if (g_batchAlphaMode == 2) {
		glUniform1i(g_uAlphaTest, 1);
		glUniform1f(g_uAlphaRef, 128.0f / 255.0f);
	} else {
		glUniform1i(g_uAlphaTest, 0);
	}
	DxESSetPointers(&g_batch[0]);
	glDrawArrays(GL_TRIANGLES, 0, (GLsizei)g_batch.size());
#else
	if (g_batchAlphaMode == 2) {
		glEnable(GL_ALPHA_TEST);
		glAlphaFunc(GL_GEQUAL, 128.0f / 255.0f);
	} else {
		glDisable(GL_ALPHA_TEST);
	}
	glEnableClientState(GL_VERTEX_ARRAY);
	glEnableClientState(GL_TEXTURE_COORD_ARRAY);
	glEnableClientState(GL_COLOR_ARRAY);
	glVertexPointer(3, GL_FLOAT, sizeof(DxVtx), &g_batch[0].x);
	glTexCoordPointer(2, GL_FLOAT, sizeof(DxVtx), &g_batch[0].u);
	glColorPointer(4, GL_UNSIGNED_BYTE, sizeof(DxVtx), &g_batch[0].diffuse);
	glDrawArrays(GL_TRIANGLES, 0, (GLsizei)g_batch.size());
	glDisableClientState(GL_COLOR_ARRAY);
	glDisableClientState(GL_TEXTURE_COORD_ARRAY);
	glDisableClientState(GL_VERTEX_ARRAY);
#endif
	glDisable(GL_BLEND);
#ifndef CARN_GLES
	glDisable(GL_ALPHA_TEST);
#endif
	g_batch.clear();
	g_batchTex = 0;
	g_batchAlphaMode = 0;
}

static void DxSetNearProj(BOOL nearMode)
{
	if (!g_glRc) return;
	if (g_projNearSet == nearMode) return;
	DxFlushBatch();
#ifdef CARN_GLES
	// CPU projection matrix uploaded as a uniform (the desktop
	// path below uses the fixed-function matrix stack).
	if (nearMode) {
		DxMatOrtho(g_projMat, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 0, -1, 1);
	} else {
		float nearP = 16.0f;
		float right = nearP * (float)VideoCX / (float)CameraW;
		float top = nearP * (float)VideoCY / (float)CameraH;
		DxMatFrustum(g_projMat, -right, right, -top, top, nearP, 120000.0f);
	}
	if (g_uProj >= 0) glUniformMatrix4fv(g_uProj, 1, GL_FALSE, g_projMat);
	g_projNearSet = nearMode;
#else
	glMatrixMode(GL_PROJECTION);
	glLoadIdentity();
	if (nearMode) {
		// Screen-space ortho (top-left origin, y down) for HUD-style
		// draws; near models themselves use the RHW-style batch below.
		glOrtho(0, SCREEN_WIDTH, SCREEN_HEIGHT, 0, -1, 1);
	} else {
		// Match the software/DX9 projection: sx = VideoCX + x/(-z)*CameraW
		// => frustum half-width at near plane = near * VideoCX / CameraW.
		float nearP = 16.0f;
		float right = nearP * (float)VideoCX / (float)CameraW;
		float top = nearP * (float)VideoCY / (float)CameraH;
		glFrustum(-right, right, -top, top, nearP, 120000.0f);
	}
	glMatrixMode(GL_MODELVIEW);
	glLoadIdentity();
	g_projNearSet = nearMode;
#endif
}

static void DxPushTri(GLuint tex, int alphaMode, const DxVtx& a, const DxVtx& b, const DxVtx& c)
{
	if (!tex) return;
	if (tex != g_batchTex || alphaMode != g_batchAlphaMode || g_batch.size() > 60000) DxFlushBatch();
	g_batchTex = tex;
	g_batchAlphaMode = alphaMode;
	DxVtx aa = a, bb = b, cc = c;
	aa.diffuse = DxSwapRB(aa.diffuse);
	bb.diffuse = DxSwapRB(bb.diffuse);
	cc.diffuse = DxSwapRB(cc.diffuse);
	g_batch.push_back(aa);
	g_batch.push_back(bb);
	g_batch.push_back(cc);
}

// Near-plane clipping in camera space: keep the part of a triangle with
// z <= planeZ (planeZ is negative, e.g. -64 for world space where the
// camera looks down -z). Without this, triangles crossing the near
// plane were either discarded wholesale (holes in the ground right
// under the camera, chunks missing from close dinos/props) or, in the
// software renderer, polygon-clipped by DrawTPlaneClip.
struct DxClipVtx { float x, y, z, u, v, li, al; };
static int DxClipNearPlane(const DxClipVtx* in, int n, float planeZ, DxClipVtx* out)
{
	int m = 0;
	for (int i = 0; i < n; i++) {
		const DxClipVtx& cur = in[i];
		const DxClipVtx& nxt = in[(i + 1) % n];
		BOOL curIn = cur.z <= planeZ;
		BOOL nxtIn = nxt.z <= planeZ;
		if (curIn) out[m++] = cur;
		if (curIn != nxtIn) {
			float t = (planeZ - cur.z) / (nxt.z - cur.z);
			DxClipVtx ip;
			ip.x = cur.x + (nxt.x - cur.x) * t;
			ip.y = cur.y + (nxt.y - cur.y) * t;
			ip.z = planeZ;
			ip.u = cur.u + (nxt.u - cur.u) * t;
			ip.v = cur.v + (nxt.v - cur.v) * t;
			ip.li = cur.li + (nxt.li - cur.li) * t;
			ip.al = cur.al + (nxt.al - cur.al) * t;
			out[m++] = ip;
		}
	}
	return m;
}

// ---- texture creation/cache ----
// fmt: 0 = game 565-shifted WORDs (post-DATASHIFT model/ground textures)
//      1 = 555 RGB WORDs (SkyPic, not DATASHIFTed)
//      2 = TGA BGR555 WORDs (16-bit TGA pictures)
struct DxTexEntry { const void* src; int w, h, fmt; GLuint tex; DWORD hash; };
static DxTexEntry g_texCache[2048];
static int g_texCacheCount = 0;

static DWORD DxConvertPixel(WORD w, int fmt)
{
	int r, g, b, a = 255;
	if (fmt == 1) {          // 555 RGB
		r = (w >> 10) & 31; g = (w >> 5) & 31; b = w & 31;
	} else if (fmt == 5) {   // generated map pixels: plain 555
		// (GenerateMapImage already shifted DATASHIFTed texels back
		// with >>1, and _gl builds no longer OR in the alpha flag).
		r = (w >> 10) & 31; g = (w >> 5) & 31; b = w & 31;
	} else if (fmt == 4) {   // 565 (16-bit TGA pictures / generated map pixels)
		r = (w >> 11) & 31; g = (w >> 5) & 63; b = w & 31;
		return D3DCOLOR_ARGB(a, (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2));
	} else if (fmt == 2) {   // 16-bit TGA pictures are RGB555 (+attr bit15);
		// generated map pixels are also written as RGB555 HiColor.
		r = (w >> 10) & 31; g = (w >> 5) & 31; b = w & 31;
	} else {
		// Game textures are stored 555, DATASHIFTed (*2) at load into
		// 565 layout (bit15 = red MSB, not an alpha bit: _gl builds
		// skip ApplyAlphaFlags()/GenerateAlphaFlags() like _soft).
		// Shift back by one to recover the original 555, extracting
		// all five red bits. (The previous &0x7FFF mask dropped the
		// red MSB, turning saturated reds (r>=16: browns, compass
		// dial, dino hides) cyan-blue.)
		// fmt 3 additionally treats texel 0 as transparent, matching
		// the software renderer's alpha handling for foliage/BMPs.
		if (fmt == 3 && w == 0) a = 0;
		w = (WORD)(w >> 1);
		r = (w >> 10) & 31; g = (w >> 5) & 31; b = w & 31;
	}
	return D3DCOLOR_ARGB(a, (r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2));
}

// Sampled content fingerprint for cache entries: source buffers are
// heap-freed/reallocated across area/target restarts, and a recycled
// pointer with identical dimensions would otherwise hit a stale GL
// texture from the previous hunt.
static DWORD DxTexHash(const WORD* s, int words)
{
	if (!s || words <= 0) return 0;
	DWORD hh = 2166136261u ^ (DWORD)words;
	int cnt = words < 32 ? words : 32;
	for (int i = 0; i < cnt; i++) {
		int idx = (int)((long long)i * words / cnt);
		hh = (hh ^ s[idx]) * 16777619u;
	}
	return hh;
}

static GLuint DxGetTexture(const void* src, int w, int h, int fmt, int srcWords)
{
	if (!g_glRc || !src || w <= 0 || h <= 0) return 0;
	DWORD hash = DxTexHash((const WORD*)src, srcWords > 0 ? srcWords : w * h);
	for (int i = 0; i < g_texCacheCount; i++)
		if (g_texCache[i].src == src && g_texCache[i].w == w && g_texCache[i].h == h && g_texCache[i].fmt == fmt && g_texCache[i].hash == hash)
			return g_texCache[i].tex;
	GLuint tex = 0;
	glGenTextures(1, &tex);
	if (!tex) {
		PrintLog("[GL] glGenTextures failed\n");
		return 0;
	}
	{
		const WORD* s = (const WORD*)src;
		int rows = h;
		if (srcWords > 0) { int avail = srcWords / w; if (avail < rows) rows = avail; }
		std::vector<DWORD> pixels((size_t)w * h, 0xFF000000);
		for (int y = 0; y < rows; y++)
			for (int x = 0; x < w; x++)
				pixels[(size_t)y * w + x] = DxSwapRB(DxConvertPixel(s[y * w + x], fmt));
		glBindTexture(GL_TEXTURE_2D, tex);
		// Ground textures (fmt 0) are seamless tiles sampled per tile
		// with the level chosen by distance (DataA/B/C, like the
		// software/D3D renderers): REPEAT wrap hides the border and
		// filtering stays plain LINEAR - derivative-based mip
		// selection breaks at tile borders (UV resets there) and
		// drew a dark grid over the whole terrain.
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, fmt == 0 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, fmt == 0 ? GL_REPEAT : GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, &pixels[0]);
		// Mipmaps (distance minification without them shimmers and can
		// tint distant models blue-grey). glGenerateMipmap is GL 3.0;
		// fetch via wglGetProcAddress and fall back to plain LINEAR.
#ifdef CARN_GLES
		if (fmt != 0) {
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
			glGenerateMipmap(GL_TEXTURE_2D);
			if (glGetError() != GL_NO_ERROR) {
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				glGetError();
			}
		}
#else
		typedef void (WINAPI * PFNGENERATEMIPMAPPROC)(GLenum target);
		static PFNGENERATEMIPMAPPROC pGenMipmap = NULL;
		static BOOL triedGenMipmap = FALSE;
		if (!triedGenMipmap) {
			triedGenMipmap = TRUE;
			pGenMipmap = (PFNGENERATEMIPMAPPROC)wglGetProcAddress("glGenerateMipmap");
		}
		if (pGenMipmap && fmt != 0) {
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
			pGenMipmap(GL_TEXTURE_2D);
			if (glGetError() != GL_NO_ERROR) {
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				glGetError();
			}
		}
#endif
	}
	if (fmt == 3 && (w != 256 || h != 256)) {
		char buf[160];
		wsprintf(buf, "[GL] model texture %dx%d (srcWords=%d)\n", w, h, srcWords);
		PrintLog(buf);
	}
	if (g_texCacheCount < 2048) {
		g_texCache[g_texCacheCount].src = src;
		g_texCache[g_texCacheCount].w = w;
		g_texCache[g_texCacheCount].h = h;
		g_texCache[g_texCacheCount].fmt = fmt;
		g_texCache[g_texCacheCount].tex = tex;
		g_texCache[g_texCacheCount].hash = hash;
		g_texCacheCount++;
	}
	return tex;
}

static GLuint DxModelTexture(TModel* m)
{
	if (!m || !m->lpTexture) return NULL;
	int texH = m->TextureHeight;
	int words = m->TextureSize / 2;
	int texW = 256;
	if (texH > 0 && words > 0) texW = words / texH;
	if (texW <= 0 || texW > 1024) texW = 256;
	if (texH <= 0 || texH > 1024) texH = 256;
	return DxGetTexture(m->lpTexture, texW, texH, 3, words);
}

static GLuint DxGroundTexture(TEXTURE* t)
{
	if (!t) return NULL;
	return DxGetTexture(t->DataA, 128, 128, 0, 128 * 128);
}

// Pre-generated mip levels of a ground texture (DataB 64x64, DataC
// 32x32), selected by tile distance like the software renderer
// (ProcessMap ts thresholds) instead of GL derivative mip selection.
static GLuint DxGroundTextureLevel(TEXTURE* t, int level)
{
	if (!t) return NULL;
	if (level <= 0) return DxGetTexture(t->DataA, 128, 128, 0, 128 * 128);
	if (level == 1) return DxGetTexture(t->DataB, 64, 64, 0, 64 * 64);
	return DxGetTexture(t->DataC, 32, 32, 0, 32 * 32);
}

static GLuint DxPictureTexture(TPicture& pic)
{
	if (!pic.lpImage || pic.W <= 0 || pic.H <= 0) return 0;
	if (&pic == &MapPic) {
		// MapPic mixes two pixel formats in one buffer: the TGA frame
		// (raw RGB555) and the generated map center (written from
		// DATASHIFTed texture texels, recovered with the fmt0 path).
		// Convert per-region (generate rect is at +11,+23 size 256x256).
		// GenerateMapImage rewrites this buffer per area, so key the
		// cache entry on a full-content hash and re-upload on change.
		DWORD fullHash = 2166136261u;
		for (int i = 0; i < pic.W * pic.H; i++)
			fullHash = (fullHash ^ pic.lpImage[i]) * 16777619u;
		for (int i = 0; i < g_texCacheCount; i++)
			if (g_texCache[i].src == pic.lpImage && g_texCache[i].fmt == 99) {
				if (g_texCache[i].hash == fullHash)
					return g_texCache[i].tex;
				glDeleteTextures(1, &g_texCache[i].tex);
				g_texCache[i] = g_texCache[--g_texCacheCount];
				break;
			}
		GLuint tex = 0;
		glGenTextures(1, &tex);
		if (!tex) return 0;
		std::vector<DWORD> pixels((size_t)pic.W * pic.H, 0xFF000000);
		for (int y = 0; y < pic.H; y++)
			for (int x = 0; x < pic.W; x++) {
				WORD w = pic.lpImage[(size_t)y * pic.W + x];
				BOOL generated = (x >= 11 && x < 11 + 256 && y >= 23 && y < 23 + 256);
				pixels[(size_t)y * pic.W + x] = DxSwapRB(DxConvertPixel(w, generated ? 5 : 1));
			}
		glBindTexture(GL_TEXTURE_2D, tex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, pic.W, pic.H, 0, GL_RGBA, GL_UNSIGNED_BYTE, &pixels[0]);
		if (g_texCacheCount < 2048) {
			g_texCache[g_texCacheCount].src = pic.lpImage;
			g_texCache[g_texCacheCount].w = pic.W;
			g_texCache[g_texCacheCount].h = pic.H;
			g_texCache[g_texCacheCount].fmt = 99;
			g_texCache[g_texCacheCount].tex = tex;
			g_texCache[g_texCacheCount].hash = fullHash;
			g_texCacheCount++;
		}
		return tex;
	}
	// TGA pictures are RGB555 unless HARD3D build pre-converted them.
	return DxGetTexture(pic.lpImage, pic.W, pic.H, HARD3D ? 0 : 1, pic.W * pic.H);
}

// RHW textured quad (screen space), used for HUD pictures and text overlay
struct DxRhwVtx { float x, y, z, rhw; DWORD diffuse; float u, v; };
static void DxDrawRhwQuad(GLuint tex, float x0, float y0, float x1, float y1, DWORD diffuse, BOOL alpha)
{
	if (!g_glRc || !tex) return;
	DxFlushBatch();
	DxFlushRhwBatch();
	DxSetNearProj(TRUE); // screen-space ortho
#ifdef CARN_GLES
	{
		DWORD cd = DxSwapRB(diffuse);
		DxVtx q[6] = {
			{ x0, y0, 0.f, cd, 0.f, 0.f }, { x1, y0, 0.f, cd, 1.f, 0.f }, { x0, y1, 0.f, cd, 0.f, 1.f },
			{ x1, y0, 0.f, cd, 1.f, 0.f }, { x1, y1, 0.f, cd, 1.f, 1.f }, { x0, y1, 0.f, cd, 0.f, 1.f },
		};
		glBindTexture(GL_TEXTURE_2D, tex);
		glUniform1i(g_uAlphaTest, 0);
		glDisable(GL_DEPTH_TEST);
		if (alpha) {
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		} else {
			glDisable(GL_BLEND);
		}
		DxESSetPointers(q);
		glDrawArrays(GL_TRIANGLES, 0, 6);
		glDisable(GL_BLEND);
		if (g_zEnabled) glEnable(GL_DEPTH_TEST);
		DxSetNearProj(FALSE);
		return;
	}
#else
	glBindTexture(GL_TEXTURE_2D, tex);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_ALPHA_TEST);
	if (alpha) {
		glEnable(GL_BLEND);
		glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	} else {
		glDisable(GL_BLEND);
	}
	glColor4ub((GLubyte)((diffuse >> 16) & 255), (GLubyte)((diffuse >> 8) & 255), (GLubyte)(diffuse & 255), (GLubyte)((diffuse >> 24) & 255));
	glBegin(GL_TRIANGLE_STRIP);
	glTexCoord2f(0, 0); glVertex2f(x0, y0);
	glTexCoord2f(1, 0); glVertex2f(x1, y0);
	glTexCoord2f(0, 1); glVertex2f(x0, y1);
	glTexCoord2f(1, 1); glVertex2f(x1, y1);
	glEnd();
	glColor4f(1, 1, 1, 1);
	glDisable(GL_BLEND);
	if (g_zEnabled) glEnable(GL_DEPTH_TEST);
	DxSetNearProj(FALSE);
#endif
}

// ---- model rendering ----
// Transform like the software renderer: yaw al, pitch bt, offset (x0,y0,z0)
// in camera space (forward = -z). nearMode flips to the near-model
// convention (forward = +z, mirrored x/y) used by RenderNearModel.
static void DxRenderModelCommon(TModel* m, float x0, float y0, float z0, int light, float al, float bt, BOOL nearMode)
{
	if (!m || !m->lpTexture) return;
	GLuint tex = DxModelTexture(m);
	if (!tex) return;
	int texW = 256, texH = 256;
	{
		int words = m->TextureSize / 2;
		if (m->TextureHeight > 0 && words > 0) texW = words / m->TextureHeight;
		if (texW <= 0 || texW > 1024) texW = 256;
		if (m->TextureHeight > 0 && m->TextureHeight <= 1024) texH = m->TextureHeight;
	}
	// Near models use the same RH world projection after the x/z flip
	// in the transform below (their screen formula is equivalent).
	DxSetNearProj(nearMode);
	float ca = (float)cos(al), sa = (float)sin(al);
	float cb = (float)cos(bt), sb = (float)sin(bt);
	static Vector3d tv[1024];
	int vc = m->VCount; if (vc > 1024) vc = 1024; if (vc < 0) vc = 0;
	for (int s = 0; s < vc; s++) {
		float rx = (m->gVertex[s].x * ca + m->gVertex[s].z * sa) + x0;
		float vz = m->gVertex[s].z * ca - m->gVertex[s].x * sa;
		float ry = (m->gVertex[s].y * cb - vz * sb) + y0;
		float rz = (vz * cb + m->gVertex[s].y * sb) + z0;
		if (nearMode) { tv[s].x = rx; tv[s].y = ry; tv[s].z = -rz; }
		else { tv[s].x = rx; tv[s].y = ry; tv[s].z = rz; }
	}
	DWORD diff = DxGray(light);
	for (int f = 0; f < m->FCount; f++) {
		TFace* fp = &m->gFace[f];
		if (fp->v1 < 0 || fp->v2 < 0 || fp->v3 < 0 || fp->v1 >= vc || fp->v2 >= vc || fp->v3 >= vc) continue;
		const Vector3d& A = tv[fp->v1]; const Vector3d& B = tv[fp->v2]; const Vector3d& C = tv[fp->v3];
		if (nearMode) {
			// Legacy path (unused: RenderNearModel has its own batch).
			if (A.z < 16 || B.z < 16 || C.z < 16) continue;
			DxVtx va, vb, vc2;
			va.x = A.x; va.y = A.y; va.z = A.z; va.diffuse = diff; va.u = fp->tax / texW; va.v = fp->tay / texH;
			vb.x = B.x; vb.y = B.y; vb.z = B.z; vb.diffuse = diff; vb.u = fp->tbx / texW; vb.v = fp->tby / texH;
			vc2.x = C.x; vc2.y = C.y; vc2.z = C.z; vc2.diffuse = diff; vc2.u = fp->tcx / texW; vc2.v = fp->tcy / texH;
			DxPushTri(tex, 2, va, vb, vc2);
		} else {
			// Clip against the near plane so close faces are not lost
			// wholesale (holes in dinos/props right at the camera).
			DxClipVtx in[3];
			in[0].x = A.x; in[0].y = A.y; in[0].z = A.z; in[0].u = fp->tax / texW; in[0].v = fp->tay / texH; in[0].li = 0; in[0].al = 255;
			in[1].x = B.x; in[1].y = B.y; in[1].z = B.z; in[1].u = fp->tbx / texW; in[1].v = fp->tby / texH; in[1].li = 0; in[1].al = 255;
			in[2].x = C.x; in[2].y = C.y; in[2].z = C.z; in[2].u = fp->tcx / texW; in[2].v = fp->tcy / texH; in[2].li = 0; in[2].al = 255;
			DxClipVtx clipped[6];
			int cn = DxClipNearPlane(in, 3, -64.0f, clipped);
			for (int k = 1; k + 1 < cn; k++) {
				DxVtx va, vb, vc2;
				va.x = clipped[0].x; va.y = clipped[0].y; va.z = clipped[0].z; va.diffuse = diff; va.u = clipped[0].u; va.v = clipped[0].v;
				vb.x = clipped[k].x; vb.y = clipped[k].y; vb.z = clipped[k].z; vb.diffuse = diff; vb.u = clipped[k].u; vb.v = clipped[k].v;
				vc2.x = clipped[k + 1].x; vc2.y = clipped[k + 1].y; vc2.z = clipped[k + 1].z; vc2.diffuse = diff; vc2.u = clipped[k + 1].u; vc2.v = clipped[k + 1].v;
				DxPushTri(tex, 2, va, vb, vc2);
			}
		}
	}
}

void RenderModel(TModel* m, float x0, float y0, float z0, int light, int VT, float al, float bt)
{
	(void)VT;
	DxRenderModelCommon(m, x0, y0, z0, light, al, bt, FALSE);
}

void RenderModelClip(TModel* m, float x0, float y0, float z0, int light, int VT, float al, float bt)
{
	(void)VT;
	DxRenderModelCommon(m, x0, y0, z0, light, al, bt, FALSE);
}

void RenderModelClipWater(TModel* m, float x0, float y0, float z0, int light, int VT, float al, float bt)
{
	(void)VT;
	DxRenderModelCommon(m, x0, y0, z0, light, al, bt, FALSE);
}

// Near models (weapon, compass, wind indicator, binoculars) are
// projected in screen space exactly like the software renderer:
// sx = VideoCX - x/z*CameraW, sy = VideoCY + y/z*CameraH (z<0 in
// front). DrawPostObjects moves VideoCX/VideoCY to reposition the
// compass/wind indicators, which a fixed projection matrix cannot
// express, so these go through a separate RHW batch.
struct DxNearVtx { float x, y, z, rhw; DWORD diffuse; float u, v; };
static std::vector<DxNearVtx> g_rhwBatch;
static GLuint g_rhwTex = NULL;

static void DxFlushRhwBatch()
{
	if (g_rhwBatch.empty() || !g_glRc) { g_rhwBatch.clear(); return; }
	DxSetNearProj(TRUE); // screen-space ortho, same coords as RHW batch
	glBindTexture(GL_TEXTURE_2D, g_rhwTex);
#ifdef CARN_GLES
	glUniform1i(g_uAlphaTest, 1);
	glUniform1f(g_uAlphaRef, 128.0f / 255.0f);
#else
	glEnable(GL_ALPHA_TEST);
	glAlphaFunc(GL_GEQUAL, 128.0f / 255.0f);
#endif
	glDisable(GL_BLEND);
	glDisable(GL_DEPTH_TEST);
	// Painter-sort triangles far-to-near by their stored average depth
	// (v.z = mean |view-z| of the source face): depth testing is off
	// for near models, so file face order alone put e.g. the weapon
	// grip in front of the hands. Farthest first = correct occlusion.
	{
		int triCount = (int)g_rhwBatch.size() / 3;
		std::vector<int> order(triCount);
		for (int i = 0; i < triCount; i++) order[i] = i;
		std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
			return g_rhwBatch[(size_t)a * 3].z > g_rhwBatch[(size_t)b * 3].z;
		});
#ifdef CARN_GLES
		std::vector<DxVtx> tmp;
		tmp.reserve(g_rhwBatch.size());
		for (int t = 0; t < triCount; t++) {
			for (int k = 0; k < 3; k++) {
				const DxNearVtx& v = g_rhwBatch[(size_t)order[t] * 3 + k];
				DxVtx o;
				o.x = v.x; o.y = v.y; o.z = 0.f;
				o.u = v.u; o.v = v.v;
				o.diffuse = DxSwapRB(v.diffuse);
				tmp.push_back(o);
			}
		}
		if (!tmp.empty()) {
			DxESSetPointers(&tmp[0]);
			glDrawArrays(GL_TRIANGLES, 0, (GLsizei)tmp.size());
		}
#else
		glBegin(GL_TRIANGLES);
		for (int t = 0; t < triCount; t++) {
			for (int k = 0; k < 3; k++) {
				const DxNearVtx& v = g_rhwBatch[(size_t)order[t] * 3 + k];
				glTexCoord2f(v.u, v.v);
				glColor4ub((GLubyte)((v.diffuse >> 16) & 255), (GLubyte)((v.diffuse >> 8) & 255), (GLubyte)(v.diffuse & 255), (GLubyte)((v.diffuse >> 24) & 255));
				glVertex2f(v.x, v.y);
			}
		}
		glEnd();
#endif
	}
#ifndef CARN_GLES
	glDisable(GL_ALPHA_TEST);
#else
	glUniform1i(g_uAlphaTest, 0);
#endif
	if (g_zEnabled) glEnable(GL_DEPTH_TEST);
	g_rhwBatch.clear();
	g_rhwTex = 0;
	DxSetNearProj(FALSE);
}

void RenderNearModel(TModel* m, float x0, float y0, float z0, int light, float al, float bt)
{
	if (!m || !m->lpTexture || !g_glRc) return;
	GLuint tex = DxModelTexture(m);
	if (!tex) return;
	int texW = 256, texH = 256;
	{
		int words = m->TextureSize / 2;
		if (m->TextureHeight > 0 && words > 0) texW = words / m->TextureHeight;
		if (texW <= 0 || texW > 1024) texW = 256;
		if (m->TextureHeight > 0 && m->TextureHeight <= 1024) texH = m->TextureHeight;
	}
	DxFlushBatch(); // world triangles from earlier this frame draw first
	float ca = (float)cos(al), sa = (float)sin(al);
	float cb = (float)cos(bt), sb = (float)sin(bt);
	static float tvx[1024], tvy[1024], tvz[1024];
	int vc = m->VCount; if (vc > 1024) vc = 1024; if (vc < 0) vc = 0;
	for (int s = 0; s < vc; s++) {
		float rx = (m->gVertex[s].x * ca + m->gVertex[s].z * sa) + x0;
		float vz = m->gVertex[s].z * ca - m->gVertex[s].x * sa;
		float ry = (m->gVertex[s].y * cb - vz * sb) + y0;
		float rz = (vz * cb + m->gVertex[s].y * sb) + z0;
		tvx[s] = rx; tvy[s] = ry; tvz[s] = rz;
	}
	DWORD diff = DxGray(light);
	for (int f = 0; f < m->FCount; f++) {
		TFace* fp = &m->gFace[f];
		if (fp->v1 < 0 || fp->v2 < 0 || fp->v3 < 0 || fp->v1 >= vc || fp->v2 >= vc || fp->v3 >= vc) continue;
		if (tex != g_rhwTex || g_rhwBatch.size() > 60000) DxFlushRhwBatch();
		g_rhwTex = tex;
		int idx[3] = { fp->v1, fp->v2, fp->v3 };
		float us[3] = { fp->tax / texW, fp->tbx / texW, fp->tcx / texW };
		float vs[3] = { fp->tay / texH, fp->tby / texH, fp->tcy / texH };
		// Clip against the near plane (keep rz <= -16) instead of
		// dropping whole faces that cross it (weapon parts vanished).
		DxClipVtx in[3];
		for (int k = 0; k < 3; k++) {
			in[k].x = tvx[idx[k]]; in[k].y = tvy[idx[k]]; in[k].z = tvz[idx[k]];
			in[k].u = us[k]; in[k].v = vs[k]; in[k].li = 0; in[k].al = 255;
		}
		DxClipVtx clipped[6];
		int cn = DxClipNearPlane(in, 3, -16.0f, clipped);
		if (cn < 3) continue;
		float avgDepth = 0;
		for (int k = 0; k < cn; k++) avgDepth += fabsf(clipped[k].z);
		avgDepth /= cn;
		for (int k = 1; k + 1 < cn; k++) {
			int order[3] = { 0, k, k + 1 };
			for (int n = 0; n < 3; n++) {
				const DxClipVtx& cv = clipped[order[n]];
				DxNearVtx v;
				v.x = (float)VideoCX - cv.x / cv.z * (float)CameraW;
				v.y = (float)VideoCY + cv.y / cv.z * (float)CameraH;
				v.z = avgDepth; v.rhw = 1; v.diffuse = diff; v.u = cv.u; v.v = cv.v;
				g_rhwBatch.push_back(v);
			}
		}
	}
}

void RenderModelClipEnvMap(TagMODEL* model, float a, float b, float c, float d, float e)
{
	// Not used by the DX9 path (no env-map pass); models draw via RenderModel.
	(void)model; (void)a; (void)b; (void)c; (void)d; (void)e;
}

void RenderModelClipPhongMap(TagMODEL* model, float a, float b, float c, float d, float e)
{
	(void)model; (void)a; (void)b; (void)c; (void)d; (void)e;
}

// Billboard quad for far static objects (see RenderBMPModel in CE_RenderSoft.cpp)
void RenderBMPModel(TBMPModel* mptr, float x0, float y0, float z0, int light)
{
	if (!mptr || !mptr->lpTexture) return;
	if (z0 > -256) return;
	GLuint tex = DxGetTexture(mptr->lpTexture, 128, 128, 3, 128 * 128);
	if (!tex) return;
	DxSetNearProj(FALSE);
	DWORD diff = DxGray(light);
	DxVtx v[4];
	for (int s = 0; s < 4; s++) {
		v[s].x = mptr->gVertex[s].x + x0;
		v[s].y = mptr->gVertex[s].y + y0;
		v[s].z = z0;
		v[s].diffuse = diff;
		v[s].u = (s == 1 || s == 2) ? 1.0f : 0.0f;
		v[s].v = (s >= 2) ? 1.0f : 0.0f;
	}
	// gVertex order from LoadBMPModel: 0=TL,1=TR,2=BR,3=BL.
	DxPushTri(tex, 2, v[0], v[1], v[2]);
	DxPushTri(tex, 2, v[0], v[2], v[3]);
}

//================ ground / water =================

#define DX_TCMIN (62024.0f / 65536.0f / 128.0f)
#define DX_TCMAX (((128 << 16) - 62024) / 65536.0f / 128.0f)

static void DxGroundUVs(BOOL reverseOn, BOOL secont, int dir, float uv[3][2])
{
	// Port of the DrawTPlane UV tables (CE_RenderSoft.cpp), normalized.
	struct Q { float u[3], v[3]; };
	static const Q revSec[4] = {
		{{DX_TCMIN, DX_TCMAX, DX_TCMAX}, {DX_TCMAX, DX_TCMIN, DX_TCMAX}},
		{{DX_TCMAX, DX_TCMIN, DX_TCMAX}, {DX_TCMAX, DX_TCMIN, DX_TCMIN}},
		{{DX_TCMAX, DX_TCMIN, DX_TCMIN}, {DX_TCMIN, DX_TCMAX, DX_TCMIN}},
		{{DX_TCMIN, DX_TCMAX, DX_TCMAX}, {DX_TCMIN, DX_TCMAX, DX_TCMIN}},
	};
	static const Q revFir[4] = {
		{{DX_TCMIN, DX_TCMAX, DX_TCMIN}, {DX_TCMIN, DX_TCMIN, DX_TCMAX}},
		{{DX_TCMIN, DX_TCMIN, DX_TCMAX}, {DX_TCMAX, DX_TCMIN, DX_TCMAX}},
		{{DX_TCMAX, DX_TCMIN, DX_TCMAX}, {DX_TCMAX, DX_TCMAX, DX_TCMIN}},
		{{DX_TCMAX, DX_TCMAX, DX_TCMIN}, {DX_TCMIN, DX_TCMAX, DX_TCMAX}},
	};
	static const Q norSec[4] = {
		{{DX_TCMIN, DX_TCMAX, DX_TCMIN}, {DX_TCMIN, DX_TCMAX, DX_TCMAX}},
		{{DX_TCMIN, DX_TCMAX, DX_TCMAX}, {DX_TCMAX, DX_TCMIN, DX_TCMAX}},
		{{DX_TCMAX, DX_TCMIN, DX_TCMAX}, {DX_TCMAX, DX_TCMIN, DX_TCMIN}},
		{{DX_TCMAX, DX_TCMAX, DX_TCMIN}, {DX_TCMIN, DX_TCMAX, DX_TCMIN}},
	};
	static const Q norFir[4] = {
		{{DX_TCMIN, DX_TCMAX, DX_TCMAX}, {DX_TCMIN, DX_TCMIN, DX_TCMAX}},
		{{DX_TCMIN, DX_TCMIN, DX_TCMAX}, {DX_TCMAX, DX_TCMIN, DX_TCMAX}},
		{{DX_TCMAX, DX_TCMIN, DX_TCMAX}, {DX_TCMAX, DX_TCMAX, DX_TCMIN}},
		{{DX_TCMAX, DX_TCMAX, DX_TCMIN}, {DX_TCMIN, DX_TCMAX, DX_TCMAX}},
	};
	const Q* q = reverseOn ? (secont ? &revSec[dir & 3] : &revFir[dir & 3])
	                       : (secont ? &norSec[dir & 3] : &norFir[dir & 3]);
	for (int n = 0; n < 3; n++) { uv[n][0] = q->u[n]; uv[n][1] = q->v[n]; }
}

static void DxDrawGroundTri(TEXTURE* tex, BOOL alpha, int distZs, BOOL secont)
{
	// distZs: tile-center distance for land mip-level selection
	// (software ProcessMap ts thresholds); water always uses DataA.
	if (!tex) return;
	// Backface cull, ported from DrawTPlaneClip (WATERREVERSE ==
	// UNDERWATER there: above water, faces pointing away are dropped).
	if (!UNDERWATER) {
		float ux = ev[1].v.x - ev[0].v.x, uy = ev[1].v.y - ev[0].v.y, uz = ev[1].v.z - ev[0].v.z;
		float wx = ev[2].v.x - ev[0].v.x, wy = ev[2].v.y - ev[0].v.y, wz = ev[2].v.z - ev[0].v.z;
		float nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;
		if (nx * ev[0].v.x + ny * ev[0].v.y + nz * ev[0].v.z < 0) return;
	}
	float uv[3][2];
	DxGroundUVs(ReverseOn, secont, TDirection, uv);
	DxSetNearProj(FALSE);
	GLuint t;
	if (!alpha && distZs > 0 && MIPMAP) {
		int ts = (int)(CameraW * 4 * 128 / distZs);
		t = DxGroundTextureLevel(tex, ts >= 128 ? 0 : ts >= 64 ? 1 : 2);
	} else
		t = DxGroundTexture(tex);
	// Clip against the near plane instead of discarding triangles with
	// a vertex too close/behind (that left holes in the ground under
	// the camera; the software renderer clips these via DrawTPlaneClip).
	DxClipVtx in[3];
	for (int n = 0; n < 3; n++) {
		float li = (float)ev[n].Light; if (li < 0) li = 0; if (li > 255) li = 255;
		float al = (float)ev[n].ALPHA; if (al < 0) al = 0; if (al > 255) al = 255;
		if (alpha && !UNDERWATER) {
			// Far water fade, ported from D3D DrawTPlaneW.
			float zz = VectorLength(ev[n].v) - 256.0f * (ctViewR - 4);
			if (zz > 0) { float fa = 255.0f - zz / 3.0f; if (fa < al) al = fa < 0 ? 0 : fa; }
		}
		in[n].x = ev[n].v.x; in[n].y = ev[n].v.y; in[n].z = ev[n].v.z;
		in[n].u = uv[n][0]; in[n].v = uv[n][1]; in[n].li = li; in[n].al = al;
	}
	DxClipVtx clipped[4 + 3];
	int cn = DxClipNearPlane(in, 3, -64.0f, clipped);
	for (int k = 1; k + 1 < cn; k++) {
		DxVtx v[3];
		int idx[3] = { 0, k, k + 1 };
		for (int n = 0; n < 3; n++) {
			int li = (int)(clipped[idx[n]].li + 0.5f);
			int al = (int)(clipped[idx[n]].al + 0.5f);
			if (alpha)
				v[n].diffuse = D3DCOLOR_ARGB(al, li, li, li);
			else
				v[n].diffuse = DxGray(li);
			v[n].x = clipped[idx[n]].x; v[n].y = clipped[idx[n]].y; v[n].z = clipped[idx[n]].z;
			v[n].u = clipped[idx[n]].u; v[n].v = clipped[idx[n]].v;
		}
		DxPushTri(t, alpha ? 1 : 0, v[0], v[1], v[2]);
	}
}

// Object render queue (mirrors ORList in the software renderer)
static Vector2di DxORList[2][2048];
static int DxORLCount[2];
static int DxRmlistSelector;
static BOOL DxLockWater;

void RenderObject(int x, int y)
{
	if (OMap[y][x] == 255) return;
	if (!MODELS) return;
	int o = DxORLCount[DxRmlistSelector];
	if (o > 2000) return;
	DxORList[DxRmlistSelector][o].x = x;
	DxORList[DxRmlistSelector][o].y = y;
	DxORLCount[DxRmlistSelector]++;
}

static void Dx_RenderObject(int x, int y)
{
	int ob = OMap[y][x];
	if (ob < 0 || ob >= 255 || !MObjects[ob].model) return;
	int FI = (FMap[y][x] >> 2) & 3;
	float fi = CameraAlpha + (float)(FI * 2.f * pi / 4.f);
	int mlight;
	if (MObjects[ob].info.flags & (ofDEFLIGHT + ofGRNDLIGHT))
		mlight = MObjects[ob].info.DefLight;
	else
		mlight = -(RandomMap[y & 31][x & 31] >> 5) + (LMap[y][x] >> 1) + 96;
	if (mlight > 192) mlight = 192;
	if (mlight < 64) mlight = 64;
	Vector3d pos;
	pos.x = x * 256 + 128 - CameraX;
	pos.z = y * 256 + 128 - CameraZ;
	pos.y = (float)(HMapO[y][x]) * ctHScale - CameraY;
	float zs = VectorLength(pos);
	if (pos.y + MObjects[ob].info.YHi < (int)(HMap[y][x] + HMap[y + 1][x + 1]) / 2 * ctHScale - CameraY) return;
	pos = RotateVector(pos);
	if (zs > 256 * (ctViewR - 4)) { int gl = (int)min(255, (zs / 4 - 64 * (ctViewR - 4))); if (gl == 255) return; }
	if ((MObjects[ob].info.flags & ofANIMATED) && MObjects[ob].info.LastAniTime != RealTime) {
		MObjects[ob].info.LastAniTime = RealTime;
		CreateMorphedObject(MObjects[ob].model, MObjects[ob].vtl, RealTime % MObjects[ob].vtl.AniTime);
	}
	if (!(MObjects[ob].info.flags & ofNOBMP) && zs > ctViewRM * 256 && !DEBUG)
		RenderBMPModel(&MObjects[ob].bmpmodel, pos.x, pos.y, pos.z, mlight - 16);
	else
		RenderModelClip(MObjects[ob].model, pos.x, pos.y, pos.z, mlight, FI, fi, CameraBeta);
}

static void DxRenderMList()
{
	DxRmlistSelector = 1 - DxRmlistSelector;
	for (int o = 0; o < DxORLCount[DxRmlistSelector]; o++)
		Dx_RenderObject(DxORList[DxRmlistSelector][o].x, DxORList[DxRmlistSelector][o].y);
	DxORLCount[DxRmlistSelector] = 0;
}

// Character render list (mirrors CreateChRenderList in CE_RenderSoft.cpp)
struct DxCharItem { int CType, Index; };
struct DxCharLine { int ICount; DxCharItem Items[256]; };
static DxCharLine DxChRenderList[128];

static void DxCreateChRenderList()
{
	for (int c = 0; c <= ctViewR; c++) DxChRenderList[c].ICount = 0;
	Ship.rpos.x = Ship.pos.x - CameraX;
	Ship.rpos.y = Ship.pos.y - CameraY;
	Ship.rpos.z = Ship.pos.z - CameraZ;
	float r = (float)max(fabs(Ship.rpos.x), fabs(Ship.rpos.z));
	int ri = -1 + (int)(r / 256.f + 1.6f);
	if (Ship.State != -1) {
		if (ri < 0) ri = 0;
		if (ri < ctViewR) {
			Ship.rpos = RotateVector(Ship.rpos);
			if (Ship.rpos.z <= BackViewR && fabs(Ship.rpos.x) <= -Ship.rpos.z + BackViewR) {
				int i = DxChRenderList[ri].ICount++;
				DxChRenderList[ri].Items[i].CType = 3;
			}
		}
	}
	if (SupplyShip.State == -1 && SShipModel.mptr) {
		SupplyShip.rpos.x = SupplyShip.pos.x - CameraX;
		SupplyShip.rpos.y = SupplyShip.pos.y - CameraY;
		SupplyShip.rpos.z = SupplyShip.pos.z - CameraZ;
		r = (float)max(fabs(SupplyShip.rpos.x), fabs(SupplyShip.rpos.z));
		ri = -1 + (int)(r / 256.f + 1.6f);
		if (ri < 0) ri = 0;
		if (ri < ctViewR) {
			SupplyShip.rpos = RotateVector(SupplyShip.rpos);
			if (SupplyShip.rpos.z <= BackViewR && fabs(SupplyShip.rpos.x) <= -SupplyShip.rpos.z + BackViewR) {
				int i = DxChRenderList[ri].ICount++;
				DxChRenderList[ri].Items[i].CType = 4;
			}
		}
	}
	if (AmmoBag.State && AmmoModel.mptr) {
		AmmoBag.rpos.x = AmmoBag.pos.x - CameraX;
		AmmoBag.rpos.y = AmmoBag.pos.y - CameraY;
		AmmoBag.rpos.z = AmmoBag.pos.z - CameraZ;
		r = (float)max(fabs(AmmoBag.rpos.x), fabs(AmmoBag.rpos.z));
		ri = -2 + (int)(r / 256.f);
		if (ri < 0) ri = 0;
		if (ri < ctViewR) {
			AmmoBag.rpos = RotateVector(AmmoBag.rpos);
			if (AmmoBag.rpos.z <= BackViewR && fabs(AmmoBag.rpos.x) <= -AmmoBag.rpos.z + BackViewR) {
				int i = DxChRenderList[ri].ICount++;
				DxChRenderList[ri].Items[i].CType = 5;
			}
		}
	}
	for (int c = 0; c < ChCount; c++) {
		TCharacter* cptr = &Characters[c];
		cptr->rpos.x = cptr->pos.x - CameraX;
		cptr->rpos.y = cptr->pos.y - CameraY;
		cptr->rpos.z = cptr->pos.z - CameraZ;
		r = (float)max(fabs(cptr->rpos.x), fabs(cptr->rpos.z));
		ri = -1 + (int)(r / 256.f + 0.5f);
		if (ri < 0) ri = 0;
		if (ri > ctViewR) continue;
		cptr->rpos = RotateVector(cptr->rpos);
		float br = BackViewR + DinoInfo[cptr->CType][cptr->SUBAI].Radius;
		if (cptr->rpos.z > br) continue;
		if (cptr->AI == AI_PLAYERS) continue;
		if (fabs(cptr->rpos.x) > -cptr->rpos.z + br) continue;
		if (fabs(cptr->rpos.y) > -cptr->rpos.z + br) continue;
		int i = DxChRenderList[ri].ICount++;
		if (i < 256) { DxChRenderList[ri].Items[i].CType = 0; DxChRenderList[ri].Items[i].Index = c; }
	}
}

static void DxRenderCharacter(int index)
{
	TCharacter* cptr = &Characters[index];
	float zs = VectorLength(cptr->rpos);
	if (zs > ctViewR * 256) return;
	CreateChMorphedModel(cptr);
	RenderModelClip(cptr->pinfo->mptr, cptr->rpos.x, cptr->rpos.y, cptr->rpos.z, 240, 0,
		-cptr->alpha + pi / 2 + CameraAlpha, CameraBeta);
}

static void DxRenderShipLike(TCharacterInfo& info, Vector3d& rpos, float alpha, float ftime, float scale, int light)
{
	if (!info.mptr) return;
	float zs = VectorLength(rpos);
	if (zs > ctViewR * 256) return;
	CreateMorphedModel(info.mptr, &info.Animation[0], (int)ftime, scale);
	RenderModelClip(info.mptr, rpos.x, rpos.y, rpos.z, light, 0, -alpha - pi / 2 + CameraAlpha, CameraBeta);
}

static void DxRenderChList(int r)
{
	if (r < 0 || r > ctViewR) return;
	for (int c = 0; c < DxChRenderList[r].ICount; c++) {
		int type = DxChRenderList[r].Items[c].CType;
		if (type == 0) DxRenderCharacter(DxChRenderList[r].Items[c].Index);
		else if (type == 3) DxRenderShipLike(ShipModel, Ship.rpos, Ship.alpha, Ship.FTime, 2.0f, 240);
		else if (type == 4) DxRenderShipLike(SShipModel, SupplyShip.rpos, SupplyShip.alpha, 0, 1.0f, 240);
		else if (type == 5) DxRenderShipLike(AmmoModel, AmmoBag.rpos, AmmoBag.alpha, AmmoBag.FTime, 1.0f, 210);
	}
}

// Water tiles, ported from CE_RenderSoft.cpp ProcessMapW/W2 including
// the shoreline guards: VMap2 vertices sit at the flat water level, so
// a triangle whose corner terrain rises above that level (HMap > hw)
// would slice through the bank as a distorted polygon - the software
// renderer skips such triangles (fine tiles: any corner dry; coarse
// 2x2 tiles: only when all corners dry), and W2 requires all four
// corners to be water tiles.
void ProcessMapW(int x, int y, int r)
{
	(void)r;
	if (x >= ctMapSize - 1 || y >= ctMapSize - 1 || x < 0 || y < 0) return;
	int t1 = WaterList[WMap[y][x]].tindex;
	int hw = WaterList[WMap[y][x]].wlevel;
	if (t1 < 0 || !Textures[t1]) return;
	ev[0] = VMap2[y - CCY + 128][x - CCX + 128];
	if (ev[0].v.z > BackViewR) return;
	ReverseOn = (FMap[y][x] & fmReverse);
	TDirection = 0;
	if ((HMap[y][x] > hw) || (HMap[y + 1][x + 1] > hw)) ReverseOn = TRUE;
	int _x = x, _y = y;
	x = x - CCX + 128;
	y = y - CCY + 128;
	ev[1] = VMap2[y][x + 1];
	if (ReverseOn) ev[2] = VMap2[y + 1][x];
	else ev[2] = VMap2[y + 1][x + 1];
	float xx = (ev[0].v.x + VMap2[y + 1][x + 1].v.x) / 2;
	float yy = (ev[0].v.y + VMap2[y + 1][x + 1].v.y) / 2;
	float zz = (ev[0].v.z + VMap2[y + 1][x + 1].v.z) / 2;
	if (fabs(xx * FOVK) > -zz + BackViewR) return;
	int zs = (int)sqrt(xx * xx + yy * yy + zz * zz);
	if (zs > ctViewR * 256) return;
	BOOL skip1 = ReverseOn
		? ((HMap[_y][_x] > hw) || (HMap[_y][_x + 1] > hw) || (HMap[_y + 1][_x] > hw))
		: ((HMap[_y][_x] > hw) || (HMap[_y][_x + 1] > hw) || (HMap[_y + 1][_x + 1] > hw));
	if (!skip1)
		DxDrawGroundTri(Textures[t1], TRUE, 0, FALSE);
	if (ReverseOn) { ev[0] = ev[2]; ev[2] = VMap2[y + 1][x + 1]; }
	else { ev[1] = ev[2]; ev[2] = VMap2[y + 1][x]; }
	BOOL skip2 = ReverseOn
		? ((HMap[_y][_x + 1] > hw) || (HMap[_y + 1][_x + 1] > hw) || (HMap[_y + 1][_x] > hw))
		: ((HMap[_y][_x] > hw) || (HMap[_y + 1][_x + 1] > hw) || (HMap[_y + 1][_x] > hw));
	if (!skip2)
		DxDrawGroundTri(Textures[t1], TRUE, 0, TRUE);
}

void ProcessMapW2(int x, int y, int r)
{
	(void)r;
	if (!((FMap[y][x] & fmWaterA) &&
	      (FMap[y][x + 2] & fmWaterA) &&
	      (FMap[y + 2][x] & fmWaterA) &&
	      (FMap[y + 2][x + 2] & fmWaterA))) return;
	if (x >= ctMapSize - 1 || y >= ctMapSize - 1 || x < 0 || y < 0) return;
	int t1 = WaterList[WMap[y][x]].tindex;
	int hw = WaterList[WMap[y][x]].wlevel;
	if (t1 < 0 || !Textures[t1]) return;
	ev[0] = VMap2[y - CCY + 128][x - CCX + 128];
	if (ev[0].v.z > BackViewR) return;
	TDirection = 0;
	ReverseOn = FALSE;
	if ((HMap[y][x] > hw) || (HMap[y + 2][x + 2] > hw)) ReverseOn = TRUE;
	int _x = x, _y = y;
	x = x - CCX + 128;
	y = y - CCY + 128;
	ev[1] = VMap2[y][x + 2];
	if (ReverseOn) ev[2] = VMap2[y + 2][x];
	else ev[2] = VMap2[y + 2][x + 2];
	float xx = (ev[0].v.x + VMap2[y + 1][x + 2].v.x) / 2;
	float yy = (ev[0].v.y + VMap2[y + 1][x + 2].v.y) / 2;
	float zz = (ev[0].v.z + VMap2[y + 1][x + 2].v.z) / 2;
	if (fabs(xx * FOVK) > -zz + BackViewR) return;
	int zs = (int)sqrt(xx * xx + yy * yy + zz * zz);
	if (zs > ctViewR * 256) return;
	BOOL skip1 = ReverseOn
		? ((HMap[_y][_x] > hw) && (HMap[_y][_x + 2] > hw) && (HMap[_y + 2][_x] > hw))
		: ((HMap[_y][_x] > hw) && (HMap[_y][_x + 2] > hw) && (HMap[_y + 2][_x + 2] > hw));
	if (!skip1)
		DxDrawGroundTri(Textures[t1], TRUE, 0, FALSE);
	if (ReverseOn) { ev[0] = ev[2]; ev[2] = VMap2[y + 2][x + 2]; }
	else { ev[1] = ev[2]; ev[2] = VMap2[y + 2][x]; }
	BOOL skip2 = ReverseOn
		? ((HMap[_y][_x + 2] > hw) && (HMap[_y + 2][_x + 2] > hw) && (HMap[_y + 2][_x] > hw))
		: ((HMap[_y][_x] > hw) && (HMap[_y + 2][_x + 2] > hw) && (HMap[_y + 2][_x] > hw));
	if (!skip2)
		DxDrawGroundTri(Textures[t1], TRUE, 0, TRUE);
}

void ProcessMap(int x, int y, int r)
{
	if (x >= ctMapSize - 1 || y >= ctMapSize - 1 || x < 0 || y < 0) return;
	float BackR = BackViewR;
	if (OMap[y][x] != 255) BackR += MObjects[OMap[y][x]].info.BoundR;
	int ob = OMap[y][x];
	if (!MODELS) ob = 255;
	ev[0] = VMap[y - CCY + 128][x - CCX + 128];
	if (ev[0].v.z > BackR) return;
	BOOL wpr = ((FMap[y][x] & fmWaterA) && (FMap[y][x + 1] & fmWaterA) &&
	            (FMap[y + 1][x] & fmWaterA) && (FMap[y + 1][x + 1] & fmWaterA));
	int t1 = TMap1[y][x];
	ReverseOn = (FMap[y][x] & fmReverse);
	TDirection = (FMap[y][x] & 3);
	x = x - CCX + 128;
	y = y - CCY + 128;
	ev[1] = VMap[y][x + 1];
	if (ReverseOn) ev[2] = VMap[y + 1][x];
	else ev[2] = VMap[y + 1][x + 1];
	float xx = (ev[0].v.x + VMap[y + 1][x + 1].v.x) / 2;
	float yy = (ev[0].v.y + VMap[y + 1][x + 1].v.y) / 2;
	float zz = (ev[0].v.z + VMap[y + 1][x + 1].v.z) / 2;
	if (fabs(xx) > -zz + BackR) return;
	int zs = (int)sqrt(xx * xx + zz * zz + yy * yy);
	if (zs > ctViewR * 256) return;
	if (t1 >= 0 && Textures[t1]) {
		DxDrawGroundTri(Textures[t1], FALSE, zs, FALSE);
		if (ReverseOn) { ev[0] = ev[2]; ev[2] = VMap[y + 1][x + 1]; }
		else { ev[1] = ev[2]; ev[2] = VMap[y + 1][x]; }
		DxDrawGroundTri(Textures[t1], FALSE, zs, TRUE);
	}
	(void)r;
	x = x + CCX - 128;
	y = y + CCY - 128;
	RenderObject(x, y);
	if (wpr) ProcessMapW(x, y, r);
}

void ProcessMap2(int x, int y, int r)
{
	if (x >= ctMapSize - 1 || y >= ctMapSize - 1 || x < 0 || y < 0) return;
	float BackR = BackViewR;
	if (OMap[y][x] != 255) BackR += MObjects[OMap[y][x]].info.BoundR;
	ev[0] = VMap[y - CCY + 128][x - CCX + 128];
	if (ev[0].v.z > BackR) return;
	int t1 = TMap2[y][x];
	ReverseOn = FALSE;
	TDirection = ((FMap[y][x] >> 8) & 3);
	x = x - CCX + 128;
	y = y - CCY + 128;
	ev[1] = VMap[y][x + 2];
	if (ReverseOn) ev[2] = VMap[y + 2][x];
	else ev[2] = VMap[y + 2][x + 2];
	float xx = (ev[0].v.x + VMap[y + 2][x + 2].v.x) / 2;
	float yy = (ev[0].v.y + VMap[y + 2][x + 2].v.y) / 2;
	float zz = (ev[0].v.z + VMap[y + 2][x + 2].v.z) / 2;
	if (fabs(xx) > -zz + BackR) return;
	int zs = (int)sqrt(xx * xx + zz * zz + yy * yy);
	if (zs > ctViewR * 256) return;
	if (t1 >= 0 && Textures[t1]) {
		DxDrawGroundTri(Textures[t1], FALSE, zs, FALSE);
		if (ReverseOn) { ev[0] = ev[2]; ev[2] = VMap[y + 2][x + 2]; }
		else { ev[1] = ev[2]; ev[2] = VMap[y + 2][x]; }
		DxDrawGroundTri(Textures[t1], FALSE, zs, TRUE);
	}
	x = x + CCX - 128;
	y = y + CCY - 128;
	if (!DxLockWater) {
		RenderObject(x, y);
		RenderObject(x + 1, y);
		RenderObject(x, y + 1);
		RenderObject(x + 1, y + 1);
		if (FMap[y][x] & fmWaterA) ProcessMapW2(x, y, r);
	}
}

void RenderGround(void)
{
	DxCreateChRenderList();
	DxRmlistSelector = 0;
	DxORLCount[0] = 0;
	DxORLCount[1] = 0;
	DxLockWater = FALSE;
	int rr;
	for (rr = ctViewR; rr >= ctViewR1 - 2; rr -= 2) {
		if (rr < ctViewR1) DxLockWater = TRUE;
		for (int x = rr; x > 0; x -= 2) {
			ProcessMap2(CCX - x, CCY + rr, rr);
			ProcessMap2(CCX + x, CCY + rr, rr);
			ProcessMap2(CCX - x, CCY - rr, rr);
			ProcessMap2(CCX + x, CCY - rr, rr);
		}
		ProcessMap2(CCX, CCY - rr, rr);
		ProcessMap2(CCX, CCY + rr, rr);
		for (int y = rr - 2; y > 0; y -= 2) {
			ProcessMap2(CCX + rr, CCY - y, rr);
			ProcessMap2(CCX + rr, CCY + y, rr);
			ProcessMap2(CCX - rr, CCY + y, rr);
			ProcessMap2(CCX - rr, CCY - y, rr);
		}
		ProcessMap2(CCX - rr, CCY, rr);
		ProcessMap2(CCX + rr, CCY, rr);
		DxRenderMList();
		DxRenderMList();
		DxRenderChList(rr);
		DxRenderChList(rr - 1);
	}
	DxLockWater = FALSE;
	rr = ctViewR1 - 1;
	for (int x = rr; x > -rr; x--) {
		ProcessMap(CCX + rr, CCY + x, rr);
		ProcessMap(CCX + x, CCY + rr, rr);
	}
	for (rr = ctViewR1 - 2; rr > 0; rr--) {
		for (int x = rr; x > 0; x--) {
			ProcessMap(CCX - x, CCY + rr, rr);
			ProcessMap(CCX + x, CCY + rr, rr);
			ProcessMap(CCX - x, CCY - rr, rr);
			ProcessMap(CCX + x, CCY - rr, rr);
		}
		ProcessMap(CCX, CCY - rr, rr);
		ProcessMap(CCX, CCY + rr, rr);
		for (int y = rr - 1; y > 0; y--) {
			ProcessMap(CCX + rr, CCY - y, rr);
			ProcessMap(CCX + rr, CCY + y, rr);
			ProcessMap(CCX - rr, CCY + y, rr);
			ProcessMap(CCX - rr, CCY - y, rr);
		}
		ProcessMap(CCX - rr, CCY, rr);
		ProcessMap(CCX + rr, CCY, rr);
		DxRenderMList();
		DxRenderChList(rr);
	}
	ProcessMap(CCX, CCY, 0);
	DxRenderMList();
	DxRenderMList();
	DxRenderChList(0);
	DxFlushBatch();
}

void RenderModelsList(void)
{
	// Characters/objects are drawn inside RenderGround's ring loop,
	// exactly as in the software renderer.
}

void RenderWater(void)
{
	// Water is drawn per-tile in ProcessMapW/ProcessMapW2.
}

void RenderElements(void)
{
}

void RenderSkyPlane(void)
{
	if (!g_glRc) return;
	DxFlushBatch();
	DWORD col;
	if (UNDERWATER)
		col = D3DCOLOR_XRGB(0, 40, 90);
	else
		col = D3DCOLOR_XRGB(SkyR & 255, SkyG & 255, SkyB & 255);
	glClearColor(((col >> 16) & 255) / 255.0f, ((col >> 8) & 255) / 255.0f, (col & 255) / 255.0f, 1.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	if (UNDERWATER || !SKY || POTHEAD) return;

	// Sky dome textured with SkyPic (256x256, loaded per OptDayNight).
	// Vertices are in yaw-only view space (bearing via the CameraAlpha
	// offset in u), then pitched by CameraBeta with the same rotation
	// stage as RotateVector - without this the sky stuck to the
	// camera when looking up/down and distorted around the horizon
	// (the software renderer raycasts its sky plane with the pitch).
	GLuint tex = DxGetTexture(SkyPic, 256, 256, 1, 256 * 256);
	if (!tex) return;
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	const float R = 60000.0f;
	// Denser rings near the zenith pole: with sparse rings the texture
	// pinched into a visible starburst when looking straight up.
	const float elev[9] = { -0.35f, 0.0f, 0.35f, 0.7f, 1.0f, 1.25f, 1.42f, 1.52f, 1.57f };
	const int SEG = 72;
	float scroll = (float)(RealTime * 0.00001); // slow continuous drift (was wrapping every ~0.5s, sky spun)
	float cbB = (float)cos(CameraBeta), sbB = (float)sin(CameraBeta);
	DxSetNearProj(FALSE);
	for (int ring = 0; ring < 8; ring++) {
		float e0 = elev[ring], e1 = elev[ring + 1];
		float v0 = 1.0f - (e0 + 0.35f) / 1.92f;
		float v1 = 1.0f - (e1 + 0.35f) / 1.92f;
		for (int i = 0; i < SEG; i++) {
			float p0 = -pi + (2.0f * pi * (float)i) / SEG;
			float p1 = -pi + (2.0f * pi * (float)(i + 1)) / SEG;
			DxVtx v[4];
			float angs[2] = { p0, p1 };
			float els[2] = { e0, e1 };
			for (int k = 0; k < 4; k++) {
				float psi = angs[k & 1];
				float el = els[k >> 1];
				float ce = (float)cos(el);
				float dy = (float)sin(el) * R;
				float dz = -(float)cos(psi) * ce * R;
				v[k].x = (float)sin(psi) * ce * R;
				// Pitch stage of RotateVector (world -> view).
				v[k].y = dy * cbB - dz * sbB;
				v[k].z = dz * cbB + dy * sbB;
				v[k].diffuse = 0xFFFFFFFF;
				v[k].u = (psi + CameraAlpha) / (2.0f * pi) + scroll;
				v[k].v = (k >> 1) ? v1 : v0;
			}
			// order: 0=(p0,e0) 1=(p1,e0) 2=(p0,e1) 3=(p1,e1) -> tris (0,1,3)(0,3,2) via two pushes
			DxVtx a = v[0], b = v[1], c = v[3], d = v[2];
			DxPushTri(tex, 0, a, b, c);
			DxPushTri(tex, 0, a, c, d);
		}
	}
	DxFlushBatch();
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void Render3DHardwarePosts(void)
{
}

void Hardware_ZBuffer(BOOL zb)
{
	if (!g_glRc) return;
	DxFlushBatch();
	DxFlushRhwBatch();
	g_zEnabled = zb ? TRUE : FALSE;
	if (g_zEnabled) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
}

//================ HUD / pictures / text overlay =================

// GDI text rendered into the shared DIB is presented as an alpha
// overlay at Present time (see ShowVideo).
static GLuint g_overlayTex = 0;

static void DxUpdateOverlayTexture()
{
	if (!g_glRc || !lpVideoBuf) return;
	static std::vector<DWORD> pixels;
	if (!g_overlayTex) {
		pixels.assign(1024 * 768, 0);
		glGenTextures(1, &g_overlayTex);
		if (!g_overlayTex) return;
		glBindTexture(GL_TEXTURE_2D, g_overlayTex);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1024, 768, 0, GL_RGBA, GL_UNSIGNED_BYTE, &pixels[0]);
	}
	if ((int)pixels.size() != 1024 * 768) pixels.assign(1024 * 768, 0);
	const WORD* src = (const WORD*)lpVideoBuf; // 1024x768 16-bit DIB (555)
	for (int y = 0; y < 768; y++) {
		DWORD* dst = &pixels[(size_t)y * 1024];
		const WORD* row = src + y * 1024;
		for (int x = 0; x < 1024; x++) {
			WORD w = row[x];
			int r = (w >> 10) & 31, g = (w >> 5) & 31, b = w & 31;
			int a = r; if (g > a) a = g; if (b > a) b = b;
			dst[x] = DxSwapRB(D3DCOLOR_ARGB((a << 3) | (a >> 2), (r << 3) | (r >> 2), (g << 3) | (g >> 2), (b << 3) | (b >> 2)));
		}
	}
	glBindTexture(GL_TEXTURE_2D, g_overlayTex);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, 768, GL_RGBA, GL_UNSIGNED_BYTE, &pixels[0]);
}

void FXPutBitMap(int x0, int y0, int w, int h, int smw, LPVOID lpData)
{
	(void)smw;
	if (!lpData || w <= 0 || h <= 0) return;
	GLuint tex = DxGetTexture(lpData, w, h, HARD3D ? 0 : 1, w * h);
	DxDrawRhwQuad(tex, (float)x0, (float)y0, (float)(x0 + w), (float)(y0 + h), 0xFFFFFFFF, FALSE);
}

void DrawPicture(int x, int y, TPicture& pic)
{
	if (!pic.lpImage || pic.W <= 0 || pic.H <= 0) return;
	GLuint tex = DxPictureTexture(pic);
	DxDrawRhwQuad(tex, (float)x, (float)y, (float)(x + pic.W), (float)(y + pic.H), 0xFFFFFFFF, FALSE);
}

void Render_Cross(int sx, int sy, float sizeUnknown, bool findvalueUnknown)
{
	// Crosshair: port of the DIB pixel loops in CE_RenderSoft.cpp
	if (!lpVideoBuf) return;
	float LineSize = sizeUnknown;
	bool DrawGap = findvalueUnknown;
	int w = int(LineSize);
	int gapsize = 0;
	if (DrawGap) gapsize = int(Weapon.shakel * 10);
	WORD color = 0;
	for (int t = 0; t <= 1; t++) {
		if (t) { color = (12 << 5); sx -= 1; sy -= 1; }
		for (int x = -w + 1; x < (w / 18) - 1; x++) {
			int offset = (sy << 10) + (sx + x) - gapsize;
			if (offset < 0 || offset >= 1024 * 768) continue;
			WORD C = *((WORD*)lpVideoBuf + offset);
			*((WORD*)lpVideoBuf + offset) = ((C & 0x7BDE) >> 1) + color;
		}
		for (int x = -w + 1; x < (w / 18) - 1; x++) {
			int offset = (sy << 10) + (sx + x) + w + gapsize;
			if (offset < 0 || offset >= 1024 * 768) continue;
			WORD C = *((WORD*)lpVideoBuf + offset);
			*((WORD*)lpVideoBuf + offset) = ((C & 0x7BDE) >> 1) + color;
		}
		for (int y = -w + 1; y < (w / 18); y++) {
			int offset = ((sy + y - gapsize) << 10) + sx;
			if (offset < 0 || offset >= 1024 * 768) continue;
			WORD C = *((WORD*)lpVideoBuf + offset);
			*((WORD*)lpVideoBuf + offset) = ((C & 0x7BDE) >> 1) + color;
		}
		for (int y = -w + 1; y < (w / 18); y++) {
			int offset = ((sy + y + gapsize + w) << 10) + sx;
			if (offset < 0 || offset >= 1024 * 768) continue;
			WORD C = *((WORD*)lpVideoBuf + offset);
			*((WORD*)lpVideoBuf + offset) = ((C & 0x7BDE) >> 1) + color;
		}
	}
}

void Render_LifeInfo(int li)
{
	if (li < 0 || li >= ChCount) return;
	HFONT oldfont = (HFONT)SelectObject(hdcCMain, fnt_Small);
	int ctype = Characters[li].CType;
	int subai = Characters[li].SUBAI;
	char t[128];
	int x = VideoCX + WinW / 64;
	int y = VideoCY + (int)(WinH / 6.8);
	DxPrintText(x, y, DinoInfo[ctype][subai].Name, 0x0000B000);
	if (OptSys)
		sprintf(t, "Weight: %3.2ft ", DinoInfo[ctype][subai].Mass * Characters[li].scale * Characters[li].scale / 0.907);
	else
		sprintf(t, "Weight: %3.2fT ", DinoInfo[ctype][subai].Mass * Characters[li].scale * Characters[li].scale);
	DxPrintText(x, y + 16, t, 0x0000B000);
	int R = (int)(VectorLength(SubVectors(Characters[li].pos, PlayerPos)) * 3 / 64.f);
	if (OptSys) sprintf(t, "Distance: %dft ", R);
	else sprintf(t, "Distance: %dm  ", R / 3);
	DxPrintText(x, y + 32, t, 0x0000B000);
	SelectObject(hdcCMain, oldfont);
}

void DrawTrophyText(int x0, int y0)
{
	if (TrophyBody < 0) return;
	HFONT oldfont = (HFONT)SelectObject(hdcCMain, fnt_Small);
	int x;
	int tc = TrophyBody;
	int dtype = TrophyRoom.Body[tc].ctype;
	int time = TrophyRoom.Body[tc].time;
	int date = TrophyRoom.Body[tc].date;
	int wep = TrophyRoom.Body[tc].weapon;
	int score = TrophyRoom.Body[tc].score;
	float scale = TrophyRoom.Body[tc].scale;
	float range = TrophyRoom.Body[tc].range;
	char t[128];
	x0 += 16; y0 += 18;
	x = x0;
	DxPrintText(x, y0, "Name: ", 0x00BFBFBF); x += GetTextW(hdcCMain, "Name: ");
	DxPrintText(x, y0, DinoInfo[dtype][0].Name, 0x0000BFBF);
	x = x0;
	DxPrintText(x, y0 + 16, "Weight: ", 0x00BFBFBF); x += GetTextW(hdcCMain, "Weight: ");
	if (OptSys) sprintf(t, "%3.2ft ", DinoInfo[dtype][0].Mass * scale * scale / 0.907);
	else sprintf(t, "%3.2fT ", DinoInfo[dtype][0].Mass * scale * scale);
	DxPrintText(x, y0 + 16, t, 0x0000BFBF); x += GetTextW(hdcCMain, t);
	DxPrintText(x, y0 + 16, "Length: ", 0x00BFBFBF); x += GetTextW(hdcCMain, "Length: ");
	if (OptSys) sprintf(t, "%3.2fft", DinoInfo[dtype][0].Length * scale / 0.3);
	else sprintf(t, "%3.2fm", DinoInfo[dtype][0].Length * scale);
	DxPrintText(x, y0 + 16, t, 0x0000BFBF);
	x = x0;
	DxPrintText(x, y0 + 32, "Weapon: ", 0x00BFBFBF); x += GetTextW(hdcCMain, "Weapon: ");
	wsprintf(t, "%s    ", WeapInfo[wep].Name);
	DxPrintText(x, y0 + 32, t, 0x0000BFBF); x += GetTextW(hdcCMain, t);
	DxPrintText(x, y0 + 32, "Score: ", 0x00BFBFBF); x += GetTextW(hdcCMain, "Score: ");
	wsprintf(t, "%d", score);
	DxPrintText(x, y0 + 32, t, 0x0000BFBF);
	x = x0;
	DxPrintText(x, y0 + 48, "Range of kill: ", 0x00BFBFBF); x += GetTextW(hdcCMain, "Range of kill: ");
	if (OptSys) sprintf(t, "%3.1fft", range / 0.3);
	else sprintf(t, "%3.1fm", range);
	DxPrintText(x, y0 + 48, t, 0x0000BFBF);
	x = x0;
	DxPrintText(x, y0 + 64, "Date: ", 0x00BFBFBF); x += GetTextW(hdcCMain, "Date: ");
	if (OptSys) wsprintf(t, "%d.%d.%d   ", ((date >> 10) & 255), (date & 255), date >> 20);
	else wsprintf(t, "%d.%d.%d   ", (date & 255), ((date >> 10) & 255), date >> 20);
	DxPrintText(x, y0 + 64, t, 0x0000BFBF); x += GetTextW(hdcCMain, t);
	DxPrintText(x, y0 + 64, "Time: ", 0x00BFBFBF); x += GetTextW(hdcCMain, "Time: ");
	wsprintf(t, "%d:%02d", ((time >> 10) & 255), (time & 255));
	DxPrintText(x, y0 + 64, t, 0x0000BFBF);
	SelectObject(hdcCMain, oldfont);
}

void DrawCircle(int x, int y, int r)
{
	// Minimal circle via DIB pixels (presented through the text overlay).
	if (!lpVideoBuf) return;
	for (int yy = -r; yy <= r; yy++)
		for (int xx = -r; xx <= r; xx++) {
			int d = xx * xx + yy * yy;
			if (d > r * r || d < (r - 1) * (r - 1)) continue;
			int px = x + xx, py = y + yy;
			if (px < 0 || py < 0 || px >= 1024 || py >= 768) continue;
			*((WORD*)lpVideoBuf + py * 1024 + px) = 31 << 5;
		}
}

// Ground blood decals left by wounded fleeing dinos: flat
// depth-tested discs on the terrain (ported from the D3D
// renderer's trail drawing). Drawn after the terrain and before
// the models (see DrawScene), so nearer geometry occludes them
// via the depth test instead of showing through.
void DrawBloodTrail()
{
	if (!BloodTrail.Count) return;
#ifdef CARN_GLES
	// Flat discs through the world batch (depth-tested, blended).
	for (int b=0; b<BloodTrail.Count; b++) {
		const Vector3d& p = BloodTrail.Trail[b].pos;
		float dx = p.x - CameraX, dy = p.y - CameraY, dz = p.z - CameraZ;
		float dist = sqrtf(dx*dx + dy*dy + dz*dz);
		if (dist > 30000.f) continue;
		int A1 = (int)(0xE0 * BloodTrail.Trail[b].LTime / 20000);
		if (A1>0xE0) A1=0xE0;
		if (A1<=0) continue;
		DWORD dc = D3DCOLOR_ARGB((DWORD)(A1 * 0.85f * 255.f / 224.f), 0x70, 0x10, 0x10);
		const float R = 26.f;
		DxVtx cen;
		cen.x = p.x; cen.y = p.y; cen.z = p.z; cen.diffuse = dc; cen.u = 0.5f; cen.v = 0.5f;
		for (int s=0; s<8; s++) {
			float a0 = s * 0.78539816f, a1 = a0 + 0.78539816f;
			DxVtx v1 = cen, v2 = cen;
			v1.x = p.x + cosf(a0)*R; v1.z = p.z + sinf(a0)*R; v1.u = 0.f; v1.v = 0.f;
			v2.x = p.x + cosf(a1)*R; v2.z = p.z + sinf(a1)*R; v2.u = 0.f; v2.v = 0.f;
			DxPushTri(g_whiteTex, 1, cen, v1, v2);
		}
	}
	return;
#else
	DxFlushBatch();
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDepthMask(GL_FALSE);
	glBegin(GL_TRIANGLES);
	for (int b=0; b<BloodTrail.Count; b++) {
		const Vector3d& p = BloodTrail.Trail[b].pos;
		float dx = p.x - CameraX, dy = p.y - CameraY, dz = p.z - CameraZ;
		float dist = sqrtf(dx*dx + dy*dy + dz*dz);
		if (dist > 30000.f) continue;
		int A1 = (int)(0xE0 * BloodTrail.Trail[b].LTime / 20000);
		if (A1>0xE0) A1=0xE0;
		if (A1<=0) continue;
		float alpha = (A1/224.f) * 0.85f;
		glColor4f(0.30f, 0.02f, 0.02f, alpha);
		const float R = 26.f;
		for (int s=0; s<8; s++) {
			float a0 = s * 0.78539816f, a1 = a0 + 0.78539816f;
			glVertex3f(p.x, p.y, p.z);
			glVertex3f(p.x + cosf(a0)*R, p.y, p.z + sinf(a0)*R);
			glVertex3f(p.x + cosf(a1)*R, p.y, p.z + sinf(a1)*R);
		}
	}
	glEnd();
	glDepthMask(GL_TRUE);
	glDisable(GL_BLEND);
#endif
}

void DrawHMap()
{
	// Weapon drawn: no map at all - neither frame nor markers.
	if (Weapon.state) return;
	// Centered on screen (see CE_RenderSoft.cpp DrawHMap). Marker
	// offsets are those of the generated land rect inside the frame
	// (+11,+23 in GenerateMapImage): CCX>>2 / pos/1024 span 0..255.
	int picX = (WinW - MapPic.W) / 2;
	int picY = (WinH - MapPic.H) / 2;
	DrawPicture(picX, picY, MapPic);
	int xx = picX + 11 + (CCX >> 2);
	int yy = picY + 23 + (CCY >> 2);
	if (yy > 0 || yy < WinH) {
		DrawCircle(xx, yy, 17);
	}
	if (RadarMode && lpVideoBuf) {
		for (int c = 0; c < ChCount; c++) {
			if (!(TargetDino & (1 << Characters[c].AI)) && Characters[c].AI != AI_PLAYERS) continue;
			if (!Characters[c].Health) continue;
			xx = picX + 11 + (int)Characters[c].pos.x / 1024;
			yy = picY + 23 + (int)Characters[c].pos.z / 1024;
			if (yy <= 0 || yy >= WinH || xx <= 0 || xx >= WinW) continue;
			WORD col = (WORD)((Characters[c].AI == AI_PLAYERS ? 31 : 30) << (Characters[c].AI == AI_PLAYERS ? 5 : 10));
			for (int dy = 0; dy < 3; dy++)
				for (int dx = 0; dx < 3; dx++)
					if (xx + dx >= 0 && yy + dy >= 0 && xx + dx < 1024 && yy + dy < 768)
						*((WORD*)lpVideoBuf + (yy + dy) * 1024 + xx + dx) = col;
		}
	}
}

void ShowControlElements(void)
{
	HFONT oldfont = (HFONT)SelectObject(hdcCMain, fnt_Small);
	SetBkMode(hdcCMain, TRANSPARENT);
	char buf[128];
	if (TIMER) {
		ENGINE_FPS = TimeDt ? 1000 / TimeDt : 0;
		wsprintf(buf, "FPS: %d", ENGINE_FPS);
		DxPrintText(WinEX - 70, 10, buf, RGB(128, 255, 128));
		wsprintf(buf, "polys: %d", dFacesCount);
		DxPrintText(WinEX - 90, 24, buf, RGB(128, 255, 128));
	}
	if (MessageList[0].timeleft && RealTime > MessageList[0].timeleft)
		DropFirstMessage();
	int lastYMSG = 10;
	if (Weapon.state)
		lastYMSG = (Weapon.BulletPic[CurrentWeapon].H * int(DoubleAmmo + 1)) + 10;
	for (int msgID = 0; msgID < MessageListCnt; msgID++) {
		if (MessageList[msgID].timeleft) {
			if ((int)timeGetTime() > MessageList[msgID].timeleft) MessageList[msgID].timeleft = 0;
			DxPrintText(10, lastYMSG, MessageList[msgID].mtext, RGB(128, 255, 128));
			lastYMSG += 14;
		}
	}
	if (TypingMode) {
		if (DEBUG_ASKFORPASS) {
			char astCover[128];
			memset(astCover, 0, 128);
			memset(astCover, '*', int(strlen(TypedText)));
			if (int(strlen(TypedText)) > 0) wsprintf(logt, "-> %s", astCover);
			else wsprintf(logt, "->");
		} else {
			wsprintf(logt, "-> %s", TypedText);
		}
		if (ConsolePic.W > 0 && ConsolePic.lpImage) {
			for (int times = 0; times < (WinW / 32); times++)
				DrawPicture(times * 32, 0, ConsolePic);
		}
		int CommandLogIndexDynamic = 0;
		if (CommandLogIndex == -1)
			CommandLogIndexDynamic = max(CommandLogCnt - ((256 - 16) / 16), 0);
		else
			CommandLogIndexDynamic = CommandLogIndex;
		for (int cmdlg = CommandLogIndexDynamic; cmdlg < CommandLogCnt && 16 * (cmdlg - CommandLogIndexDynamic) < 256 - 16; cmdlg++)
			DxPrintText(5, 16 * (cmdlg - CommandLogIndexDynamic), CommandLog[cmdlg].mtext, RGB(91, 91, 91));
		DxPrintText(5, 256 - 16, logt, RGB(128, 255, 128));
	}
	if (DEBUG_ASKFORPASS) {
		wsprintf(logt, "- Enter Password Now and Press Enter -");
		DxPrintText((WinW / 2) - (GetTextW(hdcMain, TypedText) / 2), WinH / 2 - 14, logt, RGB(180, 0, 0));
		if (!TypingMode) TypingMode = TRUE;
	}
	if (ExitTime && ExitTime <= 4000) {
		int y = WinH / 3;
		wsprintf(buf, "Preparing for evacuation...");
		DxPrintText(VideoCX - GetTextW(hdcMain, buf) / 2, y, buf, RGB(128, 255, 128));
		wsprintf(buf, "%d seconds left.", 1 + ExitTime / 1000);
		DxPrintText(VideoCX - GetTextW(hdcMain, buf) / 2, y + 18, buf, RGB(128, 255, 128));
	} else if (ExitTime) {
		int y = WinH / 3;
		wsprintf(buf, "Connecting to Base... Please Stand By");
		DxPrintText(VideoCX - GetTextW(hdcMain, buf) / 2, y, buf, RGB(128, 255, 128));
	}
	if (strlen(USE_MESSAGE) > 0)
		DxPrintText(VideoCX - GetTextW(hdcMain, USE_MESSAGE) / 2, WinH / 3, USE_MESSAGE, RGB(128, 255, 128));
	SelectObject(hdcCMain, oldfont);
}

void CopyHARDToDIB(void)
{
}

//================ device lifecycle =================

void Init3DHardware(void)
{
	PrintLog("[GL] Initializing OpenGL context (1024x768 fullscreen)\n");
	// Switch display mode like the software renderer's DirectDraw
	// exclusive fullscreen, so the 1024x768 viewport fills the screen
	// (and restored in ShutDown3DHardware). Skipped in windowed mode.
	if (!g_Windowed) {
		DEVMODE dm;
		memset(&dm, 0, sizeof(dm));
		dm.dmSize = sizeof(dm);
		dm.dmPelsWidth = SCREEN_WIDTH;
		dm.dmPelsHeight = SCREEN_HEIGHT;
		dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
		LONG res = ChangeDisplaySettings(&dm, CDS_FULLSCREEN);
		wsprintf(logt, "[GL] ChangeDisplaySettings %dx%d -> %ld\n", SCREEN_WIDTH, SCREEN_HEIGHT, res);
		PrintLog(logt);
	} else {
		PrintLog("[GL] Windowed mode: display mode unchanged\n");
	}
	// Sets WinW/WinH/VideoCX/VideoCY/CameraW/CameraH used by common code.
	SetVideoMode(SCREEN_WIDTH, SCREEN_HEIGHT);

	g_glHdc = GetDC(hwndMain);
	if (!g_glHdc) { PrintLog("[GL] ERROR: GetDC failed\n"); DoHalt("OpenGL GetDC failed"); return; }

	PIXELFORMATDESCRIPTOR pfd;
	memset(&pfd, 0, sizeof(pfd));
	pfd.nSize = sizeof(pfd);
	pfd.nVersion = 1;
	pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
	pfd.iPixelType = PFD_TYPE_RGBA;
	pfd.cColorBits = 32;
	pfd.cDepthBits = 24;
	pfd.cStencilBits = 8;
	pfd.iLayerType = PFD_MAIN_PLANE;
	int pf = ChoosePixelFormat(g_glHdc, &pfd);
	if (!pf || !SetPixelFormat(g_glHdc, pf, &pfd)) {
		PrintLog("[GL] ERROR: Choose/SetPixelFormat failed\n");
		DoHalt("OpenGL pixel format failed");
		return;
	}
	g_glRc = wglCreateContext(g_glHdc);
	if (!g_glRc || !wglMakeCurrent(g_glHdc, g_glRc)) {
		PrintLog("[GL] ERROR: wglCreateContext/MakeCurrent failed\n");
		DoHalt("OpenGL context failed");
		return;
	}
	PrintLog("[GL] context ok\n");

#ifdef CARN_GLES
	if (!DxGLInitES()) { DoHalt("OpenGL ES shader init failed"); return; }
#endif
#ifdef _linux
	if (!g_Windowed) WinCompat_SetFullscreen(TRUE);
	WinCompat_ApplyViewport(SCREEN_WIDTH, SCREEN_HEIGHT);
#else
	glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
#endif
#ifndef CARN_GLES
	glEnable(GL_TEXTURE_2D);
#endif
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LEQUAL);
#ifndef CARN_GLES
	glDisable(GL_CULL_FACE);
	glDisable(GL_LIGHTING);
	glDisable(GL_FOG);
#endif
	glDisable(GL_BLEND);
#ifndef CARN_GLES
	glDisable(GL_ALPHA_TEST);
#endif
	glClearColor(0.0f, 40.0f / 255.0f, 100.0f / 255.0f, 1.0f);

	g_projNearSet = TRUE;
	DxSetNearProj(FALSE);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	// Raise the window above everything else (fullscreen) / bring to
	// front (windowed): a plain popup window launched by the menu can
	// otherwise stay hidden behind other apps while the display mode
	// has switched and audio is already playing.
	ActivateGameWindow();
}

void Activate3DHardware(void)
{
	// The GL context is kept across focus loss (MainWndProc no longer
	// shuts the hardware down on deactivate for _gl): just rebind it
	// and re-apply viewport/projection in case the mode changed.
	if (!g_glRc) { Init3DHardware(); return; }
	if (!g_Windowed) {
		DEVMODE dm;
		memset(&dm, 0, sizeof(dm));
		dm.dmSize = sizeof(dm);
		dm.dmPelsWidth = SCREEN_WIDTH;
		dm.dmPelsHeight = SCREEN_HEIGHT;
		dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT;
		ChangeDisplaySettings(&dm, CDS_FULLSCREEN);
	}
	// StartLoading shrinks the window to the loading splash; restore
	// the full game window size/position before presenting again.
	SetVideoMode(SCREEN_WIDTH, SCREEN_HEIGHT);
	wglMakeCurrent(g_glHdc, g_glRc);
#ifdef _linux
	if (!g_Windowed) WinCompat_SetFullscreen(TRUE);
	WinCompat_ApplyViewport(SCREEN_WIDTH, SCREEN_HEIGHT);
#else
	glViewport(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT);
#endif
	g_projNearSet = TRUE;
	DxSetNearProj(FALSE);
	ActivateGameWindow();
}

void ShutDown3DHardware(void)
{
#ifdef _linux
	// Restart (ESC+R) must not tear down the GL context or leave
	// fullscreen: destroy/recreate around SDL fullscreen toggles
	// crashes on real X11/Wayland (X errors kill the process).
	// The context and texture cache survive a hunt restart;
	// Activate3DHardware simply rebinds them.
	if (RestartMode) return;
#endif
	if (g_glRc) {
		wglMakeCurrent(g_glHdc, g_glRc);
		for (int i = 0; i < g_texCacheCount; i++) if (g_texCache[i].tex) glDeleteTextures(1, &g_texCache[i].tex);
		g_texCacheCount = 0;
		if (g_overlayTex) { glDeleteTextures(1, &g_overlayTex); g_overlayTex = 0; }
		wglMakeCurrent(NULL, NULL);
		wglDeleteContext(g_glRc);
		g_glRc = NULL;
#ifdef _linux
		WinCompat_SetFullscreen(FALSE);
#endif
	}
	if (g_glHdc) { ReleaseDC(hwndMain, g_glHdc); g_glHdc = NULL; }
	if (!g_Windowed) ChangeDisplaySettings(NULL, 0); // restore desktop mode
}

void ShowVideo(void)
{
	if (!g_glRc) return;
	DxFlushBatch();
	DxFlushRhwBatch();
	// Present GDI text/HUD pixels drawn into the shared DIB this frame.
	DxUpdateOverlayTexture();
	if (g_overlayTex)
		DxDrawRhwQuad(g_overlayTex, 0, 0, (float)SCREEN_WIDTH, (float)SCREEN_HEIGHT, 0xFFFFFFFF, TRUE);

	// Fade in/out, mirroring CE_RenderSoft.cpp ShowVideo: FADING is
	// advanced here (fade-in counts up to 60+, fade-out counts down
	// near ExitTime end). Without this the exit countdown in
	// CE_Game.cpp never sees FADING<=0 and runs into negatives, and
	// the initial fade-in never happens.
	if (FADE_IN && FADING <= 50) {
		FADING += 4;
		if (FADING > 65) FADING = 65;
	} else if (FADE_IN) {
		FADING = 0;
		FADE_IN = FALSE;
	}
	if (ExitTime || RestartMode) {
		if (FADING > 1 && ((ExitTime && ExitTime < 1300) || RestartMode) && MyHealth)
			FADING -= 2;
		else if (RestartMode) {
			FADING = 0;
			_GameState = 0;
		}
	}
	if (FADE_IN || ExitTime || RestartMode) {
		int fi = FADING; if (fi < 0) fi = 0; if (fi > 60) fi = 60;
		float a = 1.0f - fi / 60.0f;
		if (a > 0.01f) {
			DxSetNearProj(TRUE);
#ifdef CARN_GLES
			{
				DWORD dc = D3DCOLOR_ARGB((DWORD)(a * 255.f), 0, 0, 0);
				DxVtx q[6] = {
					{ 0, 0, 0.f, dc, 0.f, 0.f }, { SCREEN_WIDTH, 0, 0.f, dc, 0.f, 0.f }, { 0, SCREEN_HEIGHT, 0.f, dc, 0.f, 0.f },
					{ SCREEN_WIDTH, 0, 0.f, dc, 0.f, 0.f }, { SCREEN_WIDTH, SCREEN_HEIGHT, 0.f, dc, 0.f, 0.f }, { 0, SCREEN_HEIGHT, 0.f, dc, 0.f, 0.f },
				};
				glBindTexture(GL_TEXTURE_2D, g_whiteTex);
				glUniform1i(g_uAlphaTest, 0);
				glEnable(GL_BLEND);
				glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
				glDisable(GL_DEPTH_TEST);
				DxESSetPointers(q);
				glDrawArrays(GL_TRIANGLES, 0, 6);
				glDisable(GL_BLEND);
				if (g_zEnabled) glEnable(GL_DEPTH_TEST);
			}
#else
			glDisable(GL_TEXTURE_2D);
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			glDisable(GL_ALPHA_TEST);
			glDisable(GL_DEPTH_TEST);
			glColor4f(0, 0, 0, a);
			glBegin(GL_QUADS);
			glVertex2f(0, 0); glVertex2f(SCREEN_WIDTH, 0);
			glVertex2f(SCREEN_WIDTH, SCREEN_HEIGHT); glVertex2f(0, SCREEN_HEIGHT);
			glEnd();
			glColor4f(1, 1, 1, 1);
			glDisable(GL_BLEND);
			glEnable(GL_TEXTURE_2D);
			if (g_zEnabled) glEnable(GL_DEPTH_TEST);
#endif
			DxSetNearProj(FALSE);
		}
	}
	glFlush();
	SwapBuffers(g_glHdc);
	// Clear the DIB text layer for the next frame.
	if (lpVideoBuf) FillMemory(lpVideoBuf, 1024 * 768 * 2, 0);
}

#endif
