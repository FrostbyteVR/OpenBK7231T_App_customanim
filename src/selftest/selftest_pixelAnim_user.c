#ifdef WINDOWS

#include "selftest_local.h"
#include "../driver/drv_local.h"

bool Strip_VerifyPixel(uint32_t pixel, byte r, byte g, byte b);

#define SELFTEST_ASSERT_ANIM_PIXEL(index, r, g, b) SELFTEST_ASSERT(Strip_VerifyPixel(index, r, g, b));

// writes an animation file into the simulated LittleFS through the REST
// interface, the same way a user would upload one from the web file manager
static void Test_WriteAnimFile(const char *name, const char *content) {
	char path[64];

	snprintf(path, sizeof(path), "api/lfs/anims/%s", name);
	Test_FakeHTTPClientPacket_POST(path, content);
}

void Test_PixelAnim_UserAnims() {
	int idxPolice, idxGradient, idxFire;

	SIM_ClearOBK(0);
	// the default simulated LFS is only 32kB and littlefs needs a whole block
	// per file, so give it some room for a handful of animation files
	CMD_ExecuteCommand("lfs_format 0x20000", 0);

	// three PWMs so that the LED section of the web page, which is where the
	// animation panel lives, is rendered at all
	PIN_SetPinRoleForPinIndex(24, IOR_PWM);
	PIN_SetPinChannelForPinIndex(24, 1);
	PIN_SetPinRoleForPinIndex(26, IOR_PWM);
	PIN_SetPinChannelForPinIndex(26, 2);
	PIN_SetPinRoleForPinIndex(9, IOR_PWM);
	PIN_SetPinChannelForPinIndex(9, 3);

	// a frame animation: two alternating frames, four pixels each
	Test_WriteAnimFile("police.anim",
		"name=Police\n"
		"# red on one half, blue on the other, swapping every frame\n"
		"frame FF0000 FF0000 0000FF 0000FF\n"
		"frame 0000FF 0000FF FF0000 FF0000\n");
	// an op animation without a name= header, so the name comes from the file
	Test_WriteAnimFile("MyGradient.anim",
		"speed=0\n"
		"gradient 0 $n-1 255 0 0 0 0 255\n");
	// exercises fade, a user variable, and the $t/$n variables in expressions
	Test_WriteAnimFile("runner.anim",
		"name=Runner\n"
		"fade 255\n"
		"set 0 $t%$n\n"
		"pixel $v0 10 20 30\n");
	// exercises clear and shift; the result is the same on every frame
	Test_WriteAnimFile("shifter.anim",
		"name=Shifter\n"
		"clear\n"
		"gradient 0 1 40 50 60 40 50 60\n"
		"shift 2\n");

	CMD_ExecuteCommand("startDriver SM16703P", 0);
	CMD_ExecuteCommand("SM16703P_Init 4", 0);
	CMD_ExecuteCommand("startDriver PixelAnim", 0);

	// six built-ins plus the four files we just wrote
	SELFTEST_ASSERT(PixelAnim_GetCount() == 10);

	idxPolice = PixelAnim_FindByName("Police");
	idxGradient = PixelAnim_FindByName("MyGradient");
	idxFire = PixelAnim_FindByName("Fire");
	SELFTEST_ASSERT(idxPolice >= 6);
	SELFTEST_ASSERT(idxGradient >= 6);
	// the built-ins keep their original indexes
	SELFTEST_ASSERT(idxFire == 1);
	SELFTEST_ASSERT(!strcmp(PixelAnim_GetName(0), "Rainbow Cycle"));

	CMD_ExecuteCommand("led_dimmer 100", 0);
	CMD_ExecuteCommand("led_enableAll 1", 0);

	// select the frame animation by name, the way Home Assistant does
	CMD_ExecuteCommand("Anim Police", 0);
	SELFTEST_ASSERT(activeAnim == idxPolice);

	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(0, 255, 0, 0);
	SELFTEST_ASSERT_ANIM_PIXEL(1, 255, 0, 0);
	SELFTEST_ASSERT_ANIM_PIXEL(2, 0, 0, 255);
	SELFTEST_ASSERT_ANIM_PIXEL(3, 0, 0, 255);

	// the second frame swaps the two halves
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(0, 0, 0, 255);
	SELFTEST_ASSERT_ANIM_PIXEL(1, 0, 0, 255);
	SELFTEST_ASSERT_ANIM_PIXEL(2, 255, 0, 0);
	SELFTEST_ASSERT_ANIM_PIXEL(3, 255, 0, 0);

	// and then it loops back to the first one
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(0, 255, 0, 0);
	SELFTEST_ASSERT_ANIM_PIXEL(3, 0, 0, 255);

	// the op animation, which also exercises the $n variable and expressions
	CMD_ExecuteCommand("Anim MyGradient", 0);
	SELFTEST_ASSERT(activeAnim == idxGradient);
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(0, 255, 0, 0);
	SELFTEST_ASSERT_ANIM_PIXEL(3, 0, 0, 255);

	// an op program that fades to black, computes a position into a variable
	// and lights a single pixel there; $t advances one per frame
	CMD_ExecuteCommand("Anim Runner", 0);
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(0, 10, 20, 30);
	SELFTEST_ASSERT_ANIM_PIXEL(1, 0, 0, 0);
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(0, 0, 0, 0);
	SELFTEST_ASSERT_ANIM_PIXEL(1, 10, 20, 30);
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(2, 10, 20, 30);
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(3, 10, 20, 30);
	// $t%$n wraps back to the first pixel
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(0, 10, 20, 30);
	SELFTEST_ASSERT_ANIM_PIXEL(3, 0, 0, 0);

	// clear + gradient + shift, which moves the lit pixels along the strip
	CMD_ExecuteCommand("Anim Shifter", 0);
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(0, 0, 0, 0);
	SELFTEST_ASSERT_ANIM_PIXEL(1, 0, 0, 0);
	SELFTEST_ASSERT_ANIM_PIXEL(2, 40, 50, 60);
	SELFTEST_ASSERT_ANIM_PIXEL(3, 40, 50, 60);

	// selecting by index still works, and so does stopping with "None"
	CMD_ExecuteCommand("Anim 0", 0);
	SELFTEST_ASSERT(activeAnim == 0);
	CMD_ExecuteCommand("Anim None", 0);
	SELFTEST_ASSERT(activeAnim == -1);

	// an unknown name must not change the selection
	CMD_ExecuteCommand("Anim 5", 0);
	CMD_ExecuteCommand("Anim ThisDoesNotExist", 0);
	SELFTEST_ASSERT(activeAnim == 5);

	// hiding a built-in
	SELFTEST_ASSERT(PixelAnim_IsHidden(idxFire) == false);
	CMD_ExecuteCommand("AnimEnable Fire 0", 0);
	SELFTEST_ASSERT(PixelAnim_IsHidden(idxFire) == true);
	// hiding does not renumber anything
	SELFTEST_ASSERT(PixelAnim_GetCount() == 10);
	SELFTEST_ASSERT(PixelAnim_FindByName("Fire") == idxFire);

	// and it survives a rescan, because it is stored in anims/hidden.txt
	CMD_ExecuteCommand("AnimReload", 0);
	SELFTEST_ASSERT(PixelAnim_GetCount() == 10);
	SELFTEST_ASSERT(PixelAnim_IsHidden(PixelAnim_FindByName("Fire")) == true);
	CMD_ExecuteCommand("AnimEnable Fire 1", 0);
	SELFTEST_ASSERT(PixelAnim_IsHidden(idxFire) == false);

	// a new file shows up after a reload, without a reboot
	Test_WriteAnimFile("third.anim", "name=Third\nfill 1 2 3\n");
	SELFTEST_ASSERT(PixelAnim_FindByName("Third") == -1);
	CMD_ExecuteCommand("AnimReload", 0);
	SELFTEST_ASSERT(PixelAnim_GetCount() == 11);
	SELFTEST_ASSERT(PixelAnim_FindByName("Third") >= 6);

	CMD_ExecuteCommand("Anim Third", 0);
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(0, 1, 2, 3);
	SELFTEST_ASSERT_ANIM_PIXEL(3, 1, 2, 3);

	// the web panel offers the user animations next to the built-in ones,
	// and lets the user hide any of them
	SELFTEST_ASSERT_PAGE_CONTAINS("index", "value=\"Police\"");
	SELFTEST_ASSERT_PAGE_CONTAINS("index", "Hide Police");
	// hiding through the panel drops it from the selectable list
	idxPolice = PixelAnim_FindByName("Police");
	Test_QueryHTMLReply(va("index?ah=%i", idxPolice));
	SELFTEST_ASSERT(PixelAnim_IsHidden(idxPolice) == true);
	SELFTEST_ASSERT_PAGE_NOT_CONTAINS("index", "value=\"Police\"");
	SELFTEST_ASSERT_PAGE_CONTAINS("index", "Show Police");
	// and the same button brings it back
	Test_QueryHTMLReply(va("index?ah=%i", idxPolice));
	SELFTEST_ASSERT(PixelAnim_IsHidden(idxPolice) == false);
	SELFTEST_ASSERT_PAGE_CONTAINS("index", "value=\"Police\"");

	// a file with nothing runnable in it is listed but refuses to be selected,
	// leaving the previous animation alone rather than showing a dead strip
	Test_WriteAnimFile("broken.anim", "name=Broken\n# nothing here\n");
	CMD_ExecuteCommand("AnimReload", 0);
	SELFTEST_ASSERT(PixelAnim_FindByName("Broken") >= 6);
	CMD_ExecuteCommand("Anim Broken", 0);
	SELFTEST_ASSERT(activeAnim == -1);

	// stopping the driver releases the list, restarting it scans again
	CMD_ExecuteCommand("Anim Police", 0);
	CMD_ExecuteCommand("stopDriver PixelAnim", 0);
	SELFTEST_ASSERT(PixelAnim_GetCount() == 0);
	SELFTEST_ASSERT(activeAnim == -1);
	CMD_ExecuteCommand("startDriver PixelAnim", 0);
	SELFTEST_ASSERT(PixelAnim_GetCount() == 12);
	CMD_ExecuteCommand("Anim Police", 0);
	PixelAnim_SetAnimQuickTick();
	SELFTEST_ASSERT_ANIM_PIXEL(0, 255, 0, 0);
	SELFTEST_ASSERT_ANIM_PIXEL(3, 0, 0, 255);
}

