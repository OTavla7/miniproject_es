#ifndef CONFIGURATION_HANDLER_H
#define CONFIGURATION_HANDLER_H

#include "audio_dsp.h"

// Last 16 pages (32 KB) of STM32L476RG Flash (Bank 2, Pages 240..255) are used to store audios
#define CFG_FLASH_ADDR      0x080F8000UL
#define CFG_FLASH_PAGE      240U
#define CFG_FLASH_PAGE_SIZE 0x800UL
#define CFG_NUM_KEYWORDS    16

extern const char * const cfg_keyword_names[CFG_NUM_KEYWORDS];

void configuration_mode_run(void);
const KeywordTemplate_t *configuration_get_template(int32_t index);

#endif // CONFIGURATION_HANDLER_H