// WS2812B etc animations
// For the animations themselves credit goes to https://github.com/Electriangle
#include "../new_common.h"
#include "../new_pins.h"
#include "../new_cfg.h"

#if ENABLE_DRIVER_PIXELANIM

// Commands register, execution API and cmd tokenizer
#include "../cmnds/cmd_public.h"
#include "../mqtt/new_mqtt.h"
#include "../logging/logging.h"
#include "drv_local.h"
#include "../hal/hal_pins.h"
#include <math.h>

/*
// Usage:
startDriver SM16703P
SM16703P_Init 16
startDriver PixelAnim

*/

// Credit: https://github.com/Electriangle/RainbowCycle_Main
byte *RainbowWheel_Wheel(byte WheelPosition) {
	static byte c[3];

	if (WheelPosition < 85) {
		c[0] = WheelPosition * 3;
		c[1] = 255 - WheelPosition * 3;
		c[2] = 0;
	}
	else if (WheelPosition < 170) {
		WheelPosition -= 85;
		c[0] = 255 - WheelPosition * 3;
		c[1] = 0;
		c[2] = WheelPosition * 3;
	}
	else {
		WheelPosition -= 170;
		c[0] = 0;
		c[1] = WheelPosition * 3;
		c[2] = 255 - WheelPosition * 3;
	}

	return c;
}
uint16_t j = 0;
uint16_t count = 0;
int direction = 1;
void fadeToBlackBy(uint8_t fadeBy)
{
	Strip_scaleAllPixels(255-fadeBy);
}
void ShootingStar_Run() {
	int tail_length = 32;
	if (direction == -1) {        // Reverse direction option for LEDs
		if (count < pixel_count) {
			Strip_setPixelWithBrig(pixel_count - (count % (pixel_count + 1)),
				led_baseColors[0], led_baseColors[1], led_baseColors[2], led_baseColors[3], led_baseColors[4]);    // Set LEDs with the color value
		}
		count++;
	}
	else {
		if (count < pixel_count) {     // Forward direction option for LEDs
			Strip_setPixelWithBrig(count % pixel_count,
				led_baseColors[0], led_baseColors[1], led_baseColors[2], led_baseColors[3], led_baseColors[4]);    // Set LEDs with the color value
		}
		count++;
	}
	if (count > pixel_count + 16) {
		count = 0;
	}
	fadeToBlackBy(tail_length);                 // Fade the tail LEDs to black
	Strip_Apply();
}
// Paints a rainbow across the strip without pushing it, so that user
// animations can use it as one step of a larger program.
// 'spread' is how much of the color wheel the strip covers, 256 being a full
// rainbow; 0 falls back to the full wheel.
void PixelAnim_RenderRainbow(int offset, int spread) {
	byte *c;
	uint16_t i;

	if (spread == 0) {
		spread = 256;
	}
	for (i = 0; i < pixel_count; i++) {
		c = RainbowWheel_Wheel(((i * spread / pixel_count) + offset) & 255);
		Strip_setPixelWithBrig(pixel_count - 1 - i, *c, *(c + 1), *(c + 2), 0, 0);
	}
}
void RainbowCycle_Run() {
	PixelAnim_RenderRainbow(j, 256);
	Strip_Apply();
	j++;
	j %= 256;
}

void Fire_setPixelHeatColor(int Pixel, byte temperature) {
	// Rescale heat from 0-255 to 0-191
	byte t192 = round((temperature / 255.0) * 191);

	// Calculate ramp up from
	byte heatramp = t192 & 0x3F; // 0...63
	heatramp <<= 2; // scale up to 0...252

	// Figure out which third of the spectrum we're in:
	if (t192 > 0x80) {                    // hottest
		Strip_setPixelWithBrig(Pixel, 255, 255, heatramp, 0, 0); // red to yellow
	}
	else if (t192 > 0x40) {               // middle
		Strip_setPixelWithBrig(Pixel, 255, heatramp, 0, 0, 0); // red to yellow
	}
	else {                               // coolest
		Strip_setPixelWithBrig(Pixel, heatramp, 0, 0, 0, 0);
	}
}
// FlameHeight - Use larger value for shorter flames, default=50.
// Sparks - Use larger value for more ignitions and a more active fire (between 0 to 255), default=100.
// DelayDuration - Use larger value for slower flame speed, default=10.
int FlameHeight = 50;
int Sparks = 100;
static byte *pix_workBuffer = 0;
static int pix_workBufferSize = 0;

