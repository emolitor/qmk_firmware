/*
    ChibiOS - Copyright (C) 2006-2026 Giovanni Di Sirio

    Licensed under the Apache License, Version 2.0 (the "License");
    you may not use this file except in compliance with the License.
    You may obtain a copy of the License at

        http://www.apache.org/licenses/LICENSE-2.0

    Unless required by applicable law or agreed to in writing, software
    distributed under the License is distributed on an "AS IS" BASIS,
    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
    See the License for the specific language governing permissions and
    limitations under the License.
*/

/*
 * CH32X035x8 and CH32X033x8 RISC-V QingKe V4C memory setup (62k flash, 20k RAM).
 * The code flash is mapped at address zero, where the core starts after a
 * reset, images are linked there and programmed at 0x08000000.
 *
 * ChibiOS' script with the last 8k of the flash kept out of the image: the
 * keyboard stores its settings there, in two banks of 4k
 * (drivers/wear_leveling/wear_leveling_banked.c).
 */

__wear_leveling_size__   = 8k;
__wear_leveling_offset__ = 62k - __wear_leveling_size__;

MEMORY
{
    flash0 (rx) : org = 0x00000000, len = 54k   /* Code flash, less the settings */
    flash1 (rx) : org = 0x00000000, len = 0
    flash2 (rx) : org = 0x00000000, len = 0
    flash3 (rx) : org = 0x00000000, len = 0
    flash4 (rx) : org = 0x00000000, len = 0
    flash5 (rx) : org = 0x00000000, len = 0
    flash6 (rx) : org = 0x00000000, len = 0
    flash7 (rx) : org = 0x00000000, len = 0
    ram0   (wx) : org = 0x20000000, len = 20k   /* SRAM                 */
    ram1   (wx) : org = 0x00000000, len = 0
    ram2   (wx) : org = 0x00000000, len = 0
    ram3   (wx) : org = 0x00000000, len = 0
    ram4   (wx) : org = 0x00000000, len = 0
    ram5   (wx) : org = 0x00000000, len = 0
    ram6   (wx) : org = 0x00000000, len = 0
    ram7   (wx) : org = 0x00000000, len = 0
}

/* Memory region aliases */
REGION_ALIAS("VECTORS_FLASH", flash0);
REGION_ALIAS("VECTORS_FLASH_LMA", flash0);
REGION_ALIAS("XTORS_FLASH", flash0);
REGION_ALIAS("XTORS_FLASH_LMA", flash0);
REGION_ALIAS("TEXT_FLASH", flash0);
REGION_ALIAS("TEXT_FLASH_LMA", flash0);
REGION_ALIAS("RODATA_FLASH", flash0);
REGION_ALIAS("RODATA_FLASH_LMA", flash0);
REGION_ALIAS("VARIOUS_FLASH", flash0);
REGION_ALIAS("VARIOUS_FLASH_LMA", flash0);
REGION_ALIAS("MAIN_STACK_RAM", ram0);
REGION_ALIAS("PROCESS_STACK_RAM", ram0);
REGION_ALIAS("DATA_RAM", ram0);
REGION_ALIAS("DATA_RAM_LMA", flash0);
REGION_ALIAS("BSS_RAM", ram0);
REGION_ALIAS("HEAP_RAM", ram0);

/* Generic rules inclusion */
INCLUDE rules.ld

/* The settings follow the image, in whole banks. The flash driver counts its
   offsets from the start of the flash, which is where the image is linked. */
ASSERT(ORIGIN(flash0) == 0, "the settings region is given as an offset from address 0")
ASSERT(ORIGIN(flash0) + LENGTH(flash0) == __wear_leveling_offset__, "the settings region must follow the code flash")
/* A bank starts on an erase sector of 1k, the flash driver checks no more. */
ASSERT(__wear_leveling_offset__ % 1k == 0 && __wear_leveling_size__ == 2 * 4k, "the settings region is two banks of 4k, on 1k sectors")
