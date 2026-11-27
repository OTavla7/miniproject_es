#include "configuration_handler.h"
#include <stdio.h>
#include <string.h>

const char * const cfg_keyword_names[CFG_NUM_KEYWORDS] = {
    "1",
    "2"
};

static bool is_btn_pressed(GPIO_TypeDef *port, uint16_t pin) {
    return (HAL_GPIO_ReadPin(port, pin) == GPIO_PIN_RESET); // Active-low buttons
}

static bool save_template_to_flash(const KeywordTemplate_t *tmpl, uint32_t index) {
    if (index >= CFG_NUM_KEYWORDS) {
        return false;
    }

    FLASH_EraseInitTypeDef erase = {
        .TypeErase = FLASH_TYPEERASE_PAGES,
        .Banks     = FLASH_BANK_2,
        .Page      = CFG_FLASH_PAGE + index,
        .NbPages   = 1U
    };
    uint32_t page_error = 0;

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS);

    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK) {
        HAL_FLASH_Lock();
        return false;
    }

    const uint8_t *src = (const uint8_t *)tmpl;
    uint32_t addr = CFG_FLASH_ADDR + (index * CFG_FLASH_PAGE_SIZE);

    for (size_t off = 0; off < sizeof(KeywordTemplate_t); off += 8U) {
        uint64_t dword = 0;
        memcpy(&dword, src + off, sizeof(uint64_t));
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, addr, dword) != HAL_OK) {
            HAL_FLASH_Lock();
            return false;
        }
        addr += 8U;
    }

    HAL_FLASH_Lock();
    return true;
}


void configuration_mode_run(void) {
    printf("\r\n=== CONFIGURATION MODE ===\r\n");
    printf("Release UP + DOWN buttons to continue...\r\n");

    // Blink LED_2: entered Config Mode
    HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_SET);

    // Wait until both up/down buttons released
    while (is_btn_pressed(BTN_UP_GPIO_Port, BTN_UP_Pin) || is_btn_pressed(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin));

    uint32_t selected = 0;
    printf("Use LEFT/RIGHT to select word, UP to record, or DOWN to exit.\r\n");
    printf("Selected [%lu/%u]: %s\r\n", (unsigned long)(selected + 1U), (unsigned int)CFG_NUM_KEYWORDS, cfg_keyword_names[selected]);

    while (1) {
        if (is_btn_pressed(BTN_L_GPIO_Port, BTN_L_Pin)) {
            while (is_btn_pressed(BTN_L_GPIO_Port, BTN_L_Pin)) {}
            selected = (selected == 0U) ? (CFG_NUM_KEYWORDS - 1U) : (selected - 1U);
            printf("Selected [%lu/%u]: %s\r\n", (unsigned long)(selected + 1U), (unsigned int)CFG_NUM_KEYWORDS, cfg_keyword_names[selected]);
        }

        if (is_btn_pressed(BTN_R_GPIO_Port, BTN_R_Pin)) {
            while (is_btn_pressed(BTN_R_GPIO_Port, BTN_R_Pin)) {}
            selected = (selected + 1U) % CFG_NUM_KEYWORDS;
            printf("Selected [%lu/%u]: %s\r\n", (unsigned long)(selected + 1U), (unsigned int)CFG_NUM_KEYWORDS, cfg_keyword_names[selected]);
        }

        if (is_btn_pressed(BTN_UP_GPIO_Port, BTN_UP_Pin)) {
            // wait for button release
            while (is_btn_pressed(BTN_UP_GPIO_Port, BTN_UP_Pin)) {}

            KeywordTemplate_t tmpl;
            printf("Listening for '%s'... SPEAK NOW!\r\n", cfg_keyword_names[selected]);
            HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, GPIO_PIN_SET);

            if (audio_mic_start() && audio_capture_word(&tmpl, BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {
                audio_mic_stop();
                if (save_template_to_flash(&tmpl, selected)) {
                    printf("Saved '%s' template (%lu frames, %u bytes) to Flash!\r\n",
                           cfg_keyword_names[selected], (unsigned long)tmpl.num_frames, (unsigned int)sizeof(tmpl));
                } else {
                    printf("ERR: Flash save failed.\r\n");
                }
            } else {
                audio_mic_stop();
            }
            HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, GPIO_PIN_RESET);
        }

        if (is_btn_pressed(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {
            // wait for button release
            while (is_btn_pressed(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {}
            
            // Blink LED_: exit config mode
            HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_RESET);

            printf("Exiting Config Mode.\r\n\r\n");
            return;
        }
    }
}

const KeywordTemplate_t *configuration_get_template(uint32_t index) {
    if (index >= CFG_NUM_KEYWORDS) {
        return NULL;
    }
    const KeywordTemplate_t *rec = (const KeywordTemplate_t *)(CFG_FLASH_ADDR + (index * CFG_FLASH_PAGE_SIZE));
    if (rec->magic == DSP_TEMPLATE_MAGIC && rec->num_frames > 0U && rec->num_frames <= DSP_MAX_FRAMES) {
        return rec;
    }
    return NULL;
}

// const KeywordFlashRecord_t *configuration_get_saved_keyword(void) {
//     const KeywordFlashRecord_t *flash_rec = (const KeywordFlashRecord_t *)CFG_FLASH_START_ADDR;
//     if (flash_rec->magic == CFG_FLASH_MAGIC && flash_rec->num_samples == CFG_RECORD_SAMPLES) {
//         return flash_rec;
//     }
//     return NULL;
// }