void Pix_EnsureAllocatedWork(int bytes) {
	if (bytes < pix_workBufferSize)
		return;
	pix_workBufferSize = bytes + 16;
	pix_workBuffer = (byte*)realloc(pix_workBuffer, pix_workBufferSize);
}
int RandomRange(int min, int max) {
	int r = rand() % (max - min);
	return min + r;
}
// Renders one step of the fire effect without pushing it, so that user
// animations can use it as one step of a larger program.
void PixelAnim_RenderFire(int flameHeight, int sparks) {
	int cooldown;

	if (flameHeight <= 0) {
		flameHeight = FlameHeight;
	}
	// we need a buffer for that
	Pix_EnsureAllocatedWork(pixel_count);
	// in case that realloc failed...
	if (pix_workBuffer == 0) {
		return;
	}
	// alias it as 'heat'
	byte *heat = pix_workBuffer;

	// Cool down each cell a little
	for (int i = 0; i < pixel_count; i++) {
		cooldown = RandomRange(0, ((flameHeight * 10) / pixel_count) + 2);

		if (cooldown > heat[i]) {
			heat[i] = 0;
		}
		else {
			heat[i] = heat[i] - cooldown;
		}
	}

	// Heat from each cell drifts up and diffuses slightly
	for (int k = (pixel_count - 1); k >= 2; k--) {
		heat[k] = (heat[k - 1] + heat[k - 2] + heat[k - 2]) / 3;
	}

	// Randomly ignite new Sparks near bottom of the flame
	if (rand()%255 < sparks) {
		int y = rand()%7;
		heat[y] = heat[y] + RandomRange(160, 255);
	}

	// Convert heat to LED colors
	for (int j = 0; j < pixel_count; j++) {
		Fire_setPixelHeatColor(j, heat[j]);
	}
}
void Fire_Run() {
	PixelAnim_RenderFire(FlameHeight, Sparks);
	Strip_Apply();
}
static int comet_pos = 0;
static int comet_dir_local = 1;
static int comet_tail_len = 16;

void Comet_Run() {
	int head = comet_pos;
	int tail = comet_tail_len;
	if (comet_dir_local > 0) {
		comet_pos++;
		if (comet_pos >= pixel_count) {
			comet_pos = pixel_count - 1;
			comet_dir_local = -1;
		}
	}
	else {
		comet_pos--;
		if (comet_pos < 0) {
			comet_pos = 0;
			comet_dir_local = 1;
		}
	}

	fadeToBlackBy(48);

	Strip_setPixelWithBrig(head,
		led_baseColors[0], led_baseColors[1], led_baseColors[2], led_baseColors[3], led_baseColors[4]);

	for (int t = 1; t <= tail; t++) {
		int idx = head - t * comet_dir_local;
		if (idx < 0 || idx >= pixel_count) continue;
		float scale = (float)(tail - t) / (float)tail;
		if (scale < 0) scale = 0;
		byte r = (byte)round(led_baseColors[0] * scale);
		byte g = (byte)round(led_baseColors[1] * scale);
		byte b = (byte)round(led_baseColors[2] * scale);
		Strip_setPixelWithBrig(idx, r, g, b, 0, 0);
	}

	Strip_Apply();
}
static int chase_pos = 0;

