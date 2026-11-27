/* 3DS-only options (the Wii version has no equivalent screen for these), saved to the SD card. */
#include "common.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#define SETTINGS_DIR  "sdmc:/3ds/castaway3ds"
#define SETTINGS_PATH SETTINGS_DIR "/settings.bin"
#define SETTINGS_MAGIC 0x43535447u /* 'CSTG' */

Settings settings;

static void defaults(void)
{
	settings = (Settings){ SETTINGS_MAGIC, 1, 5, 0, 10, 1 };
}

void settings_load(void)
{
	defaults();
	FILE *f = fopen(SETTINGS_PATH, "rb");
	if (!f) return;
	Settings s;
	if (fread(&s, sizeof(s), 1, f) == 1 && s.magic == SETTINGS_MAGIC && s.version == 1
	    && s.cam_sens >= 1 && s.cam_sens <= 10 && s.volume <= 10)
		settings = s;
	fclose(f);
}

void settings_save(void)
{
	mkdir("sdmc:/3ds", 0777);
	mkdir(SETTINGS_DIR, 0777);
	FILE *f = fopen(SETTINGS_PATH, "wb");
	if (!f) return;
	fwrite(&settings, sizeof(settings), 1, f);
	fclose(f);
}

void settings_apply(void)
{
	ndspSetMasterVol(settings.volume / 10.0f);
}
