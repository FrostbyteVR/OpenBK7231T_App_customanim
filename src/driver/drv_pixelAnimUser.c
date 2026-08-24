// User-supplied WS2812B etc animations, loaded from LittleFS.
//
// The full guide, with worked examples, is in docs/pixelAnimations.md; example
// files ready to upload are in docs/anims. What follows is a summary.
//
// Animations live in the LFS directory "anims". Every regular file there
// becomes an entry in the PixelAnim list (and therefore in the web panel and
// in the Home Assistant effect list). The only reserved name is "hidden.txt",
// which stores which entries the user has hidden.
//
// A file has an optional header and a body. Blank lines, lines starting with
// '#' and lines starting with '//' are ignored.
//
//   Header keys:
//     name=My Comet     display name; defaults to the file name without extension
//     speed=2           tick divider applied when the animation is selected
//
//   The body is either a list of frames or a list of ops.
//
//   Frame mode - used when at least one 'frame' line is present. Frames are
//   played back one per tick and looped. A frame shorter than the strip is
//   tiled, so a file is not tied to a fixed pixel count:
//
//     frame FF0000 FF0000 0000FF 0000FF
//     frame 0000FF 0000FF FF0000 FF0000
//
//   Op mode - the whole program runs once per tick. Every op is implemented
//   natively and works on the whole strip, so a typical program is a handful
//   of lines per frame rather than one line per pixel:
//
//     fade 48
//     shift 1
//     pixel 0 $r $g $b
//
//   Numeric arguments are expressions (see CMD_EvaluateExpression) and may use
//   $t (frame counter), $n (pixel count), $r/$g/$b (the current LED base color)
//   and $v0..$v7 (variables written with 'set').
//
#include "../new_common.h"
#include "../new_pins.h"
#include "../new_cfg.h"

#if ENABLE_DRIVER_PIXELANIM

#include "../cmnds/cmd_public.h"
#include "../cmnds/cmd_local.h"
#include "../logging/logging.h"
#include "../littlefs/our_lfs.h"
#include "drv_local.h"
#include <math.h>

// how many bytes we read from a file just to pick up its "name=" header
#define PA_HEADER_PEEK 192
#define PA_MAX_OP_ARGS 8
#define PA_NUM_VARS 8
// a single op line may not be longer than this once variables are substituted
#define PA_EXPR_BUFFER 128

typedef enum {
	PA_OP_FILL,
	PA_OP_CLEAR,
	PA_OP_FADE,
	PA_OP_SHIFT,
	PA_OP_PIXEL,
	PA_OP_GRADIENT,
	PA_OP_RAINBOW,
	PA_OP_CHASE,
	PA_OP_SPARKLE,
	PA_OP_HEAT,
	PA_OP_SET,
} paOpCode_t;

// an op argument is either a plain number (resolved once, at parse time)
// or an expression that has to be evaluated every frame
typedef struct paArg_s {
	char *expr;
	float value;
} paArg_t;

typedef struct paOp_s {
	byte op;
	byte numArgs;
	paArg_t args[PA_MAX_OP_ARGS];
	struct paOp_s *next;
} paOp_t;

typedef struct paFrame_s {
	int numPixels;
	byte *rgb;
	struct paFrame_s *next;
} paFrame_t;

// one parsed animation file, only ever one is loaded at a time
typedef struct paProgram_s {
	int speed;
	paOp_t *ops;
	paFrame_t *frames;
	int numFrames;
	// runtime state
	int t;
	paFrame_t *curFrame;
	float vars[PA_NUM_VARS];
} paProgram_t;

// one entry of the "anims" directory listing - only the name is kept in RAM,
// the file itself is parsed on demand when the animation is selected
typedef struct paUserAnim_s {
	char *fname;
	char *name;
	struct paUserAnim_s *next;
} paUserAnim_t;

static paUserAnim_t *g_userAnims = 0;
static int g_userAnimCount = 0;
static paProgram_t *g_loaded = 0;