void TheaterChase_Run() {
	fadeToBlackBy(200);

	for (int i = 0; i < pixel_count; i++) {
		if ((i + chase_pos) % 3 == 0) {
			Strip_setPixelWithBrig(i,
				led_baseColors[0], led_baseColors[1], led_baseColors[2],
				led_baseColors[3], led_baseColors[4]);
		}
	}
	Strip_Apply();

	chase_pos++;
	if (chase_pos >= 3) chase_pos = 0;
}

static int chase_rainbow_pos = 0;

void TheaterChaseRainbow_Run() {
	for (int i = 0; i < pixel_count; i++) {
		if ((i + chase_rainbow_pos) % 3 == 0) {
			byte *c = RainbowWheel_Wheel((i + chase_rainbow_pos * 8) & 255);
			Strip_setPixelWithBrig(i, *c, *(c + 1), *(c + 2), 0, 0);
		}
		else {
			Strip_setPixelWithBrig(i, 0, 0, 0, 0, 0);
		}
	}
	Strip_Apply();

	chase_rainbow_pos++;
	if (chase_rainbow_pos >= 3) chase_rainbow_pos = 0;
}
// startDriver PixelAnim

int activeAnim = -1;
// The built-ins always come first and always keep their order, so that an
// index used in an existing script or scene keeps meaning the same thing when
// user animations are added or removed.
static const ledAnim_t g_builtInAnims[] = {
	{ "Rainbow Cycle", RainbowCycle_Run },
	{ "Fire", Fire_Run },
	{ "Shooting Star", ShootingStar_Run },
	{ "Comet", Comet_Run },
	{ "Theater Chase", TheaterChase_Run },
	{ "Theater Chase Rainbow", TheaterChaseRainbow_Run }
};
static const int g_numBuiltInAnims = sizeof(g_builtInAnims) / sizeof(g_builtInAnims[0]);

// The merged list: built-ins followed by whatever was found in the "anims"
// directory. Hidden entries stay in the list (so indexes never shift) but are
// left out of the web panel and of the Home Assistant effect list.
typedef struct animEntry_s {
	const char *name;
	void (*runFunc)();
	int userIndex;	// -1 for built-ins
	byte bHidden;
} animEntry_t;

static animEntry_t *g_animList = 0;
static int g_animCount = 0;
int g_speed = 0;

int PixelAnim_GetCount(void) {
	return g_animCount;
}
const char *PixelAnim_GetName(int i) {
	if (i < 0 || i >= g_animCount) {
		return 0;
	}
	return g_animList[i].name;
}
bool PixelAnim_IsHidden(int i) {
	if (i < 0 || i >= g_animCount) {
		return false;
	}
	return g_animList[i].bHidden != 0;
}
int PixelAnim_FindByName(const char *name) {
	int i;

	for (i = 0; i < g_animCount; i++) {
		if (!wal_stricmp(g_animList[i].name, name)) {
			return i;
		}
	}
	return -1;
}

//////////////////////////////////////////////////////////////////////////////
// hidden entries, persisted as one name per line in anims/hidden.txt
//////////////////////////////////////////////////////////////////////////////

static void PixelAnim_LoadHidden(void) {
	char *text, *line, *next;
	int idx, len;

	text = (char*)LFS_ReadFile(PIXELANIM_HIDDEN_FILE);
	if (text == 0) {
		return;
	}
	line = text;
	while (line && *line) {
		next = strchr(line, '\n');
		if (next) {
			*next = 0;
			next++;
		}
		while (*line == ' ' || *line == '\t') {
			line++;
		}
		len = strlen(line);
		while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ')) {
			line[--len] = 0;
		}
		if (len) {
			idx = PixelAnim_FindByName(line);
			if (idx >= 0) {
				g_animList[idx].bHidden = 1;
			}
		}
		line = next;
	}
	free(text);
}
static void PixelAnim_SaveHidden(void) {
	char *text;
	int i, len, at;

	len = 1;
	for (i = 0; i < g_animCount; i++) {
		if (g_animList[i].bHidden) {
			len += strlen(g_animList[i].name) + 1;
		}
	}
	text = (char*)malloc(len);
	if (text == 0) {
		return;
	}
	at = 0;
	for (i = 0; i < g_animCount; i++) {
		if (g_animList[i].bHidden) {
			at += sprintf(text + at, "%s\n", g_animList[i].name);
		}
	}
	text[at] = 0;
	PixelAnimUser_EnsureDir();
	LFS_WriteFile(PIXELANIM_HIDDEN_FILE, (const byte*)text, at, false);
	free(text);
}

