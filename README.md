file use

### Core/Src/system_stm32l4xx.c
Boot chip/clock

### Core/Src/stm32l4xx_hal_msp.c
Hardware Pin & DMA Wiring (Direct Memory Access)

### Core/Src/stm32l4xx_it.c
Interrupt handlers

### Core/Src/syscalls.c
Standard C Library Bridge

### Core/Src/sysmem.c
Heap Memory Manager



## Flash structure
0x08000000 ┌──────────────────────────────────────────────┐
           │  FLASH_BANK_1 (512 KB, Pages 0..255)         │
           │  -> Your compiled C program lives here       │
0x0807FFFF ├──────────────────────────────────────────────┤
0x08080000 │  FLASH_BANK_2 (512 KB, Pages 0..239)         │
           │  -> Empty / unused                           │
0x080F8000 ├──────────────────────────────────────────────┤  <-- CFG_FLASH_ADDR (Page 240)
           │  Page 240 (2 KB): Keyword index 0            │
           │  Page 241 (2 KB): Keyword index 1            │
           │  ...                                         │
           │  Page 255 (2 KB): Keyword index 15           │
0x080FFFFF └──────────────────────────────────────────────┘