static const struct {
	const char *name;
	byte op;
	byte numArgs;
} g_paOpTable[] = {
	{ "fill",		PA_OP_FILL,		3 },
	{ "clear",		PA_OP_CLEAR,	0 },
	{ "fade",		PA_OP_FADE,		1 },
	{ "shift",		PA_OP_SHIFT,	1 },
	{ "pixel",		PA_OP_PIXEL,	4 },
	{ "gradient",	PA_OP_GRADIENT,	8 },
	{ "rainbow",	PA_OP_RAINBOW,	2 },
	{ "chase",		PA_OP_CHASE,	5 },
	{ "sparkle",	PA_OP_SPARKLE,	4 },
	{ "heat",		PA_OP_HEAT,		2 },
	{ "set",		PA_OP_SET,		2 },
};
static const int g_paNumOps = sizeof(g_paOpTable) / sizeof(g_paOpTable[0]);

//////////////////////////////////////////////////////////////////////////////
// text helpers
//////////////////////////////////////////////////////////////////////////////

static const char *PA_SkipSpaces(const char *p) {
	while (*p == ' ' || *p == '\t' || *p == '\r') {
		p++;
	}
	return p;
}
// copies the next whitespace-delimited token into 'out', returns the position
// after it, or 0 when the line has no more tokens
static const char *PA_NextToken(const char *p, char *out, int outSize) {
	int len = 0;

	p = PA_SkipSpaces(p);
	if (*p == 0 || *p == '\n') {
		return 0;
	}
	while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && *p != ',') {
		if (len < outSize - 1) {
			out[len++] = *p;
		}
		p++;
	}
	out[len] = 0;
	if (*p == ',') {
		p++;
	}
	return len ? p : 0;
}
static int PA_HexDigit(char c) {
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}
// parses "RRGGBB" or "#RRGGBB" into three bytes, returns false on anything else
static bool PA_ParseHexColor(const char *s, byte *dst) {
	int i, hi, lo;

	if (*s == '#') {
		s++;
	}
	// exactly six hex digits, checked up front so that a shorter token is
	// rejected before we start reading pairs of characters
	if (strlen(s) != 6) {
		return false;
	}
	for (i = 0; i < 3; i++) {
		hi = PA_HexDigit(s[i * 2]);
		lo = PA_HexDigit(s[i * 2 + 1]);
		if (hi < 0 || lo < 0) {
			return false;
		}
		dst[i] = (byte)((hi << 4) | lo);
	}
	return true;
}

//////////////////////////////////////////////////////////////////////////////
// program memory management
//////////////////////////////////////////////////////////////////////////////

static void PA_FreeProgram(paProgram_t *p) {
	paOp_t *op;
	paFrame_t *f;
	int i;

	if (p == 0) {
		return;
	}
	while (p->ops) {
		op = p->ops;
		p->ops = op->next;
		for (i = 0; i < op->numArgs; i++) {
			if (op->args[i].expr) {
				free(op->args[i].expr);
			}
		}
		free(op);
	}
	while (p->frames) {
		f = p->frames;
		p->frames = f->next;
		free(f->rgb);
		free(f);
	}
	free(p);
}

//////////////////////////////////////////////////////////////////////////////
// parser
//////////////////////////////////////////////////////////////////////////////