//////////////////////////////////////////////////////////////////////////////
// building the merged list
//////////////////////////////////////////////////////////////////////////////

void PixelAnim_RebuildList(void) {
	char prevName[64];
	bool bHadActive;
	int i, userCount;

	// a rescan drops the loaded program, so remember what was playing and
	// pick it up again by name once the new list is in place
	bHadActive = (activeAnim >= 0 && activeAnim < g_animCount);
	if (bHadActive) {
		strcpy_safe(prevName, g_animList[activeAnim].name, sizeof(prevName));
	}

	PixelAnimUser_Rescan();
	userCount = PixelAnimUser_GetCount();

	free(g_animList);
	g_animCount = g_numBuiltInAnims + userCount;
	g_animList = (animEntry_t*)malloc(sizeof(animEntry_t) * g_animCount);
	if (g_animList == 0) {
		g_animCount = 0;
		return;
	}
	memset(g_animList, 0, sizeof(animEntry_t) * g_animCount);

	for (i = 0; i < g_numBuiltInAnims; i++) {
		g_animList[i].name = g_builtInAnims[i].name;
		g_animList[i].runFunc = g_builtInAnims[i].runFunc;
		g_animList[i].userIndex = -1;
	}
	for (i = 0; i < userCount; i++) {
		// the name is owned by the user animation list, which outlives this one
		g_animList[g_numBuiltInAnims + i].name = PixelAnimUser_GetName(i);
		g_animList[g_numBuiltInAnims + i].userIndex = i;
	}
	PixelAnim_LoadHidden();

	if (bHadActive) {
		// resolves to -1, which stops the animation, if the file is gone
		PixelAnim_SetAnim(PixelAnim_FindByName(prevName));
	}
	else {
		activeAnim = -1;
	}
}

