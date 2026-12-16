/* The shaders Sailfish 1.1.6.27's home screen and apps compile (NanoEmu, MESA_GLSL=dump,
 * 9 Dec; the apps' from Qt Quick 5.2.1 and Silica 0.20.8), by the FNV-1a hash of their source without comments, whitespace
 * and Qt's precision prelude (prog.c norm()); only the hashes are kept here. */
static const struct sf_known vs_known[] = {
	{ SF_V_VCOLOR, 0xf097b6083b8a80c5ull },	/* Qt: vertex colour */
	{ SF_V_TEX, 0x6c0442ef6a0fa7e6ull },	/* Qt: texture */
	{ SF_V_DFTEXT, 0x04870f2784115fddull },	/* Qt: distance-field text */
	{ SF_V_SMOOTH, 0x703025681e80fd3cull },	/* Qt: smooth (antialiased) colour */
	{ SF_V_BLIT, 0x58539d9edc0ec8eeull },	/* eglfs: full-screen blit */
	{ SF_V_EFFECT, 0x4b9b50ce5376643cull },	/* Qt: ShaderEffect default */
	{ SF_V_GLASSHL, 0xe33fe201f9b3322cull },	/* Silica: glass with highlight */
	{ SF_V_TEXSO, 0xcdeb1dee451ff077ull },	/* texture with scale and offset */
	{ SF_V_OFFRATIO, 0x30770d85d9a76066ull },	/* Silica: glass (offset, ratio) */
	{ SF_V_GLOW, 0x2c2af27bb177fdceull },	/* Silica: glow item */
	{ SF_V_DFTEXT, 0x012d9cb1e3b92125ull },	/* Qt: native text (glyph mask; the same coordinates) */
	{ SF_V_RAMP, 0x31a4f8e3b4bae08cull },	/* Silica: opacity ramp (fading text) */
	{ SF_V_RAMP, 0x7df5451600686d3cull },	/* the same with Qt's z order added */
	{ SF_V_TEX, 0x79b74e05fc5f7647ull },	/* Qt's paint engine: texture, position as given (glyph caches grown) */
};
static const struct sf_known fs_known[] = {
	{ SF_F_VCOLOR, 0xa7726433b8083245ull },	/* Qt: vertex colour */
	{ SF_F_TEX_OP, 0xa60be278743aabe3ull },	/* Qt: texture x opacity */
	{ SF_F_TEX, 0x5be28bdfd139af9eull },	/* Qt: texture */
	{ SF_F_DFTEXT, 0x9588a3797ffffa64ull },	/* Qt: distance-field text */
	{ SF_F_TEX, 0x924fba96fd608eaeull },	/* eglfs: blit */
	{ SF_F_TEX, 0xbfa56ba624ae53d3ull },	/* Qt's paint engine: image (glyph caches grown) */
	{ SF_F_TEX_RGB_OP, 0x2c45bf1b7b16978bull },	/* opaque texture x opacity */
	{ SF_F_GLASS3, 0x6350ed906f056e8aull },	/* Silica: glass with mask */
	{ SF_F_TEX_OP, 0xbb4bbc2135e9485full },	/* texture x qt_Opacity */
	{ SF_F_COLORIZE, 0x4f2e065172dc9db4ull },	/* colorize */
	{ SF_F_GLASS2, 0xc93f5d58727af290ull },	/* Silica: glass */
	{ SF_F_GLOW, 0x4d407335fc30ba2full },	/* Silica: glow item */
	{ SF_F_TEXMASK, 0xf3236aad8274f1eaull },	/* Qt: native text, 8-bit glyphs */
	{ SF_F_GLASS2_1, 0x535923c27e3600ebull },	/* Silica: glass in an app's window (no opacity) */
	{ SF_F_RAMP, 0xca478f4f0fd26415ull },	/* Silica: opacity ramp */
};

/* Firefox OS 1.0's (Gecko 18) layer and GL helper shaders, from its libxul.so (12 Dec);
 * the BGRA ones as RGBA (gl.c keeps Gecko's pictures in their own order) */
static const struct sf_known vs_gecko[] = {
	{ SF_V_TEX, 0x6c073112f58d7ecfull },	/* copy, position as given (GL helper) */
	{ SF_V_TEX, 0xd3ac277bac759e93ull },	/* copy, position as given (GL helper) */
	{ SF_V_GECKO, 0x17c8304e3d8ec226ull },	/* a layer (sLayerMaskVS) */
	{ SF_V_GECKO, 0x4122da02eaf5a3ecull },	/* a layer (sLayerMask3DVS) */
	{ SF_V_GECKO, 0x3c52af4ba3df7965ull },	/* a layer (sLayerVS) */
	{ SF_V_TEX, 0x525b0c99213d4d43ull },	/* copy, position as given (sCopyVS) */
	{ SF_V_BLIT, 0xe3dc10a6fbe16b58ull },	/* GL helper blit */
};
static const struct sf_known fs_gecko[] = {
	{ SF_F_TEX, 0xfcc6f90f037929d4ull },	/* GL helper copy */
	{ SF_F_TEX, 0x38bbe29726bd466cull },	/* GL helper copy */
	{ SF_F_TEX_RGB_OP, 0x4459d5335164ff97ull },	/* sRGBXTextureLayerMaskFS, mask not drawn */
	{ SF_F_TEX_RGB_OP, 0x98cf35a354f2d5daull },	/* sRGBXTextureLayerFS */
	{ SF_F_TEX_OP, 0xdf20cdfa9d9b557eull },	/* sBGRATextureLayerMaskFS, mask not drawn */
	{ SF_F_TEX_RGB_OP, 0x7b025c19d6867b97ull },	/* sBGRXTextureLayerMaskFS, mask not drawn */
	{ SF_F_TEX, 0xb733b8747a2abd8eull },	/* sCopy2DFS */
	{ SF_F_UCOLOR, 0xfced7cbf3aabb694ull },	/* sSolidColorLayerFS */
	{ SF_F_TEX_OP, 0xd97b25f6e7cb10c8ull },	/* sRGBATextureLayerMask3DFS, mask not drawn */
	{ SF_F_TEX_OP, 0x12b6a432c2561fd1ull },	/* sRGBATextureLayerFS */
	{ SF_F_UCOLOR, 0xdf0416d023c24321ull },	/* sSolidColorLayerMaskFS, mask not drawn */
	{ SF_F_TEX_OP, 0xab4fab5e15f157c1ull },	/* sBGRATextureLayerFS */
	{ SF_F_TEX_RGB_OP, 0xc8974c5e52080b9aull },	/* sBGRXTextureLayerFS */
	{ SF_F_TEX_OP, 0xc9b0ef7c75c9da54ull },	/* sRGBATextureLayerMaskFS, mask not drawn */
	{ SF_F_TEX, 0x15ac59481deba4a0ull },	/* GL helper copy */
};