// stores one op argument, pre-resolving it when it is a plain number so that
// the common case costs nothing at runtime
static void PA_SetArg(paArg_t *arg, const char *token) {
	char *end;
	float v;

	arg->expr = 0;
	v = (float)strtod(token, &end);
	if (end != token && *end == 0) {
		arg->value = v;
		return;
	}
	arg->value = 0;
	arg->expr = strdup(token);
}
static void PA_AddOp(paProgram_t *p, paOp_t *op) {
	paOp_t *tail = p->ops;

	op->next = 0;
	if (tail == 0) {
		p->ops = op;
		return;
	}
	while (tail->next) {
		tail = tail->next;
	}
	tail->next = op;
}
static void PA_AddFrame(paProgram_t *p, paFrame_t *f) {
	paFrame_t *tail = p->frames;

	f->next = 0;
	if (tail == 0) {
		p->frames = f;
	}
	else {
		while (tail->next) {
			tail = tail->next;
		}
		tail->next = f;
	}
	p->numFrames++;
}
// "frame FF0000 00FF00 ..." - colors may be separated by spaces or commas.
// Counted first and allocated once, rather than grown color by color.
static void PA_ParseFrameLine(paProgram_t *p, const char *line) {
	char token[16];
	byte rgb[3];
	const char *at;
	byte *data;
	int count = 0;
	paFrame_t *f;

	at = line;
	while ((at = PA_NextToken(at, token, sizeof(token))) != 0) {
		if (PA_ParseHexColor(token, rgb)) {
			count++;
		}
		else {
			ADDLOG_ERROR(LOG_FEATURE_CMD, "PixelAnim: bad color '%s' in frame line", token);
		}
	}
	if (count == 0) {
		return;
	}
	data = (byte*)malloc(count * 3);
	if (data == 0) {
		return;
	}
	count = 0;
	at = line;
	while ((at = PA_NextToken(at, token, sizeof(token))) != 0) {
		if (!PA_ParseHexColor(token, rgb)) {
			continue;
		}
		data[count * 3 + 0] = rgb[0];
		data[count * 3 + 1] = rgb[1];
		data[count * 3 + 2] = rgb[2];
		count++;
	}
	f = (paFrame_t*)malloc(sizeof(paFrame_t));
	if (f == 0) {
		free(data);
		return;
	}
	memset(f, 0, sizeof(paFrame_t));
	f->numPixels = count;
	f->rgb = data;
	PA_AddFrame(p, f);
}
static void PA_ParseOpLine(paProgram_t *p, const char *keyword, const char *rest) {
	char token[PA_EXPR_BUFFER];
	const char *at;
	paOp_t *op;
	int found, i;

	for (found = 0; found < g_paNumOps; found++) {
		if (!wal_stricmp(keyword, g_paOpTable[found].name)) {
			break;
		}
	}
	if (found == g_paNumOps) {
		ADDLOG_ERROR(LOG_FEATURE_CMD, "PixelAnim: unknown op '%s'", keyword);
		return;
	}
	op = (paOp_t*)malloc(sizeof(paOp_t));
	if (op == 0) {
		return;
	}
	memset(op, 0, sizeof(paOp_t));
	op->op = g_paOpTable[found].op;

	at = rest;
	while (op->numArgs < PA_MAX_OP_ARGS && (at = PA_NextToken(at, token, sizeof(token))) != 0) {
		PA_SetArg(&op->args[op->numArgs], token);
		op->numArgs++;
	}
	if (op->numArgs < g_paOpTable[found].numArgs) {
		ADDLOG_ERROR(LOG_FEATURE_CMD, "PixelAnim: op '%s' needs %i args, got %i",
			keyword, g_paOpTable[found].numArgs, op->numArgs);
		for (i = 0; i < op->numArgs; i++) {
			if (op->args[i].expr) {
				free(op->args[i].expr);
			}
		}
		free(op);
		return;
	}
	PA_AddOp(p, op);
}
// returns the value of "key=" if the line starts with it, otherwise 0
static const char *PA_MatchHeader(const char *line, const char *key) {
	int len = strlen(key);

	if (wal_strnicmp(line, key, len)) {
		return 0;
	}
	if (line[len] != '=') {
		return 0;
	}
	return PA_SkipSpaces(line + len + 1);
}
// strips a trailing newline and trailing whitespace in place
static void PA_TrimEnd(char *s) {
	int len = strlen(s);

	while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r' ||
		s[len - 1] == ' ' || s[len - 1] == '\t')) {
		s[--len] = 0;
	}
}
// splits 'text' into lines in place and feeds them to the parser
static paProgram_t *PA_ParseText(char *text) {
	paProgram_t *p;
	char *line, *next;
	char keyword[24];
	const char *val, *rest;

	p = (paProgram_t*)malloc(sizeof(paProgram_t));
	if (p == 0) {
		return 0;
	}
	memset(p, 0, sizeof(paProgram_t));
	p->speed = -1;

	line = text;
	while (line && *line) {
		next = strchr(line, '\n');
		if (next) {
			*next = 0;
			next++;
		}
		PA_TrimEnd(line);
		line = (char*)PA_SkipSpaces(line);

		if (*line == 0 || *line == '#' || (line[0] == '/' && line[1] == '/')) {
			line = next;
			continue;
		}
		if (PA_MatchHeader(line, "name") != 0) {
			// the display name is picked up by the directory scan
			line = next;
			continue;
		}
		if ((val = PA_MatchHeader(line, "speed")) != 0) {
			p->speed = atoi(val);
			line = next;
			continue;
		}
		keyword[0] = 0;
		rest = PA_NextToken(line, keyword, sizeof(keyword));
		if (!wal_stricmp(keyword, "frame")) {
			PA_ParseFrameLine(p, rest ? rest : "");
		}
		else {
			PA_ParseOpLine(p, keyword, rest ? rest : "");
		}
		line = next;
	}
	return p;
}

