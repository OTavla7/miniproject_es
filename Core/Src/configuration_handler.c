#include "configuration_handler.h"
#include <stdio.h>
#include <string.h>

// const char * const cfg_keyword_names[CFG_NUM_KEYWORDS] = {
//     "0","1",
// };
const char * const cfg_keyword_names[CFG_NUM_KEYWORDS] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9", "second", "minute", "hour", "start", "stop", "reset",
};

static bool is_btn_pressed(GPIO_TypeDef *port, uint16_t pin) {
    return (HAL_GPIO_ReadPin(port, pin) == GPIO_PIN_RESET); // Active-low buttons
}

static bool save_template_to_flash(const KeywordTemplate_t *tmpl, uint32_t index, uint8_t save_mode) {
    if (index >= CFG_NUM_KEYWORDS) {
        return false;
    }

    FLASH_EraseInitTypeDef erase = {
        .TypeErase = FLASH_TYPEERASE_PAGES,     // erase 1 page
        .Banks     = FLASH_BANK_2,              // index bank 2
        .Page      = CFG_FLASH_PAGE + index,    // index of selected page = base + offset
        .NbPages   = 1U                         // number of pages
    };
    uint32_t page_error = 0;

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS); // clear error flags for page_error

    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK) {
        HAL_FLASH_Lock();
        return false;
    }

    // if save_mode==1: save data to page
    // if save_mode==0: erase page
    if (save_mode){
        const uint8_t *src = (const uint8_t *)tmpl; // src is byte pointer
        uint32_t addr = CFG_FLASH_ADDR + (index * CFG_FLASH_PAGE_SIZE); // starting address

        // offset of 8B since STM32 flash is 64bit addressible
        for (size_t off = 0; off < sizeof(KeywordTemplate_t); off += 8U) {
            uint64_t dword = 0; // 8B that are stored in flash
            memcpy(&dword, src + off, sizeof(uint64_t)); // move tmpl to dword safely
            if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, addr, dword) != HAL_OK) {
                HAL_FLASH_Lock();
                return false;
            }
            addr += 8U; // increment addr 64bits
        }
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

    int8_t selected = 0;
    printf("Use LEFT/RIGHT to select word, ENTER to delete, UP to record, or DOWN to exit.\r\n");
    printf("Selected [%d/%d]: %s\r\n", (selected + 1), CFG_NUM_KEYWORDS, cfg_keyword_names[selected]);

    while (1) {
        // LEFT Button: index to left
        if (is_btn_pressed(BTN_L_GPIO_Port, BTN_L_Pin)) {
            while (is_btn_pressed(BTN_L_GPIO_Port, BTN_L_Pin)) {}
            selected = (selected - 1 + CFG_NUM_KEYWORDS) % CFG_NUM_KEYWORDS;
            printf("Selected [%d/%d]: %s\r\n", (selected + 1), CFG_NUM_KEYWORDS, cfg_keyword_names[selected]);
        }

        // RIGHT Button: index to right
        if (is_btn_pressed(BTN_R_GPIO_Port, BTN_R_Pin)) {
            while (is_btn_pressed(BTN_R_GPIO_Port, BTN_R_Pin)) {}
            selected = (selected + 1) % CFG_NUM_KEYWORDS;
            printf("Selected [%d/%d]: %s\r\n", (selected + 1), CFG_NUM_KEYWORDS, cfg_keyword_names[selected]);
        }

        // ENTER Button: delete at index
        if (is_btn_pressed(BTN_ENTER_GPIO_Port, BTN_ENTER_Pin)) {
            while (is_btn_pressed(BTN_ENTER_GPIO_Port, BTN_ENTER_Pin)) {}

            if (configuration_get_template(selected) == NULL) {
                printf("No saved template for '%s' to delete.\r\n", cfg_keyword_names[selected]);
            } else if (save_template_to_flash(NULL, selected, 0)) {
                printf("Deleted '%s' template from Flash.\r\n", cfg_keyword_names[selected]);
            } else {
                printf("ERR: Flash delete failed.\r\n");
            }
        }

        // UP Button: start recording
        if (is_btn_pressed(BTN_UP_GPIO_Port, BTN_UP_Pin)) {
            while (is_btn_pressed(BTN_UP_GPIO_Port, BTN_UP_Pin)) {}

            KeywordTemplate_t tmpl;
            printf("Listening for '%s'... SPEAK NOW!\r\n", cfg_keyword_names[selected]);
            HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, GPIO_PIN_SET);

            if (audio_mic_start() && audio_capture_word(&tmpl)) {
                audio_mic_stop();
                if (save_template_to_flash(&tmpl, selected, 1)) {
                    # if DEBUG_MODE
                    printf("Saved '%s' template (%lu frames, %u bytes) to Flash!\r\n", cfg_keyword_names[selected], (unsigned long)tmpl.num_frames, (unsigned int)sizeof(tmpl));
                    # else
                    printf("Saved '%s' template to Flash!\r\n", cfg_keyword_names[selected]);
                    # endif
                } else {
                    printf("ERR: Flash save failed.\r\n");
                }
            } else {
                audio_mic_stop();
            }
            HAL_GPIO_WritePin(LED_1_GPIO_Port, LED_1_Pin, GPIO_PIN_RESET);
        }

        // DOWN Button: exit configuration mode
        if (is_btn_pressed(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {
            while (is_btn_pressed(BTN_DOWN_GPIO_Port, BTN_DOWN_Pin)) {}
            
            // Blink LED_2: exit config mode
            HAL_GPIO_WritePin(LED_2_GPIO_Port, LED_2_Pin, GPIO_PIN_RESET);

            printf("Exiting Config Mode.\r\n\r\n");
            return;
        }
    }
}

const KeywordTemplate_t *configuration_get_template(int32_t index) {
    if (index >= CFG_NUM_KEYWORDS) {
        return NULL;
    }
    const KeywordTemplate_t *rec = (const KeywordTemplate_t *)(CFG_FLASH_ADDR + (index * CFG_FLASH_PAGE_SIZE));
    
    // check if index is valid (magic)
    // check if keyword is empty and too long
    if (rec->magic == DSP_TEMPLATE_MAGIC && rec->num_frames > 0U && rec->num_frames <= DSP_MAX_FRAMES) {
        return rec;
    }
    return NULL;
}