void PixelAnim_SetAnim(int j)
{
	if (j >= g_animCount) {
		j = -1;
	}
	if (j >= 0 && g_animList[j].userIndex >= 0) {
		if (!PixelAnimUser_Select(g_animList[j].userIndex)) {
			ADDLOG_ERROR(LOG_FEATURE_CMD, "PixelAnim: failed to load animation %i", j);
			j = -1;
		}
		else if (PixelAnimUser_GetLoadedSpeed() >= 0) {
			// the file may ask for a specific speed; it stays adjustable
			// afterwards from the web panel or from AnimSpeed
			g_speed = PixelAnimUser_GetLoadedSpeed();
		}
		// BUG: no else branch resets g_speed here, so a user animation's speed=
		// leaks into whatever is selected next. Built-ins never set a speed of
		// their own, so one that ran fine before a custom animation was ever
		// selected now inherits its leftover g_speed. Needs a documented
		// "no override" default to reset to (0 already means "unset" for
		// PixelAnimUser_GetLoadedSpeed(), but is also a valid default here).
	}
	else {
		PixelAnimUser_Unselect();
	}
	activeAnim = j;
	if(j >= 0)
	{
		g_lightMode = Light_Anim;
		if(CFG_HasFlag(OBK_FLAG_LED_AUTOENABLE_ON_ANY_ACTION))
		{
			LED_SetEnableAll(true);
		}
		apply_smart_light();
		MQTT_PublishMain_StringString_DeDuped(DEDUP_CURRENT_ANIM, DEDUP_EXPIRE_TIME, "currentAnim", g_animList[j].name, 0);
	}
	else
	{
		MQTT_PublishMain_StringString_DeDuped(DEDUP_CURRENT_ANIM, DEDUP_EXPIRE_TIME, "currentAnim", "None", 0);
	}
}
// copies at most 'maxLen' characters of 'src' into 'dst', dropping the
// whitespace on both ends. Animation names may contain spaces, so the argument
// of Anim and AnimEnable is taken as a whole rather than tokenized.
static void PixelAnim_CopyTrimmed(char *dst, int dstSize, const char *src, int maxLen) {
	int len;

	while (maxLen > 0 && (*src == ' ' || *src == '\t')) {
		src++;
		maxLen--;
	}
	if (maxLen > dstSize - 1) {
		maxLen = dstSize - 1;
	}
	len = 0;
	while (len < maxLen && src[len]) {
		dst[len] = src[len];
		len++;
	}
	while (len > 0 && (dst[len - 1] == ' ' || dst[len - 1] == '\t')) {
		len--;
	}
	dst[len] = 0;
}
#define PIXELANIM_ARG_NOT_FOUND -2
// Accepts either an index or an animation name. Home Assistant sends the name
// of the selected effect, and "None" for no effect at all.
static int PixelAnim_ResolveArg(const char *name) {
	int idx;

	if (*name == 0) {
		return PIXELANIM_ARG_NOT_FOUND;
	}
	if (strIsInteger(name)) {
		return atoi(name);
	}
	if (!wal_stricmp(name, "None")) {
		return -1;
	}
	idx = PixelAnim_FindByName(name);
	if (idx < 0) {
		return PIXELANIM_ARG_NOT_FOUND;
	}
	return idx;
}
commandResult_t PA_Cmd_Anim(const void *context, const char *cmd, const char *args, int flags) {
	int idx;
	char name[64];

	if (args == 0 || *args == 0) {
		return CMD_RES_NOT_ENOUGH_ARGUMENTS;
	}
	PixelAnim_CopyTrimmed(name, sizeof(name), args, strlen(args));
	idx = PixelAnim_ResolveArg(name);
	if (idx == PIXELANIM_ARG_NOT_FOUND) {
		ADDLOG_ERROR(LOG_FEATURE_CMD, "Anim: no animation named '%s'", name);
		return CMD_RES_BAD_ARGUMENT;
	}
	PixelAnim_SetAnim(idx);

	return CMD_RES_OK;
}
commandResult_t PA_Cmd_AnimReload(const void *context, const char *cmd, const char *args, int flags) {

	PixelAnim_RebuildList();

	return CMD_RES_OK;
}
commandResult_t PA_Cmd_AnimList(const void *context, const char *cmd, const char *args, int flags) {
	int i;

	for (i = 0; i < g_animCount; i++) {
		ADDLOG_INFO(LOG_FEATURE_CMD, "Anim %i: %s%s [%s]", i, g_animList[i].name,
			g_animList[i].bHidden ? " (hidden)" : "",
			g_animList[i].userIndex >= 0 ?
				PixelAnimUser_GetFileName(g_animList[i].userIndex) : "built-in");
	}
	return CMD_RES_OK;
}
commandResult_t PA_Cmd_AnimEnable(const void *context, const char *cmd, const char *args, int flags) {
	int idx, bEnable, nameLen;
	char name[64];
	const char *space;

	if (args == 0 || *args == 0) {
		return CMD_RES_NOT_ENOUGH_ARGUMENTS;
	}
	// the trailing token is the 0/1 flag, everything before it is the name
	bEnable = 1;
	nameLen = strlen(args);
	space = strrchr(args, ' ');
	if (space && strIsInteger(space + 1)) {
		bEnable = atoi(space + 1);
		nameLen = (int)(space - args);
	}
	PixelAnim_CopyTrimmed(name, sizeof(name), args, nameLen);
	idx = PixelAnim_ResolveArg(name);
	if (idx < 0 || idx >= g_animCount) {
		ADDLOG_ERROR(LOG_FEATURE_CMD, "AnimEnable: no animation named '%s'", name);
		return CMD_RES_BAD_ARGUMENT;
	}
	g_animList[idx].bHidden = bEnable ? 0 : 1;
	PixelAnim_SaveHidden();

	return CMD_RES_OK;
}
commandResult_t PA_Cmd_AnimSpeed(const void *context, const char *cmd, const char *args, int flags) {

	Tokenizer_TokenizeString(args, 0);

	if (Tokenizer_GetArgsCount() == 0) {
		return CMD_RES_NOT_ENOUGH_ARGUMENTS;
	}

	g_speed = Tokenizer_GetArgInteger(0);

	return CMD_RES_OK;
}
void PixelAnim_Init() {

	//cmddetail:{"name":"Anim","args":"[AnimationIndexOrName]",
	//cmddetail:"descr":"Starts given WS2812 animation by index or by name. Names are matched case-insensitively and may contain spaces; 'None' stops the animation. User animations loaded from the LFS 'anims' directory can be selected the same way.",
	//cmddetail:"fn":"PA_Cmd_Anim","file":"driver/drv_pixelAnim.c","requires":"",
	//cmddetail:"examples":""}
	CMD_RegisterCommand("Anim", PA_Cmd_Anim, NULL);
	//cmddetail:{"name":"AnimSpeed","args":"[Interval]",
	//cmddetail:"descr":"Sets WS2812 animation speed",
	//cmddetail:"fn":"PA_Cmd_AnimSpeed","file":"driver/drv_pixelAnim.c","requires":"",
	//cmddetail:"examples":""}
	CMD_RegisterCommand("AnimSpeed", PA_Cmd_AnimSpeed, NULL);
	//cmddetail:{"name":"AnimReload","args":"",
	//cmddetail:"descr":"Rescans the LFS 'anims' directory for user animation files and rebuilds the animation list, without a reboot.",
	//cmddetail:"fn":"PA_Cmd_AnimReload","file":"driver/drv_pixelAnim.c","requires":"",
	//cmddetail:"examples":""}
	CMD_RegisterCommand("AnimReload", PA_Cmd_AnimReload, NULL);
	//cmddetail:{"name":"AnimList","args":"",
	//cmddetail:"descr":"Logs all animations with their index, and whether they are user-supplied or hidden.",
	//cmddetail:"fn":"PA_Cmd_AnimList","file":"driver/drv_pixelAnim.c","requires":"",
	//cmddetail:"examples":""}
	CMD_RegisterCommand("AnimList", PA_Cmd_AnimList, NULL);
	//cmddetail:{"name":"AnimEnable","args":"[AnimationIndexOrName][1or0]",
	//cmddetail:"descr":"Shows or hides an animation, built-in ones included. Hidden animations are left out of the web panel and of the Home Assistant effect list, but keep their index. The choice is saved to anims/hidden.txt.",
	//cmddetail:"fn":"PA_Cmd_AnimEnable","file":"driver/drv_pixelAnim.c","requires":"",
	//cmddetail:"examples":""}
	CMD_RegisterCommand("AnimEnable", PA_Cmd_AnimEnable, NULL);

	PixelAnim_RebuildList();
}
void PixelAnim_Shutdown() {
	PixelAnimUser_Shutdown();
	free(g_animList);
	g_animList = 0;
	g_animCount = 0;
	activeAnim = -1;
}