//////////////////////////////////////////////////////////////////////////////
// expression evaluation
//////////////////////////////////////////////////////////////////////////////

// replaces the animation variables in 'in' with their current values and hands
// the result to the shared expression evaluator
static float PA_EvalExpression(paProgram_t *p, const char *in) {
	char buffer[PA_EXPR_BUFFER];
	int at = 0;
	float value;
	bool bResolved;
	char tmp[24];
	int len, i;

	while (*in && at < (int)sizeof(buffer) - 1) {
		if (*in != '$') {
			buffer[at++] = *in++;
			continue;
		}
		bResolved = true;
		value = 0;
		switch (in[1]) {
		case 't': case 'T': value = (float)p->t; break;
		case 'n': case 'N': value = (float)pixel_count; break;
		case 'r': case 'R': value = led_baseColors[0]; break;
		case 'g': case 'G': value = led_baseColors[1]; break;
		case 'b': case 'B': value = led_baseColors[2]; break;
		case 'v': case 'V':
			i = in[2] - '0';
			if (i >= 0 && i < PA_NUM_VARS) {
				value = p->vars[i];
			}
			else {
				bResolved = false;
			}
			break;
		default:
			bResolved = false;
			break;
		}
		if (!bResolved) {
			// not one of ours - let the shared evaluator deal with it
			buffer[at++] = *in++;
			continue;
		}
		snprintf(tmp, sizeof(tmp), "%.4f", value);
		len = strlen(tmp);
		if (at + len >= (int)sizeof(buffer) - 1) {
			break;
		}
		memcpy(buffer + at, tmp, len);
		at += len;
		// skip '$', the letter, and the digit of $vN
		in += (in[1] == 'v' || in[1] == 'V') ? 3 : 2;
	}
	buffer[at] = 0;
	return CMD_EvaluateExpression(buffer, 0);
}
static float PA_Arg(paProgram_t *p, paOp_t *op, int idx) {
	if (idx >= op->numArgs) {
		return 0;
	}
	if (op->args[idx].expr == 0) {
		return op->args[idx].value;
	}
	return PA_EvalExpression(p, op->args[idx].expr);
}
static int PA_ArgInt(paProgram_t *p, paOp_t *op, int idx) {
	return (int)roundf(PA_Arg(p, op, idx));
}
static byte PA_ArgByte(paProgram_t *p, paOp_t *op, int idx) {
	int v = PA_ArgInt(p, op, idx);
	if (v < 0) return 0;
	if (v > 255) return 255;
	return (byte)v;
}

//////////////////////////////////////////////////////////////////////////////
// ops
//////////////////////////////////////////////////////////////////////////////

// rotates the whole strip by 'by' pixels, wrapping around. Works on the raw
// strip bytes so it stays correct whatever the configured channel order is.
#define PA_MAX_CHANNELS 5
// kept between frames, because 'shift' typically runs on every single frame
// and allocating a scratch buffer 40 times a second fragments the heap
static byte *pa_shiftBuffer = 0;
static int pa_shiftBufferSize = 0;

