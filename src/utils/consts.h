/**
 * @file consts.h
 * @brief Constants & platform headers for the application.
 * 
 * @author SSRVodka
 * @date   Mar 27, 2025
 */

#pragma once

#include <cstdint>
#include <ctime>
#include <fstream>
#include <string>

#ifdef _WIN32
#include <direct.h>
#define chdir _chdir
#else
#include <unistd.h>
#endif

#define appName "Live2Desktop"

#define APP_LOG_LEVEL_VERBOSE

#define RESOURCE_ROOT_DIR "Resources/"
#define CONFIG_FILE_PATH  RESOURCE_ROOT_DIR"config.json"
#define TRAY_ICON_PATH CONFIG_FILE_PATH

#define DATETIME_FORMAT "%04d-%02d-%02d %02d:%02d:%02d"

#define DEFAULT_FADE_IN_TIME 0.5
#define DEFAULT_FADE_OUT_TIME 0.5

#define IDLE_SUFFIX " (idle)"

/* --- Toast Bar Parameters --- */

/* Unit: Millisecond */
const int defaultDuration = 2000;
const int scrollInDuration = 300;
const int scrollOutDuration = 300;
const int popupHeight = 60;
const double maxOpacity = 1.0;

/* --- Model Audio Parameters --- */

const float        LIP_SYNC_RMS_WEIGHT = 6.4;