void Test_PixelAnim_UserAnims_Discovery() {
	const char *shortName = "AnimTest";
	const char *mqttName = "testAnim";

	SIM_ClearOBK(shortName);
	SIM_ClearAndPrepareForMQTTTesting(mqttName, "bekens");
	CMD_ExecuteCommand("lfs_format 0x20000", 0);

	Test_WriteAnimFile("police.anim",
		"name=Police\n"
		"frame FF0000 0000FF\n");

	PIN_SetPinRoleForPinIndex(24, IOR_PWM);
	PIN_SetPinChannelForPinIndex(24, 1);
	PIN_SetPinRoleForPinIndex(26, IOR_PWM);
	PIN_SetPinChannelForPinIndex(26, 2);
	PIN_SetPinRoleForPinIndex(9, IOR_PWM);
	PIN_SetPinChannelForPinIndex(9, 3);

	CMD_ExecuteCommand("startDriver SM16703P", 0);
	CMD_ExecuteCommand("SM16703P_Init 4", 0);
	CMD_ExecuteCommand("startDriver PixelAnim", 0);

	CMD_ExecuteCommand("AnimEnable Fire 0", 0);

	SIM_ClearMQTTHistory();
	CMD_ExecuteCommand("scheduleHADiscovery 1", 0);
	Sim_RunSeconds(10, false);

	SELFTEST_ASSERT_HAS_MQTT_JSON_SENT("homeassistant/light", true);
	// the effect name is sent as-is, so no name-to-index template is needed
	SELFTEST_ASSERT_JSON_VALUE_STRING(NULL, "fx_cmd_t", "cmnd/testAnim/anim");
	SELFTEST_ASSERT_JSON_VALUE_STRING(NULL, "fx_stat_t", "~/currentAnim/get");
	SELFTEST_ASSERT_JSON_VALUE_STRING_NOT_PRESENT(NULL, "fx_cmd_tpl");
	// "None" first, then the visible built-ins, then the user animations.
	// "Fire" was hidden, so "Shooting Star" moves up into its place.
	SELFTEST_ASSERT_JSON_VALUE_STRING_NESTED_ARRAY(NULL, "fx_list", 0, "None");
	SELFTEST_ASSERT_JSON_VALUE_STRING_NESTED_ARRAY(NULL, "fx_list", 1, "Rainbow Cycle");
	SELFTEST_ASSERT_JSON_VALUE_STRING_NESTED_ARRAY(NULL, "fx_list", 2, "Shooting Star");
	SELFTEST_ASSERT_JSON_VALUE_STRING_NESTED_ARRAY(NULL, "fx_list", 6, "Police");

	// and the name Home Assistant would publish really does select it
	SIM_SendFakeMQTTAndRunSimFrame_CMND("anim", "Police");
	SELFTEST_ASSERT(activeAnim == PixelAnim_FindByName("Police"));
	SIM_SendFakeMQTTAndRunSimFrame_CMND("anim", "None");
	SELFTEST_ASSERT(activeAnim == -1);
}

#endif