static void PA_Shift(int by) {
	int i, src, needed;
	int count = (int)pixel_count;

	if (count <= 1) {
		return;
	}
	by = by % count;
	if (by == 0) {
		return;
	}
	if (by < 0) {
		by += count;
	}
	needed = count * PA_MAX_CHANNELS;
	if (needed > pa_shiftBufferSize) {
		byte *grown = (byte*)realloc(pa_shiftBuffer, needed);
		if (grown == 0) {
			return;
		}
		pa_shiftBuffer = grown;
		pa_shiftBufferSize = needed;
	}
	memset(pa_shiftBuffer, 0, needed);
	for (i = 0; i < count; i++) {
		Strip_GetPixel(i, pa_shiftBuffer + i * PA_MAX_CHANNELS);
	}
	for (i = 0; i < count; i++) {
		src = i - by;
		if (src < 0) {
			src += count;
		}
		Strip_SetPixelRaw(i, pa_shiftBuffer + src * PA_MAX_CHANNELS);
	}
}
static void PA_Gradient(int i0, int i1, byte *a, byte *b) {
	int i, span;
	float f;

	if (i1 < i0) {
		int t = i0; i0 = i1; i1 = t;
	}
	if (i0 < 0) i0 = 0;
	if (i1 >= (int)pixel_count) i1 = (int)pixel_count - 1;
	span = i1 - i0;
	for (i = i0; i <= i1; i++) {
		f = span ? (float)(i - i0) / (float)span : 0.0f;
		Strip_setPixelWithBrig(i,
			(int)(a[0] + (b[0] - a[0]) * f),
			(int)(a[1] + (b[1] - a[1]) * f),
			(int)(a[2] + (b[2] - a[2]) * f), 0, 0);
	}
}
static void PA_RunOp(paProgram_t *p, paOp_t *op) {
	byte a[3], b[3];
	int i, spacing, offset, chance, idx;

	switch (op->op) {
	case PA_OP_FILL:
		Strip_setAllPixels(PA_ArgByte(p, op, 0), PA_ArgByte(p, op, 1),
			PA_ArgByte(p, op, 2), 0, 0);
		break;
	case PA_OP_CLEAR:
		Strip_setAllPixels(0, 0, 0, 0, 0);
		break;
	case PA_OP_FADE:
		i = PA_ArgInt(p, op, 0);
		if (i < 0) i = 0;
		if (i > 255) i = 255;
		Strip_scaleAllPixels(255 - i);
		break;
	case PA_OP_SHIFT:
		PA_Shift(PA_ArgInt(p, op, 0));
		break;
	case PA_OP_PIXEL:
		Strip_setPixelWithBrig(PA_ArgInt(p, op, 0), PA_ArgByte(p, op, 1),
			PA_ArgByte(p, op, 2), PA_ArgByte(p, op, 3), 0, 0);
		break;
	case PA_OP_GRADIENT:
		a[0] = PA_ArgByte(p, op, 2); a[1] = PA_ArgByte(p, op, 3); a[2] = PA_ArgByte(p, op, 4);
		b[0] = PA_ArgByte(p, op, 5); b[1] = PA_ArgByte(p, op, 6); b[2] = PA_ArgByte(p, op, 7);
		PA_Gradient(PA_ArgInt(p, op, 0), PA_ArgInt(p, op, 1), a, b);
		break;
	case PA_OP_RAINBOW:
		PixelAnim_RenderRainbow(PA_ArgInt(p, op, 0), PA_ArgInt(p, op, 1));
		break;
	case PA_OP_CHASE:
		spacing = PA_ArgInt(p, op, 0);
		if (spacing < 1) spacing = 1;
		offset = PA_ArgInt(p, op, 1);
		a[0] = PA_ArgByte(p, op, 2); a[1] = PA_ArgByte(p, op, 3); a[2] = PA_ArgByte(p, op, 4);
		for (i = 0; i < (int)pixel_count; i++) {
			if (((i + offset) % spacing) == 0) {
				Strip_setPixelWithBrig(i, a[0], a[1], a[2], 0, 0);
			}
		}
		break;
	case PA_OP_SPARKLE:
		chance = PA_ArgInt(p, op, 0);
		a[0] = PA_ArgByte(p, op, 1); a[1] = PA_ArgByte(p, op, 2); a[2] = PA_ArgByte(p, op, 3);
		for (i = 0; i < (int)pixel_count; i++) {
			if ((rand() % 256) < chance) {
				Strip_setPixelWithBrig(i, a[0], a[1], a[2], 0, 0);
			}
		}
		break;
	case PA_OP_HEAT:
		PixelAnim_RenderFire(PA_ArgInt(p, op, 0), PA_ArgInt(p, op, 1));
		break;
	case PA_OP_SET:
		idx = PA_ArgInt(p, op, 0);
		if (idx >= 0 && idx < PA_NUM_VARS) {
			p->vars[idx] = PA_Arg(p, op, 1);
		}
		break;
	default:
		break;
	}
}

//////////////////////////////////////////////////////////////////////////////
// directory scan
//////////////////////////////////////////////////////////////////////////////