void PixelAnim_CreatePanel(http_request_t *request) {
	const char* activeStr = "";
	char tmpA[16];
	int i, val;
	int hiddenCount;

	if (http_getArg(request->url, "an", tmpA, sizeof(tmpA))) {
		val = atoi(tmpA);
		hprintf255(request, "<h3>Ran %i!</h3>", val);
		PixelAnim_SetAnim(val);
	}
	if (http_getArg(request->url, "spd", tmpA, sizeof(tmpA))) {
		val = atoi(tmpA);
		hprintf255(request, "<h3>Speed %i!</h3>", val);
		g_speed = val;
	}
	// "ah" toggles whether an animation is offered at all
	if (http_getArg(request->url, "ah", tmpA, sizeof(tmpA))) {
		val = atoi(tmpA);
		if (val >= 0 && val < g_animCount) {
			g_animList[val].bHidden = !g_animList[val].bHidden;
			PixelAnim_SaveHidden();
		}
	}
	if (http_getArg(request->url, "arl", tmpA, sizeof(tmpA))) {
		PixelAnim_RebuildList();
		hprintf255(request, "<h3>Reloaded, %i animations</h3>", g_animCount);
	}

	poststr(request, "<tr><td>");
	hprintf255(request, "<h5>Speed</h5>");
	hprintf255(request, "<form action=\"index\">");
	hprintf255(request, "<input type=\"range\" min=\"0\" max=\"10\" name=\"spd\" id=\"spd\" value=\"%i\" onchange=\"this.form.submit()\">",
		g_speed);
	hprintf255(request, "<input  type=\"submit\" class='disp-none'></form>");
	poststr(request, "</td></tr>");

	if (g_lightMode == Light_Anim) {
		activeStr = "[ACTIVE]";
	}
	poststr(request, "<tr><td>");
	hprintf255(request, "<h5>LED Animation %s</h5>", activeStr);

	hiddenCount = 0;
	for (i = 0; i < g_animCount; i++) {
		const char* c;
		if (g_animList[i].bHidden) {
			hiddenCount++;
			continue;
		}
		if (i == activeAnim && g_lightMode == Light_Anim) {
			c = "bgrn";
		}
		else {
			c = "bred";
		}
		poststr(request, "<form action=\"index\">");
		hprintf255(request, "<input type=\"hidden\" name=\"an\" value=\"%i\">", i);
		hprintf255(request, "<input class=\"%s\" type=\"submit\" value=\"%s\"/></form>",
			c, g_animList[i].name);
	}
	poststr(request, "</td></tr>");

	poststr(request, "<tr><td>");
	hprintf255(request, "<h5>Manage Animations</h5>");
	poststr(request, "<form action=\"index\"><input type=\"hidden\" name=\"arl\" value=\"1\">");
	poststr(request, "<input class=\"bred\" type=\"submit\" value=\"Reload from LFS\"/></form>");
	for (i = 0; i < g_animCount; i++) {
		poststr(request, "<form action=\"index\">");
		hprintf255(request, "<input type=\"hidden\" name=\"ah\" value=\"%i\">", i);
		hprintf255(request, "<input class=\"%s\" type=\"submit\" value=\"%s %s\"/></form>",
			g_animList[i].bHidden ? "bred" : "bgrn",
			g_animList[i].bHidden ? "Show" : "Hide",
			g_animList[i].name);
	}
	if (hiddenCount) {
		hprintf255(request, "<h6>%i animation(s) hidden</h6>", hiddenCount);
	}
	poststr(request, "</td></tr>");
}
int g_ticks = 0;
void PixelAnim_SetAnimQuickTick() {
	if (g_lightEnableAll == 0) {
		// disabled
		return;
	}
	if (g_lightMode != Light_Anim) {
		if(activeAnim != -1) PixelAnim_SetAnim(-1);
		// disabled
		return;
	}
	if (activeAnim >= 0 && activeAnim < g_animCount) {
		g_ticks++;
		if (g_ticks >= g_speed) {
			if (g_animList[activeAnim].runFunc) {
				g_animList[activeAnim].runFunc();
			}
			else {
				PixelAnimUser_RunFrame();
			}
			g_ticks = 0;
		}
	}
}



//ENABLE_DRIVER_PIXELANIM
#endif

