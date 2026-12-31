// The Voodoo's pixel pipeline as generated Direct3D 9 pixel shaders.
#pragma once
#include "voodoo.h"

#include <d3d9.h>

#include <string>

namespace gl2d9 {

// What selects a pixel shader: the combine and fog bits of the registers.
struct ShaderKey {
    FxU32 colorPath;  // fbzColorPath: selects, combine bits, texture enable
    FxU32 fogMode;
    FxU32 tmuMode[2];  // each TMU's combine bits (0: not used)
    FxU8 tmus;         // TMUs taking part (0 without texturing)
    FxU8 chromaKey;
    FxU8 delta0;      // the ITRGB_DELTA0 constant replaces the iterated color
    FxU8 stipple;     // 0: off, 1: pattern, 2: rotated
    FxU32 blend;      // alphaMode (blend factors, alpha test): blended in the shader (0: by Direct3D)
    FxU8 depthConst;  // GR_DEPTHBUFFER_*_COMPARE_TO_BIAS: the depth tested is zaColor's (c11.x)
    FxU8 depthOut;    // the shader writes the depth (DEPTH_* bits below)
    FxU8 dstAlpha;    // blended in the shader: the target's alpha is the alpha buffer (else 1, as with no alpha planes)
    bool operator==(const ShaderKey& o) const;
};
enum : FxU8 { DEPTH_Z = 1, DEPTH_W = 2, DEPTH_BIAS = 4, DEPTH_OVERLAY = 8 };
ShaderKey MakeShaderKey(const GlideState& st, int numTmu);
// Compare to bias with depth writes: the shader of the second pass, writing the pixel's own
// depth (the first, k's, tests zaColor's).
ShaderKey DepthWriteKey(ShaderKey k, const Regs& r);
// A pass laid on a surface already drawn (overlaybias): one that doesn't write depth, or that
// adds or multiplies. Drawn without writing depth, pulled forward.
bool IsOverlay(const Regs& r);
bool ShaderUsesTexture(const ShaderKey& k, int tmu);  // the TMU's texel is read
bool ShaderPicksLevel(const ShaderKey& k, int tmu);   // and the shader says of which mipmap level
// Whether a TMU's texture combine (its textureMode) uses its own texel, as Glide's tmuMask has it.
bool TmuActive(FxU32 textureMode);
// Whether the registers' blending needs the shader (Direct3D 9 has no PREFOG_COLOR factor):
// it then reads the target from a copy (register s3) and does the alpha test itself.
bool BlendInShader(const Regs& r);
// HLSL doing it: the alpha test and blending of alphaMode on c, a and prefog against dstExpr's
// pixel (the alpha test's reference in target.y, kPsTarget). DstExpr gives alpha 1 where there
// is no alpha buffer.
std::string DstExpr(const char* sample, bool alphaBuffer);
std::string BlendCode(FxU32 alphaMode, const char* dstExpr);
// The alpha test alone (alphaMode's function), on alpha8, an expression of the 8-bit alpha
// (0..255), compared with the reference as integers: Direct3D's own test compares a float
// with its reference / 255, and equality isn't exact.
std::string AlphaTestCode(FxU32 alphaMode, const char* alpha8);
// HLSL for the fog of fogMode on c: the iterated alpha and Z as the alpha and z expressions give
// them, and tableIndex the statements that set idx, the fog table's entry (0..63, fractional).
std::string FogCode(FxU32 fogMode, const char* alpha, const char* z, const char* tableIndex);
IDirect3DPixelShader9* GetShader(IDirect3DDevice9* dev, const ShaderKey& k);  // cached; null if it can't be made
// The disk cache's shaders for these settings made at once (the device just made).
void PrewarmShaders(IDirect3DDevice9* dev);
void ReleaseShaders();
IDirect3DPixelShader9* CompileFixed(IDirect3DDevice9* dev, const char* src);

// Pixel shader constant registers (see shader.cpp's generated source).
enum {
    kPsColor0 = 0,
    kPsColor1,
    kPsFogColor,
    kPsChromaKey,
    kPsTexScale0,
    kPsTexScale1,
    kPsDetail0,
    kPsDetail1,
    kPsDelta0,
    kPsStipple,  // the pattern's four bytes (y & 3 selects one)
    kPsTarget,   // x: 1 / scale, y: the alpha test's reference (0..255), zw: 1 / the target's size
    kPsDepth,    // x: the depth of zaColor (compare to bias), as drawn; y: the depth bias; z: overlaybias
    kPsLod0,     // a TMU's LODs: x: the bias, y: the smallest, z: the largest, w: 1 if it holds the odd ones
    kPsLod1,
    kPsStippleRows,  // rotate mode's row table (s4): x: screen height - 1, y: 1 if Y flipped, zw: 1 / its size
};

}  // namespace gl2d9