static void PA_FreeUserAnims(void) {
	paUserAnim_t *cur, *next;

	cur = g_userAnims;
	while (cur) {
		next = cur->next;
		free(cur->fname);
		free(cur->name);
		free(cur);
		cur = next;
	}
	g_userAnims = 0;
	g_userAnimCount = 0;
}
#if ENABLE_LITTLEFS

// derives a display name from a file name by dropping the extension
static char *PA_NameFromFileName(const char *fileName) {
	const char *dot = strrchr(fileName, '.');
	int len = dot ? (int)(dot - fileName) : (int)strlen(fileName);
	char *res = (char*)malloc(len + 1);

	if (res == 0) {
		return 0;
	}
	memcpy(res, fileName, len);
	res[len] = 0;
	return res;
}
static void PA_AppendUserAnim(char *fname, char *name) {
	paUserAnim_t *n, *tail;

	n = (paUserAnim_t*)malloc(sizeof(paUserAnim_t));
	if (n == 0) {
		free(fname);
		free(name);
		return;
	}
	memset(n, 0, sizeof(paUserAnim_t));
	n->fname = fname;
	n->name = name;

	tail = g_userAnims;
	if (tail == 0) {
		g_userAnims = n;
	}
	else {
		while (tail->next) {
			tail = tail->next;
		}
		tail->next = n;
	}
	g_userAnimCount++;
}

// reads at most 'bufSize-1' bytes from the start of a file - enough to pick up
// the "name=" header without loading a possibly large frame list into RAM
static bool PA_PeekHeader(const char *path, char *buf, int bufSize) {
	lfs_file_t f;
	int res;

	memset(&f, 0, sizeof(f));
	if (lfs_file_open(&lfs, &f, path, LFS_O_RDONLY) < 0) {
		return false;
	}
	res = lfs_file_read(&lfs, &f, buf, bufSize - 1);
	lfs_file_close(&lfs, &f);
	if (res < 0) {
		return false;
	}
	buf[res] = 0;
	return true;
}
// picks up "name=" from the first lines of a file, without building a program
static char *PA_ReadNameHeader(const char *path) {
	char buf[PA_HEADER_PEEK];
	char *line, *next;
	const char *val;

	if (!PA_PeekHeader(path, buf, sizeof(buf))) {
		return 0;
	}
	line = buf;
	while (line && *line) {
		next = strchr(line, '\n');
		if (next) {
			*next = 0;
			next++;
		}
		else {
			// the last chunk may be a partial line - do not trust it
			break;
		}
		PA_TrimEnd(line);
		line = (char*)PA_SkipSpaces(line);
		if ((val = PA_MatchHeader(line, "name")) != 0) {
			return *val ? strdup(val) : 0;
		}
		line = next;
	}
	return 0;
}

bool PixelAnimUser_EnsureDir(void) {
	lfs_dir_t dir;
	int res;

	if (!lfs_present()) {
		return false;
	}
	memset(&dir, 0, sizeof(dir));
	if (lfs_dir_open(&lfs, &dir, PIXELANIM_USER_DIR) >= 0) {
		lfs_dir_close(&lfs, &dir);
		return true;
	}
	res = lfs_mkdir(&lfs, PIXELANIM_USER_DIR);
	return res >= 0;
}

void PixelAnimUser_Rescan(void) {
	lfs_dir_t dir;
	struct lfs_info info;
	char path[64];
	char *name;
	int res;

	PixelAnimUser_Unselect();
	PA_FreeUserAnims();

	if (!lfs_present()) {
		return;
	}
	memset(&dir, 0, sizeof(dir));
	if (lfs_dir_open(&lfs, &dir, PIXELANIM_USER_DIR) < 0) {
		ADDLOG_DEBUG(LOG_FEATURE_CMD, "PixelAnim: no '%s' directory", PIXELANIM_USER_DIR);
		return;
	}
	do {
		res = lfs_dir_read(&lfs, &dir, &info);
		if (res <= 0) {
			break;
		}
		if (info.type != LFS_TYPE_REG) {
			continue;
		}
		if (!wal_stricmp(info.name, PIXELANIM_HIDDEN_FILE_NAME)) {
			continue;
		}
		if (snprintf(path, sizeof(path), "%s/%s", PIXELANIM_USER_DIR, info.name) >= (int)sizeof(path)) {
			ADDLOG_ERROR(LOG_FEATURE_CMD, "PixelAnim: file name too long: %s", info.name);
			continue;
		}
		name = PA_ReadNameHeader(path);
		if (name == 0) {
			name = PA_NameFromFileName(info.name);
		}
		if (name == 0) {
			continue;
		}
		PA_AppendUserAnim(strdup(path), name);
	} while (res > 0);
	lfs_dir_close(&lfs, &dir);

	ADDLOG_INFO(LOG_FEATURE_CMD, "PixelAnim: found %i user animation(s)", g_userAnimCount);
}

#else

bool PixelAnimUser_EnsureDir(void) {
	return false;
}
void PixelAnimUser_Rescan(void) {
	PixelAnimUser_Unselect();
	PA_FreeUserAnims();
}

#endif

//////////////////////////////////////////////////////////////////////////////
// public interface
//////////////////////////////////////////////////////////////////////////////

int PixelAnimUser_GetCount(void) {
	return g_userAnimCount;
}
static paUserAnim_t *PA_GetUserAnim(int idx) {
	paUserAnim_t *cur = g_userAnims;

	while (cur && idx > 0) {
		cur = cur->next;
		idx--;
	}
	return idx == 0 ? cur : 0;
}
const char *PixelAnimUser_GetName(int idx) {
	paUserAnim_t *a = PA_GetUserAnim(idx);
	return a ? a->name : 0;
}
const char *PixelAnimUser_GetFileName(int idx) {
	paUserAnim_t *a = PA_GetUserAnim(idx);
	return a ? a->fname : 0;
}
void PixelAnimUser_Unselect(void) {
	PA_FreeProgram(g_loaded);
	g_loaded = 0;
}
// releases everything this module holds, for when the driver is stopped
void PixelAnimUser_Shutdown(void) {
	PixelAnimUser_Unselect();
	PA_FreeUserAnims();
	free(pa_shiftBuffer);
	pa_shiftBuffer = 0;
	pa_shiftBufferSize = 0;
}
// loads and parses one animation file. Only the selected animation is kept in
// RAM, so switching animations frees the previous program first.
bool PixelAnimUser_Select(int idx) {
	paUserAnim_t *a = PA_GetUserAnim(idx);
	char *text;

	PixelAnimUser_Unselect();
	if (a == 0) {
		return false;
	}
	text = (char*)LFS_ReadFile(a->fname);
	if (text == 0) {
		ADDLOG_ERROR(LOG_FEATURE_CMD, "PixelAnim: failed to read %s", a->fname);
		return false;
	}
	g_loaded = PA_ParseText(text);
	free(text);

	if (g_loaded == 0) {
		return false;
	}
	if (g_loaded->ops == 0 && g_loaded->frames == 0) {
		ADDLOG_ERROR(LOG_FEATURE_CMD, "PixelAnim: %s has no frames and no ops", a->fname);
		PixelAnimUser_Unselect();
		return false;
	}
	return true;
}
// -1 when the file did not ask for a specific speed
int PixelAnimUser_GetLoadedSpeed(void) {
	return g_loaded ? g_loaded->speed : -1;
}
// paints one frame of the loaded animation. Frames are tiled across the strip
// so a short frame list works with any pixel count.
static void PA_RunFrameMode(paProgram_t *p) {
	paFrame_t *f = p->curFrame;
	int px;
	const byte *src;

	if (f == 0) {
		f = p->frames;
		if (f == 0) {
			return;
		}
	}
	for (px = 0; px < (int)pixel_count; px++) {
		src = f->rgb + (px % f->numPixels) * 3;
		Strip_setPixelWithBrig(px, src[0], src[1], src[2], 0, 0);
	}
	// loop back to the first frame at the end
	p->curFrame = f->next ? f->next : p->frames;
}
void PixelAnimUser_RunFrame(void) {
	paProgram_t *p = g_loaded;
	paOp_t *op;

	if (p == 0) {
		return;
	}
	if (p->frames) {
		PA_RunFrameMode(p);
	}
	else {
		for (op = p->ops; op; op = op->next) {
			PA_RunOp(p, op);
		}
	}
	Strip_Apply();
	p->t++;
}

//ENABLE_DRIVER_PIXELANIM
#endif
